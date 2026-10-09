#include "audio_codec.h"

#define LOG_TAG "audio_dec_mp3"

#include <string.h>

#include "log_svc.h"
#include "os_svc.h"
#include "error_code.h"

#include "mp3dec.h"

extern const audio_codec_ops_t mp3_codec_ops;

/* ================================================================
 *  配置常量
 * ================================================================ */

#define MP3_IN_BUF_SIZE      (5 * 1024)  /**< 输入流缓冲：一次读 5KB           */
#define MP3_PCM_SAMPLES      1152        /**< 每帧最大采样数（MPEG1 Layer3）    */
#define MP3_PCM_SIZE         (MP3_PCM_SAMPLES * 2 * sizeof(short)) /**< 立体声 16bit */

#define MP3_ID3V2_HEADER_SIZE  10        /**< ID3V2 头部大小（字节）     */
#define MP3_ID3V1_SIZE         128       /**< ID3V1 标签大小（字节）     */
#define MP3_PROBE_SIZE         4096      /**< 探测读取量（字节）         */

/* ================================================================
 *  解码上下文（缓冲区内嵌结构体，一次 malloc）
 * ================================================================ */

typedef struct {
    const audio_codec_ops_t *ops;    /* 回指 ops，服务层可通过 ctx->ops 回调 */

    /* 输入缓冲（压缩数据流） */
    uint8_t   in_buf[MP3_IN_BUF_SIZE];
    uint8_t  *readptr;
    int       bytesleft;

    /* Helix 解码器句柄 */
    HMP3Decoder decoder;

    /* PCM 双缓冲（交替输出，配合 DMA ping-pong） */
    uint8_t   pcm_a[MP3_PCM_SIZE];
    uint8_t   pcm_b[MP3_PCM_SIZE];
    uint8_t   use_pcm_b;           /**< 0=本次输出 pcm_a, 1=本次输出 pcm_b */

    uint16_t  samples_per_frame;     /* 每帧采样数（1152 或 576） */
} mp3_ctx_t;

/* ================================================================
 *  内部辅助函数
 * ================================================================ */

/* ID3V2 synchsafe 整数 → 普通整数 */
static uint32_t unsynchsafe(const uint8_t *p)
{
    return ((uint32_t)p[0] << 21) | ((uint32_t)p[1] << 14)
         | ((uint32_t)p[2] << 7)  | p[3];
}

/* 安全拷贝字符串（dst 以 '\0' 结尾） */
static void safe_strcpy(char *dst, const char *src, uint32_t src_len,
                        uint32_t dst_size)
{
    uint32_t n = src_len < (dst_size - 1) ? src_len : (dst_size - 1);
    memcpy(dst, src, n);
    dst[n] = '\0';
}

/* ================================================================
 *  ID3V2 解析
 * ================================================================ */

static void parse_id3v2(const uint8_t *buf, uint32_t size,
                         audio_meta_t *info)
{
    uint32_t pos = MP3_ID3V2_HEADER_SIZE;

    while (pos + 10 <= size) {
        /* 帧头：4 字节 ID + 4 字节 size + 2 字节 flags */
        const uint8_t *frame = buf + pos;
        if (frame[0] == 0) break; /* padding 开始 */

        uint32_t frame_size = (uint32_t)frame[4] << 24
                            | (uint32_t)frame[5] << 16
                            | (uint32_t)frame[6] << 8
                            | frame[7];
        if (frame_size == 0) break;

        uint32_t data_off = pos + 10;
        if (data_off + frame_size > size) break;

        /* 编码字节标识：0x00=ISO-8859-1, 0x01=UTF16, 0x03=UTF8 */
        /* 注意：0x00 时实际内容可能为 GBK  */
        const uint8_t *text = buf + data_off + 1;
        uint32_t text_len = (frame_size > 1) ? (frame_size - 1) : 0;

        /* TIT2 / TPE1 / TALB */
        if (memcmp(frame, "TIT2", 4) == 0 || memcmp(frame, "TT2", 3) == 0) {
            safe_strcpy(info->title, (const char *)text, text_len, sizeof(info->title));
        } else if (memcmp(frame, "TPE1", 4) == 0 || memcmp(frame, "TP1", 3) == 0) {
            safe_strcpy(info->artist, (const char *)text, text_len, sizeof(info->artist));
        } else if (memcmp(frame, "TALB", 4) == 0 || memcmp(frame, "TAL", 3) == 0) {
            safe_strcpy(info->album, (const char *)text, text_len, sizeof(info->album));
        }

        pos += 10 + frame_size;
    }
}

