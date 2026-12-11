/**
 * @file    audio_dec_mp3.c
 * @brief   MP3 元数据解析、逐帧解码与定位
 */

#include "audio_codec.h"

#define LOG_TAG "audio_dec_mp3"

#include <string.h>

#include "log_svc.h"
#include "os_svc.h"
#include "error_code.h"

#include "mp3dec.h"

/* ================================================================
 *  配置常量
 * ================================================================ */

#define MP3_IN_BUF_SIZE      (4 * 1024)  /**< 输入流缓冲：一次读 4KB，须大于 2×MAINBUF_SIZE 与单帧最大长度 */
#define MP3_PCM_SAMPLES      1152        /**< 每帧最大采样数（MPEG1 Layer3）    */
#define MP3_PCM_SIZE         (MP3_PCM_SAMPLES * 2 * sizeof(short)) /**< 立体声 16bit */

#define MP3_ID3V2_HEADER_SIZE  10        /**< ID3V2 头部大小（字节）     */
#define MP3_ID3V1_SIZE         128       /**< ID3V1 标签大小（字节）     */
#define MP3_PROBE_SIZE         4096      /**< 探测读取量（字节）         */
#define MP3_SEEK_PREROLL_MS    300u     /**< 重建位储存所需预解码时长 */
#define MP3_SEEK_END_MARGIN_MS 1000u     /**< 尾部预留，避免预解码直接越过 EOF */
#define MP3_XING_TOC_SIZE      100u     /**< Xing 百分比索引长度 */
#define MP3_MAX_DECODE_ERRORS  64u       /**< 连续坏帧上限 */

/* ================================================================
 *  解码上下文（缓冲区内嵌结构体，一次 malloc）
 * ================================================================ */

typedef struct {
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
    uint8_t   eof;                 /**< 数据源已到末尾 */

    uint32_t duration_ms;            /**< 曲目时长（毫秒） */
    uint32_t sample_rate;
    uint32_t bitrate;
    uint32_t audio_start;            /**< 首帧在数据源中的字节位置 */
    uint32_t audio_bytes;
    uint8_t toc[MP3_XING_TOC_SIZE];
    uint8_t index_ready;
    uint8_t has_toc;
    uint8_t variable_bitrate;
    uint8_t frames_seen;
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

/* 大端字段读取只在已检查边界后使用 */
static uint32_t mp3_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | p[3];
}

/* 完整 ID3v2 头对应的音频起点，包含 v2.4 的可选 footer。 */
static uint32_t mp3_audio_start(const uint8_t *header)
{
    if (memcmp(header, "ID3", 3) != 0) return 0u;
    return unsynchsafe(header + 6) + MP3_ID3V2_HEADER_SIZE +
           (header[3] == 4u && (header[5] & 0x10u) ? MP3_ID3V2_HEADER_SIZE : 0u);
}

/* 查找 Xing/Info 标记，兼容 CRC 偏移；未找到时返回 len。 */
static uint32_t mp3_xing_offset(const uint8_t *buf, uint32_t len,
                                uint32_t frame, int version, int channels)
{
    uint32_t off = frame + (version == MPEG1 ? (channels == 2 ? 36u : 21u) :
                                                             (channels == 2 ? 21u : 13u));
    if (off + 4u <= len && !(buf[frame + 1u] & 1u) &&
        memcmp(buf + off, "Xing", 4) && memcmp(buf + off, "Info", 4)) off += 2u;
    if (off + 4u <= len && (!memcmp(buf + off, "Xing", 4) || !memcmp(buf + off, "Info", 4)))
        return off;
    return len;
}

