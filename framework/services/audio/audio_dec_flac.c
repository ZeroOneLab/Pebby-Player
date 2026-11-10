/**
 * @file    audio_dec_flac.c
 * @brief   FLAC 容器解析、分块输出与定位
 *
 * 与 MP3/WAV 一样实现 audio_codec_ops_t：
 *   probe / extract_info / init / decode_frame / deinit / seek
 *
 * 内存模型（16-bit、≤48kHz）：
 *   - 所有缓冲一次 malloc 申请，共约 44~48KB：输入缓冲 + 两块帧缓冲；
 *   - 输入缓冲：按文件的最大帧长动态分配（常见 4~14KB），必须容纳一个完整帧，
 *     总量超过 FLAC_HEAP_BUDGET 的文件在 extract_info 直接拒绝并打日志；
 *   - 帧缓冲：两块各 4*max_blocksize 字节（4096 块约 16KB，4608 块约 18KB），
 *     交替用作解码目标与 DMA 输出；解码期间其中 [bs, 2bs) 段作为通道 0 暂存。
 *
 * 为什么不用静态数组：链接后剩余 SRAM 只有数 KB，放不下十几 KB 的输入缓冲；
 * 这些缓冲只在播放 FLAC 时存在，会话结束随解码器归还，所以统一走堆。
 *
 * 输出节奏：一块＝一个 FLAC 帧（44.1kHz/4096 帧约 93ms），零拷贝交给 DMA。
 * DMA 读 A 时解码写入 B，下一帧再换回 A，单帧解码（约 40~60ms）与本帧播放
 * 完全重叠，且不会改写 DMA 正在读的缓冲。
 */

#include "audio_codec.h"

#include <string.h>

#define LOG_TAG "audio_dec_flac"

#include "log_svc.h"
#include "os_svc.h"

#include "common.h"
#include "error_code.h"

#include "flac_dec.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define FLAC_SEEK_ATTEMPTS    24u            /**< 定位逼近的最大迭代次数             */
#define FLAC_MAX_ERRORS       32u            /**< 连续坏帧上限                       */
#define FLAC_META_BUF         256u           /**< 单条 Vorbis 注释读取上限           */
#define FLAC_TAG_MAX          63u
#define FLAC_FRAME_SLACK      512u           /**< 帧长相对 STREAMINFO 的余量         */
#define FLAC_HEAP_BUDGET      (48u * 1024u)  /**< 单个 FLAC 会话允许的堆总量         */

/* ================================================================
 *  解码上下文
 * ================================================================ */

typedef struct {
    flac_stream_t st;                    /**< 流参数                       */
    int16_t      *block;                 /**< 双缓冲 A：4*max_frames 字节  */
    int16_t      *block_data;            /**< 当前已解码、待输出的缓冲     */
    uint8_t      *in_buf;                /**< 输入缓冲，按文件帧长申请     */
    uint8_t      *staging;               /**< 双缓冲 B：4*max_frames 字节  */
    uint8_t       hi[FLAC_MAX_CH0_HI_BYTES]; /**< right-side 的通道 0 高位 */
    uint32_t      max_frames;            /**< 块缓冲可容纳的最大帧数       */
    uint32_t      in_size;               /**< 输入缓冲字节数               */
    uint32_t      data_offset;           /**< 音频数据起始偏移             */
    uint32_t      data_size;             /**< 音频数据字节数               */
    uint32_t      in_len;                /**< 输入缓冲中的有效字节数       */
    uint32_t      block_frames;          /**< 当前块总帧数                 */
    uint32_t      block_pos;             /**< 当前块已输出的帧数           */
    uint32_t      skip_frames;           /**< 定位后仍要丢弃的帧数         */
    uint32_t      duration_ms;
    uint8_t       use_stage;             /**< 下一帧解码用 staging（交替） */
    uint8_t       eof;
    uint8_t       errors;
} flac_ctx_t;

/* extract_info 与 init 在同一个解码任务里先后执行，这里保存两者之间的流参数 */
static flac_stream_t s_stream;
static uint32_t      s_in_size;      /**< 按帧长算出的输入缓冲字节数 */
static uint8_t       s_stream_valid;

/* ================================================================
 *  内部辅助
 * ================================================================ */

static uint32_t flac_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t flac_be24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