/* ================================================================
 *  ID3V1 解析
 * ================================================================ */

static void parse_id3v1(const uint8_t *buf, audio_meta_t *info)
{
    if (memcmp(buf, "TAG", 3) != 0) return;

    /* title 已有 ID3V2 值则不覆盖  */
    if (info->title[0] == '\0') {
        safe_strcpy(info->title, (const char *)(buf + 3), 30, sizeof(info->title));
    }
    if (info->artist[0] == '\0') {
        safe_strcpy(info->artist, (const char *)(buf + 33), 30, sizeof(info->artist));
    }
    if (info->album[0] == '\0') {
        safe_strcpy(info->album, (const char *)(buf + 63), 30, sizeof(info->album));
    }
}

/* ================================================================
 *  Xing / VBRI 解析：获取 VBR 总帧数
 * ================================================================ */

static uint32_t find_xing_total_frames(const uint8_t *buf, uint32_t len,
                                        int offset, int version, int nch)
{
    /* 计算 Xing 头偏移（MPEG1 vs MPEG2/2.5，立体声 vs 单声道） */
    uint32_t xing_off;
    if (version == MPEG1) {
        xing_off = (nch == 2) ? (uint32_t)(offset + 36) : (uint32_t)(offset + 21);
    } else {
        xing_off = (nch == 2) ? (uint32_t)(offset + 21) : (uint32_t)(offset + 13);
    }

    /* Xing 帧 */
    if (xing_off + 8 <= len
        && (memcmp(buf + xing_off, "Xing", 4) == 0
         || memcmp(buf + xing_off, "Info", 4) == 0)) {
        if (buf[xing_off + 7] & 0x01) {
            return (uint32_t)buf[xing_off + 8]  << 24
                 | (uint32_t)buf[xing_off + 9]  << 16
                 | (uint32_t)buf[xing_off + 10] << 8
                 | buf[xing_off + 11];
        }
    }

    /* VBRI 帧 */
    uint32_t vbri_off = (uint32_t)(offset + 4 + 32);
    if (vbri_off + 4 <= len && memcmp(buf + vbri_off, "VBRI", 4) == 0) {
        return (uint32_t)buf[vbri_off + 10] << 24
             | (uint32_t)buf[vbri_off + 11] << 16
             | (uint32_t)buf[vbri_off + 12] << 8
             | buf[vbri_off + 13];
    }

    return 0;
}

/* ================================================================
 *  Codec 实现
 * ================================================================ */

int mp3_probe(audio_read_fn_t read, audio_seek_fn_t seek, void *ud)
{
    uint8_t  buf[4];
    uint32_t got;

    if (read(ud, buf, sizeof(buf), &got)) return ERR_IO;
    if (seek) seek(ud, 0, AUDIO_SEEK_SET);

    /* ID3V2 头 */
    if (got >= 3 && memcmp(buf, "ID3", 3) == 0)   return 100;
    /* MPEG 同步字 0xFFE0 */
    if (got >= 2 && buf[0] == 0xFF
        && (buf[1] & 0xE0) == 0xE0)              return 90;
    return 0;
}