/* 读取完整 UTF-8 字符，拒绝过长编码、代理项和截断序列 */
static uint32_t id3_read_utf8(const uint8_t *src, uint32_t size, uint32_t *code)
{
    uint32_t count, i, value, minimum;

    if (!size) return 0;
    if (src[0] < 0x80) { *code = src[0]; return 1; }
    if (src[0] >= 0xC2 && src[0] <= 0xDF) {
        count = 2; value = src[0] & 0x1F; minimum = 0x80;
    } else if (src[0] >= 0xE0 && src[0] <= 0xEF) {
        count = 3; value = src[0] & 0x0F; minimum = 0x800;
    } else if (src[0] >= 0xF0 && src[0] <= 0xF4) {
        count = 4; value = src[0] & 0x07; minimum = 0x10000;
    } else return 0;
    if (count > size) return 0;
    for (i = 1; i < count; i++) {
        if ((src[i] & 0xC0) != 0x80) return 0;
        value = (value << 6) | (src[i] & 0x3F);
    }
    if (value < minimum || value > 0x10FFFF || (value >= 0xD800 && value <= 0xDFFF)) return 0;
    *code = value;
    return count;
}

/* 识别编码 0 中完整的 UTF-8，截断时保留字符边界 */
static uint8_t id3_is_utf8(const uint8_t *src, uint32_t size)
{
    uint32_t used, code;

    while (size && *src) {
        used = id3_read_utf8(src, size, &code);
        if (!used) return 0;
        src += used;
        size -= used;
    }
    return 1;
}

/* UTF-16 按完整码点读取，兼容大小端及代理对 */
static uint32_t id3_read_utf16(const uint8_t *src, uint32_t size,
                               uint8_t little, uint32_t *code)
{
    uint32_t first, second;

    if (size < 2u) return 0;
    first = little ? src[0] | ((uint32_t)src[1] << 8) : ((uint32_t)src[0] << 8) | src[1];
    *code = first;
    if (first < 0xD800 || first > 0xDFFF) return 2;
    *code = '?';
    if (first > 0xDBFF || size < 4u) return 2;
    second = little ? src[2] | ((uint32_t)src[3] << 8) : ((uint32_t)src[2] << 8) | src[3];
    if (second < 0xDC00 || second > 0xDFFF) return 2;
    *code = 0x10000u + ((first - 0xD800u) << 10) + second - 0xDC00u;
    return 4;
}

/* 输出空间不足时不写半个字符 */
static uint32_t id3_write_utf8(char *dst, uint32_t space, uint32_t code)
{
    uint32_t count = code < 0x80 ? 1u : code < 0x800 ? 2u : code < 0x10000 ? 3u : 4u;

    if (count > space) return 0;
    if (count == 1u) dst[0] = (char)code;
    else {
        uint32_t i, value = code;
        for (i = count - 1u; i > 0u; i--) {
            dst[i] = (char)(0x80 | (value & 0x3F));
            value >>= 6;
        }
        dst[0] = (char)((count == 2u ? 0xC0 : count == 3u ? 0xE0 : 0xF0) | value);
    }
    return count;
}

/* UTF-8 / UTF-16 输出 UTF-8；单字节标签保留原始字节 */
static void id3_decode_text(char *dst, uint32_t capacity, const uint8_t *src,
                            uint32_t size, uint8_t encoding)
{
    uint32_t used, count, code, out = 0;
    uint8_t little = encoding == 1u;

    dst[0] = '\0';
    if (encoding > 3u) return;
    if ((encoding == 1u || encoding == 2u) && size >= 2u &&
        ((src[0] == 0xFF && src[1] == 0xFE) || (src[0] == 0xFE && src[1] == 0xFF))) {
        little = src[0] == 0xFF;
        src += 2; size -= 2;
    }
    if ((encoding == 0u || encoding == 3u) && size >= 3u &&
        memcmp(src, "\xEF\xBB\xBF", 3) == 0) {
        src += 3; size -= 3;
        encoding = 3u;
    }
    if (encoding == 0u && id3_is_utf8(src, size)) encoding = 3u;
    while (size) {
        if (encoding == 1u || encoding == 2u)
            used = id3_read_utf16(src, size, little, &code);
        else if (encoding == 3u) {
            used = id3_read_utf8(src, size, &code);
            if (!used) { used = 1; code = '?'; }
        } else { used = 1; code = src[0]; }
        if (!used || !code) break;
        if (code < 0x20 || code == 0x7F) code = ' ';
        if (encoding == 0u) {
            if (out + 1u >= capacity) break;
            dst[out] = (char)code;
            count = 1u;
        } else {
            count = id3_write_utf8(dst + out, capacity - 1u - out, code);
            if (!count) break;
        }
        out += count;
        src += used;
        size -= used;
    }
    while (out && dst[out - 1u] == ' ') out--;
    dst[out] = '\0';
}

