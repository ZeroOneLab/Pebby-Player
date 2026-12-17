/**
 * @file    audio_dec_wav.c
 * @brief   RIFF WAVE PCM 解码器（当前支持 16-bit 单/双声道）
 */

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

#define WAV_PCM_BUF_SIZE        4096u   /**< 单个 PCM 缓冲；双缓冲共 8KB */
#define WAV_SECTOR_BYTES        512u    /**< FatFs 固定扇区大小 */
#define WAV_RIFF_HDR_SIZE       12u     /**< RIFF/WAVE 头 */
#define WAV_CHUNK_HDR_SIZE      8u      /**< chunk 头 */
#define WAV_FMT_BUF_SIZE        40u     /**< fmt chunk 最大读取量（含 WAVE_FORMAT_EXTENSIBLE） */
#define WAV_UNKNOWN_SIZE        0xFFFFFFFFu /**< data size 未知（流式/RF64） */

/* ================================================================
 *  解码上下文
 * ================================================================ */

typedef struct {
    uint8_t     num_channels;           /**< 声道数                     */
    uint8_t     frame_bytes;            /**< 一帧字节数（16-bit）       */
    uint8_t     limited;                /**< 1=data_size 有限制         */
    uint8_t     use_b;                  /**< 0=下次用 pcm_a，1=pcm_b    */
    uint32_t    data_offset;            /**< PCM 数据在文件中的偏移     */
    uint32_t    data_size;              /**< PCM 数据总字节数           */
    uint32_t    data_left;              /**< 剩余 PCM 字节数            */
    uint32_t    byte_rate;              /**< 源平均字节率（B/s）        */
    uint8_t     pcm_a[WAV_PCM_BUF_SIZE];/**< PCM 双缓冲 A               */
    uint8_t     pcm_b[WAV_PCM_BUF_SIZE];/**< PCM 双缓冲 B               */
} wav_ctx_t;

/* fmt chunk 中与播放有关的字段 */
typedef struct {
    uint16_t format;                    /**< 1=PCM，0xFFFE=EXTENSIBLE   */
    uint16_t channels;                  /**< 声道数                     */
    uint32_t sample_rate;               /**< 采样率                     */
    uint32_t byte_rate;                 /**< 平均字节率                 */
    uint16_t block_align;               /**< 块对齐                     */
    uint16_t bits;                      /**< 位深                       */
} wav_fmt_t;

/* ================================================================
 *  内部辅助
 * ================================================================ */