int mp3_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                      void *ud, audio_meta_t *info)
{
    uint8_t *buf;
    uint32_t  got;
    uint32_t  datastart = 0;
    int       ret = ERR_OK;
    int       offset;
    HMP3Decoder dec = NULL;
    int         rc;
    uint32_t    total_frames;

    buf = os_svc_malloc(MP3_PROBE_SIZE);
    if (!buf) return ERR_NO_MEM;

    memset(info, 0, sizeof(*info));

    /* ── 1. 读取 ID3V2 头部 ── */
    if (read(ud, buf, MP3_ID3V2_HEADER_SIZE, &got)) { ret = ERR_IO; goto exit; }
    if (got < MP3_ID3V2_HEADER_SIZE)                { ret = ERR_IO; goto exit; }

    if (memcmp(buf, "ID3", 3) == 0) {
        uint32_t tag_size = unsynchsafe(buf + 6) + MP3_ID3V2_HEADER_SIZE;
        uint32_t read_size = tag_size < MP3_PROBE_SIZE ? tag_size : MP3_PROBE_SIZE;

        if (read(ud, buf, read_size, &got))         { ret = ERR_IO; goto exit; }
        if (got > MP3_ID3V2_HEADER_SIZE) {
            parse_id3v2(buf, got, info);
        }
        datastart = tag_size;
    }

    /* ── 2. 读取 ID3V1（文件末尾 128 字节，补充 title/artist）── */
    if (seek) {
        if (seek(ud, -MP3_ID3V1_SIZE, AUDIO_SEEK_END) >= 0) {
            if (read(ud, buf, MP3_ID3V1_SIZE, &got) == 0
                && got == MP3_ID3V1_SIZE) {
                parse_id3v1(buf, info);
            }
        }
    }

    /* ── 3. 回到数据起始 → 读探测块 → 找同步字 ── */
    if (seek) seek(ud, (int32_t)datastart, AUDIO_SEEK_SET);

    if (read(ud, buf, MP3_PROBE_SIZE, &got))        { ret = ERR_IO;   goto exit; }
    if (got < 4)                                    { ret = ERR_IO;   goto exit; }

    offset = MP3FindSyncWord(buf, (int)got);
    if (offset < 0)                                 { ret = ERR_FRAME; goto exit; }

    /* ── 4. 获取首帧信息 ── */
    dec = MP3InitDecoder();
    if (!dec)                                           { ret = ERR_NO_MEM; goto exit; }

    {
        MP3FrameInfo fi;
        rc = MP3GetNextFrameInfo(dec, &fi, buf + offset);
        MP3FreeDecoder(dec);
        dec = NULL;
        if (rc)                                         { ret = ERR_FRAME; goto exit; }

        info->sample_rate     = fi.samprate;
        info->num_channels    = (uint8_t)fi.nChans;
        info->bits_per_sample = 16;
        info->bitrate_nominal = fi.bitrate;
        info->format          = AUDIO_FORMAT_MP3;

        /* ── 5. VBR / CBR 时长计算 ── */
        total_frames = find_xing_total_frames(buf, (uint32_t)got, offset,
                                               fi.version, fi.nChans);

        if (total_frames > 0) {
            info->vbr = 1;
            uint16_t spf = (fi.version == MPEG1) ? 1152 : 576;
            info->duration_ms = (uint64_t)total_frames * spf * 1000 / fi.samprate;
        } else {
            info->vbr = 0;
            uint32_t file_size = 0;
            if (seek) {
                file_size = (uint32_t)seek(ud, 0, AUDIO_SEEK_END);
                seek(ud, (int32_t)datastart, AUDIO_SEEK_SET);
            }
            if (file_size > datastart && fi.bitrate > 0) {
                info->duration_ms = (uint64_t)(file_size - datastart)
                                  * 8000 / fi.bitrate;
            }
        }
    }

    /* ── 6. 恢复 read 指针到数据起始，为后续解码准备 ── */
    if (seek) seek(ud, (int32_t)datastart, AUDIO_SEEK_SET);

exit:
    if (dec) MP3FreeDecoder(dec);
    os_svc_free(buf);
    return ret;
}