/* 支持 ID3v2.2 / 2.3 / 2.4 的常用文本帧；不解读压缩或加密帧 */
static void parse_id3v2(const uint8_t *buf, uint32_t size, audio_meta_t *info)
{
    uint32_t pos = MP3_ID3V2_HEADER_SIZE;
    uint8_t version = buf[3];
    uint32_t header = version == 2u ? 6u : 10u;

    if (version < 2u || version > 4u || (buf[5] & 0x80u)) return;
    if (version == 2u && (buf[5] & 0x40u)) return;
    if (version >= 3u && (buf[5] & 0x40u)) {
        uint32_t extra;
        if (size - pos < 4u) return;
        extra = version == 4u ? unsynchsafe(buf + pos) :
            ((uint32_t)buf[pos] << 24) | ((uint32_t)buf[pos + 1] << 16) |
            ((uint32_t)buf[pos + 2] << 8) | buf[pos + 3];
        if (version == 3u) {
            if (extra > size - pos - 4u) return;
            extra += 4u;
        }
        if (extra < 4u || extra > size - pos) return;
        pos += extra;
    }
    while (pos <= size && size - pos >= header) {
        const uint8_t *frame = buf + pos;
        uint32_t length;
        char *target = NULL;
        if (!frame[0]) break;
        if (version == 2u)
            length = ((uint32_t)frame[3] << 16) | ((uint32_t)frame[4] << 8) | frame[5];
        else if (version == 4u) length = unsynchsafe(frame + 4);
        else length = ((uint32_t)frame[4] << 24) | ((uint32_t)frame[5] << 16) |
                      ((uint32_t)frame[6] << 8) | frame[7];
        if (!length || length > size - pos - header) break;
        if (memcmp(frame, version == 2u ? "TT2" : "TIT2", version == 2u ? 3u : 4u) == 0)
            target = info->title;
        else if (memcmp(frame, version == 2u ? "TP1" : "TPE1", version == 2u ? 3u : 4u) == 0)
            target = info->artist;
        else if (memcmp(frame, version == 2u ? "TAL" : "TALB", version == 2u ? 3u : 4u) == 0)
            target = info->album;
        if (target && length > 1u && (version == 2u || frame[9] == 0u))
            id3_decode_text(target, sizeof(info->title), frame + header + 1u,
                            length - 1u, frame[header]);
        pos += header + length;
    }
}

/* ID3v1 只补充缺失字段，保留原始文本并去除尾部空格 */
static void parse_id3v1(const uint8_t *buf, audio_meta_t *info)
{
    if (memcmp(buf, "TAG", 3) != 0) return;
    if (!info->title[0]) id3_decode_text(info->title, sizeof(info->title), buf + 3, 30, 0);
    if (!info->artist[0]) id3_decode_text(info->artist, sizeof(info->artist), buf + 33, 30, 0);
    if (!info->album[0]) id3_decode_text(info->album, sizeof(info->album), buf + 63, 30, 0);
}

/* ================================================================
 *  Xing / VBRI 解析：获取 VBR 总帧数
 * ================================================================ */

