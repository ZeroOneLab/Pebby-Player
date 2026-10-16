#include "audio_codec.h"

#include <string.h>

#define LOG_TAG "audio_dec_wav"

#include "log_svc.h"
#include "os_svc.h"

#include "common.h"
#include "error_code.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define WAV_CHUNK_SIZE          4096    /**< 每次读取 PCM 块大小（字节） */

/* ================================================================
 *  解码上下文
 * ================================================================ */

typedef struct {
    uint8_t     num_channels;           /**< 声道数                     */
    uint8_t     pcm[WAV_CHUNK_SIZE];    /**< PCM 直通缓冲               */
} wav_ctx_t;

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 在 buf[len] 中查找 4 字节 chunk ID，返回偏移量 */
static int find_chunk(const uint8_t *buf, uint32_t len,
                      const char *id, uint32_t start)
{
    for (uint32_t i = start; i + 8 <= len; i++) {
        if (memcmp(buf + i, id, 4) == 0) return (int)i;
    }
    return -1;
}

/* ================================================================
 *  Codec 实现
 * ================================================================ */

int wav_probe(audio_read_fn_t read, audio_seek_fn_t seek, void *ud)
{
    uint8_t buf[12];
    uint32_t got;

    if (read(ud, buf, 12, &got)) return ERR_IO;
    if (seek) seek(ud, 0, AUDIO_SEEK_SET);

    if (got >= 12 && memcmp(buf, "RIFF", 4) == 0
        && memcmp(buf + 8, "WAVE", 4) == 0) return 100;
    return 0;
}

int wav_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                      void *ud, audio_meta_t *info)
{
    uint8_t buf[128];
    uint32_t got;
    int fmt_off, data_off;

    memset(info, 0, sizeof(*info));

    /* 读 RIFF 头 */
    if (read(ud, buf, sizeof(buf), &got)) return ERR_IO;
    if (got < 44) return ERR_FRAME;

    /* 找 "fmt " chunk */
    fmt_off = find_chunk(buf, got, "fmt ", 12);
    if (fmt_off < 0) return ERR_FRAME;

    if ((uint32_t)fmt_off + 24u > got) return ERR_FRAME;
    const uint8_t *fmt = buf + fmt_off;
    uint32_t fmt_size = (uint32_t)fmt[4] | ((uint32_t)fmt[5] << 8)
                       | ((uint32_t)fmt[6] << 16) | ((uint32_t)fmt[7] << 24);

    uint16_t audio_fmt   = (uint16_t)(fmt[8]  | (fmt[9]  << 8));
    uint16_t nch         = (uint16_t)(fmt[10] | (fmt[11] << 8));
    uint32_t sample_rate = (uint32_t)fmt[12] | ((uint32_t)fmt[13] << 8)
                         | ((uint32_t)fmt[14] << 16) | ((uint32_t)fmt[15] << 24);
    uint32_t byte_rate   = (uint32_t)fmt[16] | ((uint32_t)fmt[17] << 8)
                         | ((uint32_t)fmt[18] << 16) | ((uint32_t)fmt[19] << 24);
    uint16_t bps         = (uint16_t)(fmt[22] | (fmt[23] << 8));

    /* 仅支持 PCM（fmt=1） */
    if (audio_fmt != 1) return ERR_NOT_SUPPORT;
    if (nch < 1 || nch > 2) return ERR_NOT_SUPPORT;

    if (fmt_size < 16u || fmt_size > got - (uint32_t)fmt_off - 8u) return ERR_FRAME;
    if (bps != 16u) return ERR_NOT_SUPPORT;

    /* 找 "data" chunk */
    uint32_t search_start = (uint32_t)fmt_off + 8 + fmt_size;
    data_off = find_chunk(buf, got, "data", search_start);
    if (data_off < 0) return ERR_FRAME;

    const uint8_t *data = buf + data_off;
    uint32_t data_size  = (uint32_t)data[4]  | ((uint32_t)data[5]  << 8)
                        | ((uint32_t)data[6]  << 16) | ((uint32_t)data[7]  << 24);

    info->sample_rate     = sample_rate;
    info->num_channels    = (uint8_t)nch;
    info->bits_per_sample = (uint8_t)bps;
    info->bitrate_nominal = byte_rate * 8;
    info->format          = AUDIO_FORMAT_WAV;
    info->vbr             = 0;

    if (byte_rate > 0) {
        info->duration_ms = (uint64_t)data_size * 1000 / byte_rate;
    }

    /* 恢复位置：seek 到 data chunk 起始（如果支持 seek） */
    if (seek) {
        seek(ud, (int32_t)(data_off + 8), AUDIO_SEEK_SET);
    }

    return ERR_OK;
}

void *wav_init(const audio_meta_t *info)
{
    wav_ctx_t *ctx = os_svc_malloc(sizeof(wav_ctx_t));
    if (!ctx) return NULL;

    memset(ctx, 0, sizeof(*ctx));
    ctx->num_channels = info->num_channels;
    return ctx;
}

int wav_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                      uint8_t **pcm_out, uint32_t *pcm_bytes,
                      uint32_t *samples)
{
    wav_ctx_t *ctx = (wav_ctx_t *)ctx_;
    uint32_t got = 0;

    if (ctx->num_channels == 1) {
        /* 单声道：读取量减半，原地扩展为立体声 */
        uint32_t max_read = sizeof(ctx->pcm) / 2;
        if (read(ud, ctx->pcm, max_read, &got)) return ERR_IO;
        if (got == 0) return 0;

        int16_t *p = (int16_t *)ctx->pcm;
        int32_t  n = (int32_t)(got / 2);
        for (int32_t i = n - 1; i >= 0; i--) {
            int16_t s = p[i];
            p[i * 2]     = s;
            p[i * 2 + 1] = s;
        }
        *pcm_bytes = (uint32_t)n * 4;  /* 样本数 × 2ch × 2byte */
        *samples   = (uint32_t)n;
    } else {
        /* 立体声：直接透传 */
        if (read(ud, ctx->pcm, sizeof(ctx->pcm), &got)) return ERR_IO;
        if (got == 0) return 0;
        *pcm_bytes = got;
        *samples   = got / 4;  /* 2ch × 2byte */
    }

    *pcm_out   = ctx->pcm;
    return 1;
}

void wav_deinit(void *ctx)
{
    if (ctx) os_svc_free(ctx);
}

const audio_codec_ops_t wav_codec_ops = {
    .probe        = wav_probe,
    .extract_info = wav_extract_info,
    .init         = wav_init,
    .decode_frame = wav_decode_frame,
    .deinit       = wav_deinit,
};