void *mp3_init(const audio_meta_t *info)
{
    mp3_ctx_t *ctx = os_svc_malloc(sizeof(mp3_ctx_t));
    if (!ctx) return NULL;

    memset(ctx, 0, sizeof(*ctx));
    ctx->ops = &mp3_codec_ops;
    ctx->decoder = MP3InitDecoder();
    if (!ctx->decoder) {
        os_svc_free(ctx);
        return NULL;
    }

    ctx->samples_per_frame = (info->sample_rate >= 32000) ? 1152 : 576;
    return ctx;
}

int mp3_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                      uint8_t **pcm_out, uint32_t *pcm_bytes,
                      uint32_t *samples)
{
    mp3_ctx_t *ctx = (mp3_ctx_t *)ctx_;

    /* 循环：直到找到同步字并解码一帧，或 EOF */
    for (;;) {
        /* 补充输入数据 */
        if (ctx->bytesleft < MAINBUF_SIZE * 2) {
            memmove(ctx->in_buf, ctx->readptr, (uint32_t)ctx->bytesleft);
            uint32_t want = sizeof(ctx->in_buf) - (uint32_t)ctx->bytesleft;
            uint32_t got  = 0;

            int rc = read(ud, ctx->in_buf + ctx->bytesleft, want, &got);
            if (rc) return rc;
            ctx->bytesleft += (int)got;
            ctx->readptr    = ctx->in_buf;

            /* 读不到数据且剩余不足 4 字节 → 真正 EOF */
            if (got == 0 && ctx->bytesleft < 4) return 0;
        }

        /* 找同步字 */
        int off = MP3FindSyncWord(ctx->readptr, ctx->bytesleft);
        if (off < 0) {
            /* 未找到同步字但缓冲里还有数据 → 丢弃 1 字节后重试 */
            if (ctx->bytesleft > 0) {
                ctx->readptr++;
                ctx->bytesleft--;
                continue;
            }
            return 0;
        }
        ctx->readptr    += off;
        ctx->bytesleft  -= off;

        /* 解码（交替输出到 pcm_a / pcm_b，配合上层 DMA ping-pong） */
        uint8_t *out = ctx->use_pcm_b ? ctx->pcm_b : ctx->pcm_a;

        int err = MP3Decode(ctx->decoder, &ctx->readptr, &ctx->bytesleft,
                             (short *)out, 0);
        if (err) {
            /* 解码失败 → 跳过本帧，继续搜索下一帧 */
            continue;
        }
        /* 解码成功 → 下次切换到另一个缓冲 */
        ctx->use_pcm_b = (uint8_t)(!ctx->use_pcm_b);

        MP3FrameInfo fi;
        MP3GetLastFrameInfo(ctx->decoder, &fi);

        /* 单声道 → 立体声原地扩展（从末尾向前，避免覆盖） */
        if (fi.nChans == 1) {
            int16_t *p = (int16_t *)out;
            int32_t  n = (int32_t)fi.outputSamps;
            for (int32_t i = n - 1; i >= 0; i--) {
                int16_t s = p[i];
                p[i * 2]     = s;
                p[i * 2 + 1] = s;
            }
            *pcm_bytes = (uint32_t)n * sizeof(short) * 2;  /* 扩展为立体声 */
            *samples   = (uint32_t)n;
        } else {
            *pcm_bytes = (uint32_t)fi.outputSamps * sizeof(short);
            *samples   = (uint32_t)fi.outputSamps / 2;
        }

        *pcm_out   = out;
        return 1;
    }
}

void mp3_deinit(void *ctx)
{
    if (ctx) {
        mp3_ctx_t *c = (mp3_ctx_t *)ctx;
        if (c->decoder) MP3FreeDecoder(c->decoder);
        os_svc_free(ctx);
    }
}

const audio_codec_ops_t mp3_codec_ops = {
    .probe        = mp3_probe,
    .extract_info = mp3_extract_info,
    .init         = mp3_init,
    .decode_frame = mp3_decode_frame,
    .deinit       = mp3_deinit,
};