static uint32_t find_xing_total_frames(const uint8_t *buf, uint32_t len,
                                        int offset, int version, int nch, uint8_t *vbr)
{
    uint32_t xing = mp3_xing_offset(buf, len, (uint32_t)offset, version, nch);
    uint32_t vbri = (uint32_t)offset + 36u;

    *vbr = 0u;
    if (len - xing >= 12u && (mp3_be32(buf + xing + 4u) & 1u)) {
        *vbr = memcmp(buf + xing, "Xing", 4) == 0;
        return mp3_be32(buf + xing + 8u);
    }
    if (vbri + 18u <= len && memcmp(buf + vbri, "VBRI", 4) == 0) {
        *vbr = 1u;
        return mp3_be32(buf + vbri + 14u);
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

    datastart = mp3_audio_start(buf);
    if (datastart) {
        uint32_t read_size = datastart < MP3_PROBE_SIZE ? datastart : MP3_PROBE_SIZE;

        if (read(ud, buf + MP3_ID3V2_HEADER_SIZE,
                 read_size - MP3_ID3V2_HEADER_SIZE, &got)) { ret = ERR_IO; goto exit; }
        got += MP3_ID3V2_HEADER_SIZE;
        if (got > MP3_ID3V2_HEADER_SIZE) {
            parse_id3v2(buf, got, info);
        }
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
    if (seek && seek(ud, (int32_t)datastart, AUDIO_SEEK_SET) < 0) {
        ret = ERR_IO;
        goto exit;
    }

    if (read(ud, buf, MP3_PROBE_SIZE, &got))        { ret = ERR_IO;   goto exit; }
    if (got < 4)                                    { ret = ERR_IO;   goto exit; }

    offset = MP3FindSyncWord(buf, (int)got);
    if (offset < 0 || (uint32_t)offset + 6u > got)    { ret = ERR_FRAME; goto exit; }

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
                                               fi.version, fi.nChans, &info->vbr);

        if (total_frames > 0) {
            uint16_t spf = (fi.version == MPEG1) ? 1152 : 576;
            info->duration_ms = (uint64_t)total_frames * spf * 1000 / fi.samprate;
        } else {
            info->vbr = 0;
            uint32_t file_size = 0;
            if (seek) {
                int end = seek(ud, 0, AUDIO_SEEK_END);
                if (end < 0) { ret = end; goto exit; }
                file_size = (uint32_t)end;
                seek(ud, (int32_t)datastart, AUDIO_SEEK_SET);
            }
            if (file_size > datastart && fi.bitrate > 0) {
                info->duration_ms = (uint64_t)(file_size - datastart)
                                  * 8000 / fi.bitrate;
            }
        }
    }

    /* ── 6. 恢复 read 指针到数据起始，为后续解码准备 ── */
    if (seek && seek(ud, (int32_t)datastart, AUDIO_SEEK_SET) < 0) ret = ERR_IO;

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
    ctx->decoder = MP3InitDecoder();
    if (!ctx->decoder) {
        os_svc_free(ctx);
        return NULL;
    }

    ctx->duration_ms = info->duration_ms;
    ctx->sample_rate = info->sample_rate;
    ctx->bitrate = info->bitrate_nominal;
    ctx->variable_bitrate = info->vbr;
    return ctx;
}

