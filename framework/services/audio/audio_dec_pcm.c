#include "audio_codec.h"

#include <string.h>

#include "os_svc.h"

#include "common.h"
#include "error_code.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define PCM_CHUNK_SIZE          2048    /**< 每次读取 PCM 块大小（字节） */

/* ================================================================
 *  解码上下文
 * ================================================================ */

typedef struct {
    uint8_t     pcm[PCM_CHUNK_SIZE];    /**< 位于堆块起点，保持 DMA 半字对齐 */
    uint8_t     num_channels;           /**< 声道数                     */
} pcm_ctx_t;

/* ================================================================
 *  Codec 实现
 * ================================================================ */

/* PCM 无魔数，不参与自动探测 */
static int pcm_probe(audio_read_fn_t read, audio_seek_fn_t seek, void *ud)
{
    UNUSED(read);
    UNUSED(seek);
    UNUSED(ud);
    return 0;
}

/* 裸 PCM 的参数由播放配置提供，服务在提取前填入 info。 */
static int pcm_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                             void *ud, audio_meta_t *info)
{
    UNUSED(read);
    UNUSED(seek);
    UNUSED(ud);
    if (!info->sample_rate || info->bits_per_sample != 16u ||
        info->num_channels < 1u || info->num_channels > 2u) return ERR_PARAM;
    info->format = AUDIO_FORMAT_PCM;
    return ERR_OK;
}

static void *pcm_init(const audio_meta_t *info)
{
    pcm_ctx_t *ctx = os_svc_malloc(sizeof(pcm_ctx_t));
    if (!ctx) return NULL;

    memset(ctx, 0, sizeof(*ctx));
    ctx->num_channels = info->num_channels ? info->num_channels : 2;
    return ctx;
}

static int pcm_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                              uint8_t **pcm_out, uint32_t *pcm_bytes,
                              uint32_t *samples)
{
    pcm_ctx_t *ctx = (pcm_ctx_t *)ctx_;
    uint32_t  got  = 0;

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
        *pcm_bytes = (uint32_t)n * 4;
        *samples   = (uint32_t)n;
    } else {
        /* 立体声：直接透传 */
        if (read(ud, ctx->pcm, sizeof(ctx->pcm), &got)) return ERR_IO;
        if (got == 0) return 0;
        *pcm_bytes = got;
        *samples   = got / 4;
    }

    *pcm_out   = ctx->pcm;
    return 1;
}

static void pcm_deinit(void *ctx)
{
    if (ctx) os_svc_free(ctx);
}

const audio_codec_ops_t pcm_codec_ops = {
    .probe        = pcm_probe,
    .extract_info = pcm_extract_info,
    .init         = pcm_init,
    .decode_frame = pcm_decode_frame,
    .deinit       = pcm_deinit,
    .pcm_buffers  = 1u,
};