static uint16_t wav_le16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t wav_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* 解析 fmt；EXTENSIBLE 取 SubFormat GUID 的前两个字节作为实际格式码。 */
static int wav_parse_fmt(const uint8_t *fmt, uint32_t size, wav_fmt_t *out)
{
    if (size < 16u) return ERR_FRAME;

    out->format      = wav_le16(fmt + 0);
    out->channels    = wav_le16(fmt + 2);
    out->sample_rate = wav_le32(fmt + 4);
    out->byte_rate   = wav_le32(fmt + 8);
    out->block_align = wav_le16(fmt + 12);
    out->bits        = wav_le16(fmt + 14);

    if (out->format == 0xFFFEu) {
        if (size < 40u) return ERR_FRAME;
        out->format = wav_le16(fmt + 24);
    }
    return ERR_OK;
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

/*
 * 顺序遍历 RIFF chunk，不把整个 header 读入内存：
 * 兼容 data 前有 LIST/JUNK 等大块元数据，以及 fmt 不是第一个 chunk 的文件。
 */
int wav_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                     void *ud, audio_meta_t *info)
{
    uint8_t riff[WAV_RIFF_HDR_SIZE];
    uint8_t chunk[WAV_CHUNK_HDR_SIZE];
    uint8_t fmt_buf[WAV_FMT_BUF_SIZE];
    wav_fmt_t fmt;
    uint32_t got, pos, chunk_size, data_off = 0u, data_size = 0u;
    int have_fmt = 0, have_data = 0;

    memset(info, 0, sizeof(*info));

    /* 产品数据源支持 seek；没有 seek 时无法可靠跳过未知 chunk。 */
    if (!seek) return ERR_NOT_SUPPORT;

    if (read(ud, riff, sizeof(riff), &got)) return ERR_IO;
    if (got < sizeof(riff) || memcmp(riff, "RIFF", 4) != 0
        || memcmp(riff + 8, "WAVE", 4) != 0) return ERR_FRAME;

    pos = sizeof(riff);
    for (;;) {
        if (pos > 0x7FFFFFFFu) return ERR_RANGE;
        if (seek(ud, (int32_t)pos, AUDIO_SEEK_SET) < 0) return ERR_IO;
        if (read(ud, chunk, sizeof(chunk), &got)) return ERR_IO;
        if (got < sizeof(chunk)) break;

        chunk_size = wav_le32(chunk + 4);

        if (memcmp(chunk, "fmt ", 4) == 0) {
            uint32_t want = chunk_size < WAV_FMT_BUF_SIZE ? chunk_size : WAV_FMT_BUF_SIZE;
            if (want < 16u) return ERR_FRAME;
            if (read(ud, fmt_buf, want, &got)) return ERR_IO;
            if (got < 16u) return ERR_FRAME;
            if (wav_parse_fmt(fmt_buf, got, &fmt) != ERR_OK) return ERR_FRAME;
            have_fmt = 1;
        } else if (memcmp(chunk, "data", 4) == 0) {
            if (!have_fmt) return ERR_FRAME;    /* 有效 WAV 的 fmt 在 data 之前 */
            data_off = pos + sizeof(chunk);
            data_size = chunk_size;
            have_data = 1;
            break;
        }

        /* 跳过 chunk 数据及偶数字节对齐的填充字节 */
        if (chunk_size > 0x7FFFFFF0u) return ERR_FRAME;
        pos += sizeof(chunk) + chunk_size + (chunk_size & 1u);
        if (pos <= sizeof(riff)) return ERR_FRAME;
    }

    if (!have_fmt || !have_data) return ERR_FRAME;
    if (fmt.channels < 1u || fmt.channels > 2u) {
        info->rejection.reason = AUDIO_REJECT_CHANNELS;
        info->rejection.value = fmt.channels;
        return ERR_NOT_SUPPORT;
    }
    if (fmt.format != 1u) {
        info->rejection.reason = AUDIO_REJECT_WAV_ENCODING;
        return ERR_NOT_SUPPORT;
    }
    if (fmt.bits != 16u) {
        info->rejection.reason = AUDIO_REJECT_WAV_BITS;
        info->rejection.value = fmt.bits;
        return ERR_NOT_SUPPORT;
    }
    if (!fmt.sample_rate) return ERR_FRAME;

    if (!fmt.block_align) fmt.block_align = (uint16_t)(fmt.channels * 2u);
    if (fmt.block_align != fmt.channels * 2u) return ERR_FRAME;
    if (!fmt.byte_rate) fmt.byte_rate = fmt.sample_rate * fmt.block_align;
    if (!fmt.byte_rate) return ERR_FRAME;

    /* data size 为 0 或 0xFFFFFFFF（流式）时，用文件尾推算 */
    if (data_size == 0u || data_size == WAV_UNKNOWN_SIZE) {
        int end = seek(ud, 0, AUDIO_SEEK_END);
        if (end > (int)data_off) data_size = (uint32_t)end - data_off;
        else data_size = 0u;
    }

    info->sample_rate     = fmt.sample_rate;
    info->num_channels    = (uint8_t)fmt.channels;
    info->bits_per_sample = 16u;
    info->bitrate_nominal = fmt.byte_rate * 8u;
    info->data_offset     = data_off;
    info->data_size       = data_size;
    info->format          = AUDIO_FORMAT_WAV;
    info->vbr             = 0u;
    if (fmt.byte_rate) {
        info->duration_ms = (uint64_t)data_size * 1000u / fmt.byte_rate;
    }

    /* 解码从 data 起始处开始 */
    if (seek(ud, (int32_t)data_off, AUDIO_SEEK_SET) < 0) return ERR_IO;
    return ERR_OK;
}

void *wav_init(const audio_meta_t *info)
{
    wav_ctx_t *ctx = os_svc_malloc(sizeof(wav_ctx_t));
    if (!ctx) return NULL;

    memset(ctx, 0, sizeof(*ctx));
    ctx->num_channels = info->num_channels;
    ctx->frame_bytes  = (uint8_t)(info->num_channels * 2u);
    ctx->limited      = info->data_size ? 1u : 0u;
    ctx->data_offset  = info->data_offset;
    ctx->data_size    = info->data_size;
    ctx->data_left    = info->data_size;
    ctx->byte_rate    = info->bitrate_nominal / 8u;
    if (!ctx->byte_rate) {
        ctx->byte_rate = info->sample_rate * info->num_channels * 2u;
    }
    return ctx;
}