int mp3_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                      uint8_t **pcm_out, uint32_t *pcm_bytes,
                      uint32_t *samples)
{
    mp3_ctx_t *ctx = (mp3_ctx_t *)ctx_;
    uint32_t errors = 0;

    /* 循环：直到找到同步字并解码一帧，或 EOF */
    for (;;) {
        /* 补充输入数据 */
        if (!ctx->eof && ctx->bytesleft < MAINBUF_SIZE * 2) {
            if (ctx->bytesleft)
                memmove(ctx->in_buf, ctx->readptr, (uint32_t)ctx->bytesleft);
            uint32_t want = sizeof(ctx->in_buf) - (uint32_t)ctx->bytesleft;
            uint32_t got  = 0;

            int rc = read(ud, ctx->in_buf + ctx->bytesleft, want, &got);
            if (rc) return rc;
            ctx->bytesleft += (int)got;
            ctx->readptr    = ctx->in_buf;
            if (got == 0) ctx->eof = 1u;

            /* 读不到数据且剩余不足 4 字节 → 真正 EOF */
            if (got == 0 && ctx->bytesleft < 4) return 0;
        }
        if (ctx->eof && ctx->bytesleft < 4) return 0;

        /* 找同步字 */
        int off = MP3FindSyncWord(ctx->readptr, ctx->bytesleft);
        if (off < 0) {
            if (ctx->eof) return 0;
            /* 保留可能跨读取边界的同步字前缀 */
            if (ctx->bytesleft > 3) {
                ctx->readptr += ctx->bytesleft - 3;
                ctx->bytesleft = 3;
            }
            if (++errors >= MP3_MAX_DECODE_ERRORS) return ERR_FRAME;
            continue;
        }
        ctx->readptr    += off;
        ctx->bytesleft  -= off;

        /* Helix 解析头部和侧信息前不检查输入长度，先保证这些数据完整 */
        if (ctx->bytesleft < 6) {
            if (ctx->eof) return ERR_FRAME;
            continue;
        }
        MP3FrameInfo fi;
        int header_rc = MP3GetNextFrameInfo(ctx->decoder, &fi, ctx->readptr);
        if (header_rc) {
            ctx->readptr++;
            ctx->bytesleft--;
            if (++errors >= MP3_MAX_DECODE_ERRORS) return ERR_FRAME;
            continue;
        }
        int header_size = 4 + ((ctx->readptr[1] & 1u) ? 0 : 2);
        header_size += fi.version == MPEG1 ? (fi.nChans == 2 ? 32 : 17) :
                                            (fi.nChans == 2 ? 17 : 9);
        if (ctx->bytesleft < header_size) {
            if (ctx->eof) return ERR_FRAME;
            continue;
        }

        /* 交替使用 pcm_a / pcm_b 输出解码结果。 */
        uint8_t *out = ctx->use_pcm_b ? ctx->pcm_b : ctx->pcm_a;

        int before = ctx->bytesleft;
        uint8_t *frame_start = ctx->readptr;
        int err = MP3Decode(ctx->decoder, &ctx->readptr, &ctx->bytesleft,
                             (short *)out, 0);
        if (err) {
            if (++errors >= MP3_MAX_DECODE_ERRORS) return ERR_FRAME;
            if (err == ERR_MP3_INDATA_UNDERFLOW) {
                if (ctx->eof) return ERR_FRAME;
                ctx->readptr = frame_start;
                ctx->bytesleft = before;
                continue;
            }
            if (ctx->bytesleft == before && ctx->bytesleft > 0) {
                ctx->readptr++;
                ctx->bytesleft--;
            }
            continue;
        }
        /* 解码成功 → 下次切换到另一个缓冲 */
        ctx->use_pcm_b = (uint8_t)(!ctx->use_pcm_b);

        MP3GetLastFrameInfo(ctx->decoder, &fi);
        /* 首帧可能是 Info/Xing 容器，不用于判定实际音频码率变化 */
        if (ctx->frames_seen < 2u) {
            ctx->bitrate = (uint32_t)fi.bitrate;
            ctx->frames_seen++;
        } else if (ctx->bitrate != (uint32_t)fi.bitrate) ctx->variable_bitrate = 1u;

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

static uint32_t mp3_frame_bytes(const MP3FrameInfo *info, const uint8_t *header)
{
    return (uint32_t)(info->version == MPEG1 ? 144u : 72u) * info->bitrate / info->samprate +
           ((header[2] >> 1) & 1u);
}

/* Xing/Info 的可选字段按 flags 顺序排列；缺少有效 TOC 的 VBR 不定位 */
static int mp3_seek_parse_xing(mp3_ctx_t *ctx, const uint8_t *buf,
                              uint32_t len, uint32_t off, uint32_t frame_bytes)
{
    uint32_t flags, bytes, i;
    uint8_t variable = memcmp(buf + off, "Xing", 4) == 0;

    if (len - off < 8u) return ERR_NOT_SUPPORT;
    flags = mp3_be32(buf + off + 4u);
    off += 8u;
    ctx->variable_bitrate |= variable;
    if (flags & 1u) {
        if (len - off < 4u) return ERR_NOT_SUPPORT;
        off += 4u;
    }
    if (flags & 2u) {
        if (len - off < 4u) return ERR_NOT_SUPPORT;
        bytes = mp3_be32(buf + off);
        if (!bytes) return ERR_NOT_SUPPORT;
        if (bytes > ctx->audio_bytes) {
            /* 末帧不完整时索引仍可用于前面的音频，偏移量受实际长度限制。 */
            if (bytes - ctx->audio_bytes > frame_bytes) return ERR_NOT_SUPPORT;
        } else {
            ctx->audio_bytes = bytes;
        }
        off += 4u;
    }
    if (flags & 4u) {
        if (len - off < MP3_XING_TOC_SIZE || buf[off] != 0u) return ERR_NOT_SUPPORT;
        for (i = 1u; i < MP3_XING_TOC_SIZE; i++)
            if (buf[off + i] < buf[off + i - 1u]) return ERR_NOT_SUPPORT;
        if (!buf[off + MP3_XING_TOC_SIZE - 1u]) return ERR_NOT_SUPPORT;
        memcpy(ctx->toc, buf + off, sizeof(ctx->toc));
        ctx->has_toc = 1u;
    }
    return ctx->variable_bitrate && !ctx->has_toc ? ERR_NOT_SUPPORT : ERR_OK;
}

/* 检查探测块中的连续帧，拒绝已经可识别的无索引 VBR */
static void mp3_seek_check_bitrate(mp3_ctx_t *ctx, uint8_t *buf,
                                  uint32_t got, uint32_t off)
{
    MP3FrameInfo fi;
    uint32_t frame, bitrate = 0;
    uint8_t first = 1u;

    while (off + 6u <= got) {
        if (MP3GetNextFrameInfo(ctx->decoder, &fi, buf + off) || fi.samprate <= 0) break;
        if (!first) {
            if (bitrate && bitrate != (uint32_t)fi.bitrate) ctx->variable_bitrate = 1u;
            bitrate = (uint32_t)fi.bitrate;
        }
        first = 0u;
        frame = mp3_frame_bytes(&fi, buf + off);
        if (frame < 6u) break;
        off += frame;
    }
}

/* 使用已停止 DMA 的 PCM 缓冲做探测，不分配额外 4KB，也不改动原输入缓冲 */
static int mp3_seek_build_index(mp3_ctx_t *ctx, audio_read_fn_t read,
                               audio_seek_fn_t seek, void *ud)
{
    uint8_t *buf = ctx->pcm_a;
    uint32_t got, start = 0, off, xing;
    MP3FrameInfo fi;
    int end, rc, sync;

    if (seek(ud, 0, AUDIO_SEEK_SET) < 0 ||
        read(ud, buf, MP3_ID3V2_HEADER_SIZE, &got)) return ERR_IO;
    if (got < MP3_ID3V2_HEADER_SIZE) return ERR_NOT_SUPPORT;
    if (memcmp(buf, "ID3", 3) == 0) {
        if ((buf[6] | buf[7] | buf[8] | buf[9]) & 0x80u) return ERR_NOT_SUPPORT;
        start = mp3_audio_start(buf);
    }
    end = seek(ud, 0, AUDIO_SEEK_END);
    if (end < 0) return ERR_IO;
    if ((uint32_t)end <= start) return ERR_NOT_SUPPORT;
    if (end >= MP3_ID3V1_SIZE) {
        if (seek(ud, -MP3_ID3V1_SIZE, AUDIO_SEEK_END) < 0 ||
            read(ud, buf, 3u, &got)) return ERR_IO;
        if (got == 3u && memcmp(buf, "TAG", 3) == 0) end -= MP3_ID3V1_SIZE;
    }
    if (seek(ud, (int32_t)start, AUDIO_SEEK_SET) < 0 ||
        read(ud, buf, MP3_PROBE_SIZE, &got)) return ERR_IO;
    sync = MP3FindSyncWord(buf, (int)got);
    if (sync < 0 || (uint32_t)sync + 6u > got) return ERR_NOT_SUPPORT;
    off = (uint32_t)sync;
    rc = MP3GetNextFrameInfo(ctx->decoder, &fi, buf + off);
    if (rc || fi.samprate != (int)ctx->sample_rate) return ERR_NOT_SUPPORT;
    ctx->audio_start = start + off;
    if ((uint32_t)end <= ctx->audio_start) return ERR_NOT_SUPPORT;
    ctx->audio_bytes = (uint32_t)end - ctx->audio_start;
    mp3_seek_check_bitrate(ctx, buf, got, off);
    xing = mp3_xing_offset(buf, got, off, fi.version, fi.nChans);
    if (xing < got)
        return mp3_seek_parse_xing(ctx, buf, got, xing, mp3_frame_bytes(&fi, buf + off));
    if (off + 40u <= got && memcmp(buf + off + 36u, "VBRI", 4) == 0)
        return ERR_NOT_SUPPORT;
    return ctx->variable_bitrate ? ERR_NOT_SUPPORT : ERR_OK;
}

/* 索引探测无论成功与否都恢复源位置，拒绝定位后仍可继续原播放 */
static int mp3_seek_prepare(mp3_ctx_t *ctx, audio_read_fn_t read,
                           audio_seek_fn_t seek, void *ud)
{
    int saved, rc;

    if (ctx->index_ready)
        return ctx->variable_bitrate && !ctx->has_toc ? ERR_NOT_SUPPORT : ERR_OK;
    saved = seek(ud, 0, AUDIO_SEEK_CUR);
    if (saved < 0) return ERR_NOT_SUPPORT;
    rc = mp3_seek_build_index(ctx, read, seek, ud);
    if (seek(ud, saved, AUDIO_SEEK_SET) < 0) return ERR_IO;
    if (rc == ERR_OK) ctx->index_ready = 1u;
    return rc;
}

/* CBR 按字节比例；Xing 通过相邻百分比项线性插值 */
static uint32_t mp3_seek_offset(const mp3_ctx_t *ctx, uint32_t ms)
{
    uint32_t percent, fraction, low, high;
    uint64_t scaled;

    if (!ctx->has_toc) return (uint32_t)((uint64_t)ctx->audio_bytes * ms / ctx->duration_ms);
    scaled = (uint64_t)ms * MP3_XING_TOC_SIZE;
    percent = (uint32_t)(scaled / ctx->duration_ms);
    fraction = (uint32_t)(scaled % ctx->duration_ms);
    if (percent >= MP3_XING_TOC_SIZE) return ctx->audio_bytes - 1u;
    low = ctx->toc[percent];
    high = percent + 1u < MP3_XING_TOC_SIZE ? ctx->toc[percent + 1u] : 256u;
    scaled = ((uint64_t)low << 16) +
             (((uint64_t)(high - low) * fraction << 16) / ctx->duration_ms);
    return (uint32_t)(scaled * ctx->audio_bytes / (256u << 16));
}

/* 重建解码器与位储存，有限预解码后返回近似时间 */
static int mp3_seek(void *opaque, audio_read_fn_t read, audio_seek_fn_t seek,
                    void *ud, uint32_t target_ms, uint32_t *actual_ms)
{
    mp3_ctx_t *ctx = opaque;
    uint32_t start_ms, bytes, samples, discarded = 0;
    uint8_t *pcm;
    int rc;

    if (!seek || !ctx->duration_ms || !ctx->sample_rate) return ERR_NOT_SUPPORT;
    rc = mp3_seek_prepare(ctx, read, seek, ud);
    if (rc != ERR_OK) return rc;
    if (ctx->duration_ms <= MP3_SEEK_END_MARGIN_MS) target_ms = 0u;
    else if (target_ms > ctx->duration_ms - MP3_SEEK_END_MARGIN_MS)
        target_ms = ctx->duration_ms - MP3_SEEK_END_MARGIN_MS;
    start_ms = target_ms > MP3_SEEK_PREROLL_MS ? target_ms - MP3_SEEK_PREROLL_MS : 0u;
    if (seek(ud, (int32_t)(ctx->audio_start + mp3_seek_offset(ctx, start_ms)), AUDIO_SEEK_SET) < 0)
        return ERR_IO;
    MP3FreeDecoder(ctx->decoder);
    ctx->decoder = MP3InitDecoder();
    if (!ctx->decoder) return ERR_NO_MEM;
    ctx->bytesleft = 0;
    ctx->readptr = ctx->in_buf;
    ctx->eof = 0u;
    ctx->use_pcm_b = 0u;
    ctx->frames_seen = 0u;
    while (discarded < (uint64_t)(target_ms - start_ms) * ctx->sample_rate / 1000u) {
        rc = mp3_decode_frame(ctx, read, ud, &pcm, &bytes, &samples);
        if (rc <= 0) return rc < 0 ? rc : ERR_FRAME;
        discarded += samples;
    }
    *actual_ms = start_ms + (uint32_t)((uint64_t)discarded * 1000u / ctx->sample_rate);
    return ERR_OK;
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
    .seek         = mp3_seek,
    .pcm_buffers  = 2u,
};