/* 拷贝 UTF-8 标签，按字符边界截断 */
static void flac_tag_copy(char *dst, uint32_t cap, const char *src, uint32_t len)
{
    uint32_t n = len;

    if (!cap) return;
    if (n > cap - 1u) {
        n = cap - 1u;
        while (n && ((uint8_t)src[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* 读取恰好 n 字节 */
static int flac_read_exact(audio_read_fn_t read, void *ud, uint8_t *buf, uint32_t n)
{
    uint32_t got = 0u;

    if (read(ud, buf, n, &got)) return ERR_IO;
    return (got == n) ? ERR_OK : ERR_IO;
}

/* 解析 VORBIS_COMMENT：只取 TITLE/ARTIST/ALBUM */
static int flac_parse_vorbis(audio_read_fn_t read, audio_seek_fn_t seek, void *ud,
                             uint32_t off, uint32_t len, audio_meta_t *info)
{
    uint8_t  b[4];
    uint8_t  buf[FLAC_META_BUF];
    uint32_t vendor, count, i;
    uint32_t end = off + len;

    if (seek(ud, (int32_t)off, AUDIO_SEEK_SET) < 0) return ERR_IO;
    if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
    vendor = flac_le32(b);
    off += 4u;
    if (vendor > len || off + vendor + 4u > end) return ERR_FRAME;
    off += vendor;

    if (seek(ud, (int32_t)off, AUDIO_SEEK_SET) < 0) return ERR_IO;
    if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
    count = flac_le32(b);
    off += 4u;
    if (count > 64u) count = 64u;          /* 防御：只关心前几条 */

    for (i = 0u; i < count; i++) {
        uint32_t clen, want, k;

        if (off + 4u > end) break;
        if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
        clen = flac_le32(b);
        off += 4u;
        if (clen > end - off) break;

        want = clen < sizeof(buf) ? clen : (uint32_t)sizeof(buf);
        if (flac_read_exact(read, ud, buf, want) != ERR_OK) return ERR_IO;
        off += clen;
        if (seek(ud, (int32_t)off, AUDIO_SEEK_SET) < 0) return ERR_IO;

        for (k = 0u; k < want; k++) {
            if (buf[k] == '=') break;
        }
        if (k >= want || k + 1u >= want) continue;

        {
            const char *key = (const char *)buf;
            const char *val = (const char *)buf + k + 1u;
            uint32_t vlen = want - k - 1u;

            if (k == 5u && memcmp(key, "TITLE", 5) == 0) {
                flac_tag_copy(info->title, sizeof(info->title), val, vlen);
            } else if (k == 6u && memcmp(key, "ARTIST", 6) == 0) {
                flac_tag_copy(info->artist, sizeof(info->artist), val, vlen);
            } else if (k == 5u && memcmp(key, "ALBUM", 5) == 0) {
                flac_tag_copy(info->album, sizeof(info->album), val, vlen);
            }
        }
    }
    return ERR_OK;
}

/* 采样率白名单：与 es8388 设备层保持一致（且 v1 只做到 48kHz） */
static int flac_rate_supported(uint32_t rate)
{
    switch (rate) {
    case 8000u: case 11025u: case 16000u: case 22050u:
    case 32000u: case 44100u: case 48000u:
        return 1;
    default:
        return 0;
    }
}

/* ================================================================
 *  Codec 实现
 * ================================================================ */

static int flac_probe(audio_read_fn_t read, audio_seek_fn_t seek, void *ud)
{
    uint8_t  buf[4];
    uint32_t got = 0u;

    if (read(ud, buf, 4u, &got)) return ERR_IO;
    if (seek) (void)seek(ud, 0, AUDIO_SEEK_SET);
    if (got == 4u && memcmp(buf, "fLaC", 4) == 0) return 100;
    return 0;
}

static int flac_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                             void *ud, audio_meta_t *info)
{
    uint8_t  hdr[4];
    uint32_t pos = 4u, file_size = 0u;
    int      have_stream = 0, rc, last = 0;

    if (!seek) return ERR_NOT_SUPPORT;
    memset(info, 0, sizeof(*info));
    s_stream_valid = 0u;

    if (flac_read_exact(read, ud, hdr, 4u) != ERR_OK) return ERR_IO;
    if (memcmp(hdr, "fLaC", 4) != 0) return ERR_FRAME;

    while (!last) {
        uint8_t  mh[4];
        uint32_t type, len;

        if (flac_read_exact(read, ud, mh, 4u) != ERR_OK) return ERR_IO;
        type = (uint32_t)mh[0] & 0x7Fu;
        len  = flac_be24(mh + 1);
        pos += 4u;
        last = (mh[0] & 0x80u) ? 1 : 0;

        if (type == 0u) {                       /* STREAMINFO */
            uint8_t si[34];
            if (len != 34u) return ERR_FRAME;
            if (flac_read_exact(read, ud, si, 34u) != ERR_OK) return ERR_IO;
            if (flac_streaminfo_parse(si, &s_stream) != FLAC_OK) return ERR_FRAME;
            have_stream = 1;
            pos += 34u;
        } else if (type == 4u) {                /* VORBIS_COMMENT */
            rc = flac_parse_vorbis(read, seek, ud, pos, len, info);
            if (rc != ERR_OK) {
                LOG_W("vorbis comment parse failed: %d", rc);
            }
            pos += len;
            if (seek(ud, (int32_t)pos, AUDIO_SEEK_SET) < 0) return ERR_IO;
        } else {
            pos += len;
            if (seek(ud, (int32_t)pos, AUDIO_SEEK_SET) < 0) return ERR_IO;
        }
    }

    if (!have_stream) return ERR_FRAME;

    {
        int end = seek(ud, 0, AUDIO_SEEK_END);
        if (end < 0) return ERR_IO;
        file_size = (uint32_t)end;
    }
    if (seek(ud, (int32_t)pos, AUDIO_SEEK_SET) < 0) return ERR_IO;
    if (file_size <= pos) return ERR_FRAME;

    /* 产品能力边界：16bit / 单双声道 / ≤48kHz / 单帧放得进输入缓冲 */
    if (s_stream.bps != 16u) {
        LOG_W("unsupported bps: %u", (unsigned)s_stream.bps);
        return ERR_NOT_SUPPORT;
    }
    if (s_stream.channels < 1u || s_stream.channels > 2u) {
        LOG_W("unsupported channels: %u", (unsigned)s_stream.channels);
        return ERR_NOT_SUPPORT;
    }
    if (!flac_rate_supported(s_stream.sample_rate)) {
        LOG_W("unsupported sample rate: %lu", (unsigned long)s_stream.sample_rate);
        return ERR_NOT_SUPPORT;
    }
    if (s_stream.max_blocksize < 16u || s_stream.max_blocksize > FLAC_MAX_BLOCK) {
        LOG_W("unsupported blocksize: %u", (unsigned)s_stream.max_blocksize);
        return ERR_NOT_SUPPORT;
    }
    if (!s_stream.total_samples) {
        LOG_W("stream without total_samples");
        return ERR_NOT_SUPPORT;
    }
    if (!info->title[0] && !info->artist[0] && !info->album[0]) {
        LOG_I("no vorbis tags, fallback to filename");
    }

    /*
     * 输入缓冲按文件的最大帧长分配：常见 44.1kHz 立体声文件 4~14KB，
     * 直接给固定 12KB 会把 885kbps 这类正常无损文件挡在门外。
     * 帧长未声明（0）时先给 10KB，运行时按实际帧长兜底报错。
     */
    {
        uint32_t max_bs = s_stream.max_blocksize;
        uint32_t in_size = s_stream.max_framesize
                         ? (s_stream.max_framesize + FLAC_FRAME_SLACK)
                         : 10240u;
        uint32_t need;

        if (in_size > 4u * max_bs + FLAC_FRAME_SLACK) {
            in_size = 4u * max_bs + FLAC_FRAME_SLACK;
        }
        in_size = (in_size + 63u) & ~63u;
        need = (uint32_t)sizeof(flac_ctx_t) + 4u * max_bs
             + 4u * max_bs + in_size;
        if (need > FLAC_HEAP_BUDGET) {
            LOG_W("needs %lu B heap (budget %lu), frame=%lu block=%u",
                  (unsigned long)need, (unsigned long)FLAC_HEAP_BUDGET,
                  (unsigned long)s_stream.max_framesize, (unsigned)max_bs);
            return ERR_NOT_SUPPORT;
        }
        s_in_size = in_size;
        LOG_I("flac buffers: 2x%lu + in %lu, total %lu",
              (unsigned long)(4u * max_bs), (unsigned long)in_size,
              (unsigned long)need);
    }

    info->sample_rate     = s_stream.sample_rate;
    info->num_channels    = s_stream.channels;
    info->bits_per_sample = 16u;
    info->format          = AUDIO_FORMAT_FLAC;
    info->data_offset     = pos;
    info->data_size       = file_size - pos;
    info->vbr             = 1u;
    info->seekable        = 1u;
    info->duration_ms     = (uint32_t)(s_stream.total_samples * 1000u
                                       / s_stream.sample_rate);
    if (info->duration_ms) {
        info->bitrate_nominal = (uint32_t)((uint64_t)info->data_size * 8u * 1000u
                                           / info->duration_ms);
    }
    s_stream_valid = 1u;

    LOG_I("flac %lu Hz %u ch %u bit, %lu ms, %lu B, tags=%s",
          (unsigned long)info->sample_rate, (unsigned)info->num_channels,
          (unsigned)info->bits_per_sample, (unsigned long)info->duration_ms,
          (unsigned long)info->data_size, info->title[0] ? "yes" : "no");
    return ERR_OK;
}

static void *flac_init(const audio_meta_t *info)
{
    flac_ctx_t *ctx;
    uint32_t    need;
    uint32_t    max_bs;

    if (!s_stream_valid) return NULL;
    max_bs = s_stream.max_blocksize;
    if (max_bs < 16u || max_bs > FLAC_MAX_BLOCK) return NULL;

    need = (uint32_t)sizeof(flac_ctx_t) + 4u * max_bs
         + 4u * max_bs + s_in_size;
    ctx = (flac_ctx_t *)os_svc_malloc(need);
    if (!ctx) {
        LOG_E("no memory for flac context (%lu B)", (unsigned long)need);
        return NULL;
    }
    memset(ctx, 0, sizeof(*ctx));

    ctx->st          = s_stream;
    ctx->max_frames  = max_bs;
    ctx->in_size     = s_in_size;
    ctx->block       = (int16_t *)((uint8_t *)ctx + sizeof(flac_ctx_t));
    ctx->staging     = (uint8_t *)ctx->block + 4u * max_bs;
    ctx->in_buf      = ctx->staging + 4u * max_bs;
    ctx->duration_ms = info->duration_ms;
    ctx->data_offset = info->data_offset;
    ctx->data_size   = info->data_size;

    LOG_I("flac ctx %lu B (2x%lu B frames, in %lu B)", (unsigned long)need,
          (unsigned long)(4u * max_bs), (unsigned long)s_in_size);
    return ctx;
}

/* 把输入缓冲补满；一次读满后每帧只补刚消费掉的字节数 */
static int flac_refill(flac_ctx_t *ctx, audio_read_fn_t read, void *ud)
{
    uint32_t want, got = 0u;
    int rc;

    if (ctx->eof || ctx->in_len >= ctx->in_size) return ERR_OK;
    want = ctx->in_size - ctx->in_len;
    rc = read(ud, ctx->in_buf + ctx->in_len, want, &got);
    if (rc) return rc;
    ctx->in_len += got;
    if (!got) ctx->eof = 1u;
    return ERR_OK;
}

/* 在输入缓冲里找同步字，返回偏移；找不到返回 -1 */
static int flac_find_sync(const uint8_t *p, uint32_t n)
{
    uint32_t i;

    if (n < 2u) return -1;
    for (i = 0u; i + 1u < n; i++) {
        if (p[i] == 0xFFu && (p[i + 1u] & 0xFCu) == 0xF8u) return (int)i;
    }
    return -1;
}

/* 解出下一块；1=成功，0=EOF，负值=错误 */
static int flac_load_block(flac_ctx_t *ctx, audio_read_fn_t read, void *ud)
{
    flac_frame_info_t fi;
    uint32_t filled;
    int rc;

    for (;;) {
        rc = flac_refill(ctx, read, ud);
        if (rc != ERR_OK) return rc;
        if (!ctx->in_len) return 0;

        {
            int off = flac_find_sync(ctx->in_buf, ctx->in_len);

            if (off < 0) {
                /* 保留最后 1 字节，可能是下一帧同步字的前半 */
                if (ctx->in_len > 1u) {
                    ctx->in_buf[0] = ctx->in_buf[ctx->in_len - 1u];
                    ctx->in_len = 1u;
                }
                if (ctx->eof) return 0;
                continue;
            }
            if (off > 0) {
                memmove(ctx->in_buf, ctx->in_buf + off, ctx->in_len - (uint32_t)off);
                ctx->in_len -= (uint32_t)off;
            }
        }

        filled = (ctx->in_len >= ctx->in_size) ? 1u : 0u;
        {
            /* 双缓冲交替：本帧解码到未被 DMA 占用的那一块，输出时零拷贝 */
            int16_t *target = ctx->use_stage ? (int16_t *)ctx->staging : ctx->block;

            rc = flac_frame_decode(&ctx->st, ctx->in_buf, ctx->in_len, target,
                                   ctx->max_frames, ctx->hi, &fi);
            if (rc == FLAC_OK) {
                if (fi.frame_bytes > ctx->in_len) return ERR_FRAME;
                ctx->in_len -= fi.frame_bytes;
                if (ctx->in_len) memmove(ctx->in_buf, ctx->in_buf + fi.frame_bytes, ctx->in_len);
                ctx->block_frames = fi.blocksize;
                ctx->block_pos    = 0u;
                ctx->block_data   = target;
                ctx->use_stage    = (uint8_t)(ctx->use_stage ? 0u : 1u);
                ctx->errors       = 0u;
                return 1;
            }
        }

        /* 数据还没读满：可能只是帧被截断，补数据后原地重试 */
        if (!ctx->eof && !filled) continue;

        /* 缓冲已满且帧头合法：几乎只能是"单帧超过输入缓冲"，直接报错，
         * 不要继续逐字节扫描把后续数据当噪声 */
        {
            flac_frame_info_t hi;
            if (flac_frame_parse(&ctx->st, ctx->in_buf, ctx->in_len, &hi) == FLAC_OK) {
                LOG_E("flac frame too large for input buffer (%lu B)", (unsigned long)ctx->in_len);
                return ERR_NOT_SUPPORT;
            }
        }

        if (++ctx->errors > FLAC_MAX_ERRORS) {
            LOG_E("flac frame errors exceed %u", (unsigned)FLAC_MAX_ERRORS);
            return ERR_FRAME;
        }
        LOG_W("bad frame at input, skip 1 byte (rc=%d)", rc);
        if (ctx->in_len > 1u) {
            memmove(ctx->in_buf, ctx->in_buf + 1u, ctx->in_len - 1u);
            ctx->in_len--;
        } else {
            ctx->in_len = 0u;
        }
        if (ctx->eof && ctx->in_len < 6u) return 0;
    }
}

static int flac_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                             uint8_t **pcm_out, uint32_t *pcm_bytes,
                             uint32_t *samples)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;

    for (;;) {
        uint32_t remain, n;
        const uint8_t *p;
        int rc;

        if (ctx->block_pos >= ctx->block_frames) {
            rc = flac_load_block(ctx, read, ud);
            if (rc <= 0) return rc;
            /* 定位后丢弃块内前若干帧 */
            if (ctx->skip_frames) {
                if (ctx->skip_frames >= ctx->block_frames) {
                    ctx->skip_frames -= ctx->block_frames;
                    ctx->block_frames = 0u;
                    ctx->block_pos    = 0u;
                    continue;
                }
                ctx->block_pos = ctx->skip_frames;
                ctx->skip_frames = 0u;
            }
        }

        remain = ctx->block_frames - ctx->block_pos;
        /* 一块＝一帧：整帧零拷贝交给 DMA，另一块缓冲留给下一帧解码，
         * DMA 正在读的缓冲在本次传输结束前不会被改写 */
        n = remain;
        p = (const uint8_t *)ctx->block_data + ctx->block_pos * 4u;

        ctx->block_pos += n;
        *pcm_out   = (uint8_t *)p;
        *pcm_bytes = n * 4u;
        *samples   = n;
        return 1;
    }
}

static void flac_deinit(void *ctx)
{
    if (ctx) os_svc_free(ctx);
}

/*
 * 定位：先按线性比例估算字节位置，读一帧帧头拿到起始采样号，据此收紧
 * 「目标之前的字节位置」与「目标之后的字节位置」两个边界，再在边界内用
 * 线性插值与二分交替逼近，直到目标采样落在某帧范围内。
 * FLAC 各帧压缩率不同，估算可能偏前或偏后几十到几百 KB，只向一个方向
 * 扫描无法覆盖；校正后的前导采样由 decode_frame 丢弃，定位精确到采样。
 */
static int flac_seek(void *ctx_, audio_read_fn_t read, audio_seek_fn_t seek,
                     void *ud, uint32_t target_ms, uint32_t *actual_ms)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;
    uint64_t target_sample, total;
    uint32_t start, end, attempt;
    uint32_t frame_pos = 0u, skip = 0u;
    uint32_t lo, hi;
    uint64_t lo_s, hi_s;
    int found = 0, resume;

    if (!seek || !actual_ms) return ERR_NOT_SUPPORT;
    if (!ctx->st.total_samples || !ctx->data_size) return ERR_NOT_SUPPORT;

    /* 失败时回到进入前的位置，尽量不打断正在播放的数据 */
    resume = seek(ud, 0, AUDIO_SEEK_CUR);
    if (resume < 0) return ERR_IO;

    total = ctx->st.total_samples;
    target_sample = (uint64_t)target_ms * ctx->st.sample_rate / 1000u;
    if (target_sample >= total) target_sample = total - 1u;
    end  = ctx->data_offset + ctx->data_size;
    lo   = ctx->data_offset;
    lo_s = 0u;
    hi   = end;
    hi_s = total;
    start = ctx->data_offset
          + (uint32_t)(target_sample * (uint64_t)ctx->data_size / total);

    for (attempt = 0u; attempt < FLAC_SEEK_ATTEMPTS && !found; attempt++) {
        flac_frame_info_t fi;
        uint32_t got = 0u, i, next;
        int got_frame = 0;

        if (start < lo) start = lo;
        if (start >= hi) start = hi - 1u;
        if (seek(ud, (int32_t)start, AUDIO_SEEK_SET) < 0) return ERR_IO;
        if (read(ud, ctx->in_buf, ctx->in_size, &got)) return ERR_IO;
        if (got < 8u) break;

        for (i = 0u; i + 8u < got; i++) {
            if (ctx->in_buf[i] != 0xFFu || (ctx->in_buf[i + 1u] & 0xFCu) != 0xF8u) continue;
            if (flac_frame_parse(&ctx->st, ctx->in_buf + i, got - i, &fi) != FLAC_OK) continue;
            got_frame = 1;
            frame_pos = start + i;
            break;
        }
        if (!got_frame) {
            start += got - 16u;
            continue;
        }

        if (fi.start_sample <= target_sample
            && target_sample < fi.start_sample + fi.blocksize) {
            skip  = (uint32_t)(target_sample - fi.start_sample);
            found = 1;
            break;
        }

        /* 收紧边界：本帧在目标之后则抬高上界，否则用帧尾抬高下界 */
        if (fi.start_sample > target_sample) {
            if (frame_pos < hi) {
                hi   = frame_pos;
                hi_s = fi.start_sample;
            }
        } else {
            uint64_t frame_end = fi.start_sample + fi.blocksize;

            if (frame_pos >= lo) {
                lo = frame_pos;
                if (frame_end > lo_s) lo_s = frame_end;
            }
        }
        if (hi <= lo + 1u || hi_s <= lo_s) break;

        if ((attempt & 1u) != 0u) {
            next = lo + (hi - lo) / 2u;
        } else {
            uint64_t off = (target_sample > lo_s) ? (target_sample - lo_s) : 0u;

            next = lo + (uint32_t)((uint64_t)(hi - lo) * off / (hi_s - lo_s));
        }
        if (next <= lo) next = lo + 1u;
        if (next >= hi) next = hi - 1u;
        if (next == start && hi > lo + 2u) next = lo + (hi - lo) / 2u;
        start = next;
    }

    if (!found) {
        LOG_W("seek failed near %lu ms", (unsigned long)target_ms);
        /* 回到原文件位置并从下一个同步字重新开始，保持会话可继续 */
        (void)seek(ud, resume, AUDIO_SEEK_SET);
        ctx->in_len       = 0u;
        ctx->eof          = 0u;
        ctx->block_frames = 0u;
        ctx->block_pos    = 0u;
        ctx->skip_frames  = 0u;
        return ERR_NOT_SUPPORT;
    }

    if (seek(ud, (int32_t)frame_pos, AUDIO_SEEK_SET) < 0) return ERR_IO;
    ctx->in_len       = 0u;
    ctx->eof          = 0u;
    ctx->errors       = 0u;
    ctx->block_frames = 0u;
    ctx->block_pos    = 0u;
    ctx->skip_frames  = skip;

    *actual_ms = (uint32_t)(target_sample * 1000u / ctx->st.sample_rate);
    return ERR_OK;
}

const audio_codec_ops_t flac_codec_ops = {
    .probe        = flac_probe,
    .extract_info = flac_extract_info,
    .init         = flac_init,
    .decode_frame = flac_decode_frame,
    .deinit       = flac_deinit,
    .seek         = flac_seek,
    .double_buffered = 1u,
};