int wav_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                     uint8_t **pcm_out, uint32_t *pcm_bytes,
                     uint32_t *samples)
{
    wav_ctx_t *ctx = (wav_ctx_t *)ctx_;
    uint8_t *out = ctx->use_b ? ctx->pcm_b : ctx->pcm_a;
    uint32_t got = 0u;
    uint32_t n;

    uint32_t want = ctx->num_channels == 1u ? WAV_PCM_BUF_SIZE / 2u : WAV_PCM_BUF_SIZE;
    if (ctx->limited) {
        if (!ctx->data_left) return 0;
        /* 首块和定位后的首块读到扇区边界。优先保证完整 PCM 帧，绝不跳过音频。 */
        uint32_t offset = (ctx->data_offset + ctx->data_size - ctx->data_left) % WAV_SECTOR_BYTES;
        if (offset % ctx->frame_bytes == 0u) want -= offset;
        if (want > ctx->data_left) want = ctx->data_left;
    }
    if (read(ud, out, want, &got)) return ERR_IO;
    if (ctx->limited) ctx->data_left -= got;

    if (ctx->num_channels == 1u) {
        /* 单声道：读一半数据，原地从末尾向前扩为立体声 */
        if (got < 2u) return 0;

        n = got / 2u;
        int16_t *p = (int16_t *)out;
        for (int32_t i = (int32_t)n - 1; i >= 0; i--) {
            int16_t s = p[i];
            p[i * 2]     = s;
            p[i * 2 + 1] = s;
        }
        *pcm_bytes = n * 4u;
        *samples   = n;
    } else {
        /* 立体声：整帧直通；不足一帧的尾部丢弃 */
        if (got < 4u) return 0;

        n = got - (got % ctx->frame_bytes);
        if (!n) return 0;
        *pcm_bytes = n;
        *samples   = n / ctx->frame_bytes;
    }

    ctx->use_b = (uint8_t)(!ctx->use_b);
    *pcm_out = out;
    return 1;
}

void wav_deinit(void *ctx)
{
    if (ctx) os_svc_free(ctx);
}

/*
 * PCM 定位是字节级精确的：按 byte_rate 换算目标字节，向下对齐到帧边界。
 * audio_svc 已停止输出并等待 DMA 完成后才调用本函数。
 */
static int wav_seek(void *ctx_, audio_read_fn_t read, audio_seek_fn_t seek,
                    void *ud, uint32_t target_ms, uint32_t *actual_ms)
{
    wav_ctx_t *ctx = (wav_ctx_t *)ctx_;
    uint64_t bytes;
    uint32_t offset, last, target;
    int rc;

    (void)read;
    if (!seek || !actual_ms) return ERR_PARAM;
    if (!ctx->byte_rate || !ctx->frame_bytes || !ctx->data_size) return ERR_NOT_SUPPORT;
    if (ctx->data_size < ctx->frame_bytes) return ERR_RANGE;

    /* 最后一个完整帧的起始偏移，避免定位到半个 PCM 帧。 */
    last = ctx->data_size - ctx->frame_bytes;
    last -= last % ctx->frame_bytes;

    bytes = (uint64_t)target_ms * ctx->byte_rate / 1000u;
    if (bytes > last) bytes = last;
    offset = (uint32_t)bytes;
    offset -= offset % ctx->frame_bytes;

    if (offset > 0x7FFFFFFFu - ctx->data_offset) return ERR_RANGE;
    target = ctx->data_offset + offset;
    rc = seek(ud, (int32_t)target, AUDIO_SEEK_SET);
    if (rc < 0) return rc;

    ctx->data_left = ctx->data_size - offset;
    ctx->use_b = 0u;
    *actual_ms = (uint32_t)((uint64_t)offset * 1000u / ctx->byte_rate);
    return ERR_OK;
}

const audio_codec_ops_t wav_codec_ops = {
    .probe        = wav_probe,
    .extract_info = wav_extract_info,
    .init         = wav_init,
    .decode_frame = wav_decode_frame,
    .deinit       = wav_deinit,
    .seek         = wav_seek,
    .pcm_buffers  = 2u,
};
