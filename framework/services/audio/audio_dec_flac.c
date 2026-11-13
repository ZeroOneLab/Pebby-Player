/**
 * @file    audio_dec_flac.c
 * @brief   Native FLAC 的 dr_flac 适配（MIT-0，16/24-bit 源转 16-bit 输出）
 */

#include "audio_codec.h"

#include <string.h>

#define LOG_TAG "audio_dec_flac"

#include "log_svc.h"
#include "os_svc.h"
#include "error_code.h"

#include "dr_flac_config.h"

#define FLAC_MAX_BLOCK       4608u          /**< STREAMINFO 最大块长上限（每声道采样数） */
#define FLAC_PCM_MAX_FRAMES  2048u          /**< 单块输出容量上限（双声道 PCM 帧） */
#define FLAC_HEADER_SIZE     42u            /**< 魔数、元数据块头与 STREAMINFO 的合计字节数 */
#define FLAC_META_BUF        256u           /**< 单条标签读取缓冲（字节） */
#define FLAC_HEAP_BUDGET     (52u * 1024u)  /**< 两块完整分片与预读；仍逐次保留 2KiB 系统堆 */
#define FLAC_HEAP_RESERVE    2048u          /**< 每次申请后须保留的系统空闲堆（字节） */
#define FLAC_READ_AHEAD      2048u          /**< 24-bit 源的顺序预读缓存（字节） */
#define FLAC_SECTOR_BYTES    512u           /**< 预读起点对齐粒度（字节） */

/* 虚拟文件由合成头和原音频帧组成；数据源回调及 ud 在会话结束前由调用方持有。 */
typedef struct {
    audio_read_fn_t read;
    audio_seek_fn_t seek;
    void *ud;
    uint32_t data_offset;               /**< 音频数据在原文件中的字节偏移 */
    uint32_t data_size;                 /**< 原音频数据字节数，不含元数据 */
    uint8_t header[FLAC_HEADER_SIZE];   /**< 标记为末尾块的 STREAMINFO 虚拟文件头 */
    uint8_t valid;                      /**< 已提取信息，等待 init 消费 */
} flac_source_t;

/* 上下文与两块 PCM 合并申请；核心由 dr_flac 的分配回调单独申请。 */
typedef struct {
    flac_source_t source;
    drflac *decoder;
    void *core;                        /**< 核心分配起点，由 drflac_close 释放 */
    uint32_t cursor;                    /**< 虚拟文件的当前字节偏移 */
    uint32_t core_bytes;                /**< 核心申请字节数，不含分配器开销 */
    uint32_t allocation_bytes;          /**< 上下文与 PCM 申请字节数，不含分配器开销 */
    uint32_t pcm_frames;                /**< 单块输出容量（每声道采样数） */
    uint8_t *read_cache;                /**< 核心就绪后另行申请的可选预读区 */
    uint32_t read_cache_used;           /**< 预读区已消费字节数 */
    uint32_t read_cache_size;           /**< 预读区有效字节数；seek 后清零 */
    uint32_t worst_decode_ms;           /**< 最慢一次解码调用耗时，包含读取（ms） */
    uint32_t decode_read_ms;            /**< 读取回调累计耗时，每次解码前清零（ms） */
    uint32_t worst_decode_read_ms;      /**< 最慢解码调用内的读取耗时（ms） */
    uint32_t late_decodes;              /**< 解码超出配置 PCM 窗口的次数，非 DMA 断流数 */
    uint32_t prepare_ms;                /**< 本次内部准备耗时，不含等 PCM 可写 */
    int error;                         /**< 会话错误码；非零时停止读取和解码 */
    uint8_t allocation_locked;          /**< 打开成功后禁止核心继续申请内存 */
    uint8_t next_pcm;                   /**< 下次输出块索引，取值 0/1 */
    uint8_t prefetch_enabled;           /**< 固定块可等分到两块 PCM 的流水路径 */
    int16_t *pcm[2];                    /**< 指向上下文尾部；上次输出在下次解码期间有效 */
} flac_ctx_t;

/* extract_info 与 init 必须在单个解码任务中顺序调用，init 消费最近一次提取结果。 */
static flac_source_t s_pending;

static uint32_t flac_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint32_t flac_be24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

static uint32_t flac_be16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | p[1];
}

/* 累积短读；未满足指定字节数便到达 EOF 时，按 I/O 错误处理。 */
static int flac_read_exact(audio_read_fn_t read, void *ud, uint8_t *p, uint32_t n)
{
    while (n) {
        uint32_t got = 0u;
        if (read(ud, p, n, &got) != ERR_OK || !got || got > n) return ERR_IO;
        p += got;
        n -= got;
    }
    return ERR_OK;
}

static void flac_tag_copy(char *dst, uint32_t cap, const uint8_t *src, uint32_t len)
{
    uint32_t n = len;
    if (n >= cap) {
        n = cap - 1u;
        /* 目标缓冲截断时，回退到 UTF-8 字符边界。 */
        while (n && (src[n] & 0xC0u) == 0x80u) n--;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int flac_key_is(const uint8_t *key, const char *name, uint32_t n)
{
    uint32_t i;
    for (i = 0u; i < n; i++) {
        uint8_t c = key[i];
        if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        if (c != (uint8_t)name[i]) return 0;
    }
    return 1;
}

/* 只检查前 64 条注释；超长条目仅读取前缀，其余内容通过 seek 跳过。 */
static int flac_parse_vorbis(audio_read_fn_t read, audio_seek_fn_t seek, void *ud,
                            uint32_t off, uint32_t len, audio_meta_t *info)
{
    uint8_t b[4], buf[FLAC_META_BUF];
    uint32_t vendor, count, i, end = off + len;
    if (len < 8u) return ERR_FRAME;
    if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
    vendor = flac_le32(b);
    off += 4u;
    if (vendor > end - off - 4u) return ERR_FRAME;
    off += vendor;
    if (seek(ud, (int32_t)off, AUDIO_SEEK_SET) != (int)off) return ERR_IO;
    if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
    count = flac_le32(b);
    off += 4u;
    if (count > 64u) count = 64u;

    for (i = 0u; i < count; i++) {
        uint32_t clen, want, k;
        if (end - off < 4u) return ERR_FRAME;
        if (flac_read_exact(read, ud, b, 4u) != ERR_OK) return ERR_IO;
        clen = flac_le32(b);
        off += 4u;
        if (clen > end - off) return ERR_FRAME;
        want = clen < sizeof(buf) ? clen : (uint32_t)sizeof(buf);
        if (flac_read_exact(read, ud, buf, want) != ERR_OK) return ERR_IO;
        off += clen;
        if (seek(ud, (int32_t)off, AUDIO_SEEK_SET) != (int)off) return ERR_IO;
        for (k = 0u; k < want && buf[k] != '='; k++) {}
        if (k >= want || k + 1u >= want) continue;
        if (k == 5u && flac_key_is(buf, "TITLE", k))
            flac_tag_copy(info->title, sizeof(info->title), buf + k + 1u, want - k - 1u);
        else if (k == 6u && flac_key_is(buf, "ARTIST", k))
            flac_tag_copy(info->artist, sizeof(info->artist), buf + k + 1u, want - k - 1u);
        else if (k == 5u && flac_key_is(buf, "ALBUM", k))
            flac_tag_copy(info->album, sizeof(info->album), buf + k + 1u, want - k - 1u);
    }
    return ERR_OK;
}

static int flac_rate_supported(uint32_t rate)
{
    switch (rate) {
    case 8000u: case 11025u: case 16000u: case 22050u:
    case 32000u: case 44100u: case 48000u:
        return 1;
    default: return 0;
    }
}

static int flac_probe(audio_read_fn_t read, audio_seek_fn_t seek, void *ud)
{
    uint8_t magic[4];
    int rc;
    if (!read || !seek) return 0;
    rc = flac_read_exact(read, ud, magic, sizeof(magic));
    if (seek(ud, 0, AUDIO_SEEK_SET) != 0) return ERR_IO;
    return rc == ERR_OK && memcmp(magic, "fLaC", 4u) == 0 ? 100 : 0;
}

/* 提取标签并校验支持范围，保留供 init 使用的数据源映射。 */
static int flac_extract_info(audio_read_fn_t read, audio_seek_fn_t seek,
                            void *ud, audio_meta_t *info)
{
    uint8_t hdr[4];
    uint32_t pos = 4u, file_size, min_bs, max_bs, duration;
    uint64_t packed, total;
    uint32_t rate, channels, bits;
    int last = 0, have_stream = 0, end;

    memset(&s_pending, 0, sizeof(s_pending));
    if (!read || !seek || !info) return ERR_NOT_SUPPORT;
    memset(info, 0, sizeof(*info));
    end = seek(ud, 0, AUDIO_SEEK_END);
    if (end < 0) return ERR_IO;
    file_size = (uint32_t)end;
    if (file_size < FLAC_HEADER_SIZE || seek(ud, 0, AUDIO_SEEK_SET) != 0) return ERR_FRAME;
    if (flac_read_exact(read, ud, hdr, 4u) != ERR_OK) return ERR_IO;
    if (memcmp(hdr, "fLaC", 4u) != 0) return ERR_FRAME;

    while (!last) {
        uint32_t type, len;
        int rc;
        if (file_size - pos < 4u) return ERR_FRAME;
        if (flac_read_exact(read, ud, hdr, 4u) != ERR_OK) return ERR_IO;
        type = hdr[0] & 0x7Fu;
        last = (hdr[0] & 0x80u) != 0u;
        len = flac_be24(hdr + 1);
        pos += 4u;
        if (len > file_size - pos) return ERR_FRAME;
        if (!have_stream && type != 0u) return ERR_FRAME;
        if (type == 0u) {
            if (have_stream || len != 34u) return ERR_FRAME;
            if (flac_read_exact(read, ud, s_pending.header + 8u, 34u) != ERR_OK) return ERR_IO;
            have_stream = 1;
        } else if (type == 4u) {
            rc = flac_parse_vorbis(read, seek, ud, pos, len, info);
            if (rc == ERR_IO) return rc;
            if (rc != ERR_OK) LOG_W("invalid vorbis comments, skipped");
        } else if (type == 127u) {
            return ERR_FRAME;
        }
        pos += len;
        if (seek(ud, (int32_t)pos, AUDIO_SEEK_SET) != (int)pos) return ERR_IO;
    }
    if (!have_stream || file_size <= pos) return ERR_FRAME;

    min_bs = flac_be16(s_pending.header + 8u);
    max_bs = flac_be16(s_pending.header + 10u);
    /* STREAMINFO 的 64 位字段依次存放采样率、声道、位深和总采样数。 */
    packed = ((uint64_t)flac_be24(s_pending.header + 18u) << 40)
           | ((uint64_t)flac_be24(s_pending.header + 21u) << 16)
           | flac_be16(s_pending.header + 24u);
    rate = (uint32_t)(packed >> 44);
    channels = (uint32_t)((packed >> 41) & 7u) + 1u;
    bits = (uint32_t)((packed >> 36) & 31u) + 1u;
    total = packed & ((((uint64_t)1u) << 36) - 1u);
    if (min_bs < 16u || min_bs > max_bs) return ERR_FRAME;
    if (bits != 16u && bits != 24u) {
        info->rejection.reason = AUDIO_REJECT_BITS;
        info->rejection.value = bits;
    } else if (!flac_rate_supported(rate)) {
        info->rejection.reason = AUDIO_REJECT_RATE;
        info->rejection.value = rate;
    } else if (channels > 2u) {
        info->rejection.reason = AUDIO_REJECT_CHANNELS;
        info->rejection.value = channels;
    } else if (max_bs > FLAC_MAX_BLOCK) {
        info->rejection.reason = AUDIO_REJECT_BLOCK;
        info->rejection.value = max_bs;
    } else if (!total) {
        info->rejection.reason = AUDIO_REJECT_TOTAL_SAMPLES;
    }
    if (info->rejection.reason != AUDIO_REJECT_NONE) {
        LOG_W("unsupported flac: %lu Hz %lu ch %lu bit, block %lu",
              (unsigned long)rate, (unsigned long)channels,
              (unsigned long)bits, (unsigned long)max_bs);
        return ERR_NOT_SUPPORT;
    }
    if (total * 1000u / rate > 0xFFFFFFFFu) return ERR_NOT_SUPPORT;
    duration = (uint32_t)(total * 1000u / rate);
    info->sample_rate = rate;
    info->num_channels = (uint8_t)channels;
    info->bits_per_sample = (uint8_t)bits;
    info->format = AUDIO_FORMAT_FLAC;
    info->data_offset = pos;
    info->data_size = file_size - pos;
    info->duration_ms = duration;
    info->seekable = duration != 0u;
    info->vbr = 1u;
    if (duration) info->bitrate_nominal = (uint32_t)((uint64_t)info->data_size * 8000u / duration);

    /* 将 STREAMINFO 标为末尾元数据块，dr_flac 只读取合成头与原音频帧。 */
    memcpy(s_pending.header, "fLaC\x80\x00\x00\x22", 8u);
    s_pending.read = read;
    s_pending.seek = seek;
    s_pending.ud = ud;
    s_pending.data_offset = pos;
    s_pending.data_size = info->data_size;
    s_pending.valid = 1u;
    LOG_I("flac %lu Hz %lu ch %lu bit -> 16 bit, block %lu, %lu ms",
          (unsigned long)rate, (unsigned long)channels,
          (unsigned long)bits,
          (unsigned long)max_bs, (unsigned long)duration);
    return ERR_OK;
}

/* 数据源读取耗时不含缓存复制，停止时用于区分 I/O 与解码开销。 */
static uint32_t flac_read_source(flac_ctx_t *ctx, uint8_t *dst, uint32_t want)
{
    uint32_t got = 0u;
    uint32_t start = os_svc_get_tick_ms();
    int rc = ctx->source.read(ctx->source.ud, dst, want, &got);
    ctx->decode_read_ms += os_svc_get_tick_ms() - start;
    if (rc != ERR_OK || got > want || !got) {
        ctx->error = ERR_IO;
        return 0u;
    }
    return got;
}

/* 先返回合成头，再读原音频数据；除文件末尾外，累积短读以满足 dr_flac 读取契约。 */
static size_t flac_input_read(void *ud, void *out, size_t want)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ud;
    uint8_t *dst = (uint8_t *)out;
    uint32_t size = FLAC_HEADER_SIZE + ctx->source.data_size;
    size_t done = 0u;
    if (ctx->error) return 0u;
    if (want > size - ctx->cursor) want = size - ctx->cursor;
    if (ctx->cursor < FLAC_HEADER_SIZE) {
        uint32_t n = FLAC_HEADER_SIZE - ctx->cursor;
        if (n > want) n = (uint32_t)want;
        memcpy(dst, ctx->source.header + ctx->cursor, n);
        ctx->cursor += n;
        done += n;
    }
    while (done < want) {
        uint32_t n = (uint32_t)(want - done);
        if (ctx->read_cache) {
            if (ctx->read_cache_used == ctx->read_cache_size) {
                uint32_t physical = ctx->source.data_offset + ctx->cursor - FLAC_HEADER_SIZE;
                uint32_t count = FLAC_READ_AHEAD;
                uint32_t unaligned = physical % FLAC_SECTOR_BYTES;
                /* 先读到扇区边界，后续预读可由文件系统合并连续扇区。 */
                if (unaligned) count = FLAC_SECTOR_BYTES - unaligned;
                if (count > size - ctx->cursor) count = size - ctx->cursor;
                ctx->read_cache_size = flac_read_source(ctx, ctx->read_cache, count);
                ctx->read_cache_used = 0u;
                if (ctx->error) break;
            }
            if (n > ctx->read_cache_size - ctx->read_cache_used)
                n = ctx->read_cache_size - ctx->read_cache_used;
            memcpy(dst + done, ctx->read_cache + ctx->read_cache_used, n);
            ctx->read_cache_used += n;
        } else {
            n = flac_read_source(ctx, dst + done, n);
            if (ctx->error) break;
        }
        done += n;
        ctx->cursor += n;
    }
    return done;
}

static drflac_bool32 flac_input_seek(void *ud, int offset, drflac_seek_origin origin)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ud;
    uint32_t size = FLAC_HEADER_SIZE + ctx->source.data_size;
    int64_t pos;
    uint32_t physical;
    if (ctx->error) return DRFLAC_FALSE;
    if (origin == DRFLAC_SEEK_SET) pos = offset;
    else if (origin == DRFLAC_SEEK_CUR) pos = (int64_t)ctx->cursor + offset;
    else if (origin == DRFLAC_SEEK_END) pos = (int64_t)size + offset;
    else return DRFLAC_FALSE;
    /* 二分搜索允许试探文件边界之外；拒绝该位置时不设置会话 I/O 错误。 */
    if (pos < 0 || pos > size) return DRFLAC_FALSE;
    physical = ctx->source.data_offset;
    if (pos > FLAC_HEADER_SIZE) physical += (uint32_t)pos - FLAC_HEADER_SIZE;
    if (ctx->source.seek(ctx->source.ud, (int32_t)physical, AUDIO_SEEK_SET) != (int)physical) {
        ctx->error = ERR_IO;
        return DRFLAC_FALSE;
    }
    ctx->cursor = (uint32_t)pos;
    ctx->read_cache_used = 0u;
    ctx->read_cache_size = 0u;
    return DRFLAC_TRUE;
}

static drflac_bool32 flac_input_tell(void *ud, drflac_int64 *cursor)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ud;
    *cursor = ctx->cursor;
    return ctx->error ? DRFLAC_FALSE : DRFLAC_TRUE;
}

/* 当前 ARM heap_4 使用 8 字节块头与 8 字节对齐，预算包含这两项开销。 */
static uint32_t flac_heap_cost(uint32_t bytes)
{
    return (bytes + 8u + 7u) & ~7u;
}

/* 记录清理前的申请参数和堆快照。 */
static void flac_allocation_failed(const char *stage, const char *reason,
                                   uint32_t bytes, const os_heap_info_t *heap)
{
    LOG_E("alloc %s: %s, request=%lu B, cost=%lu B, reserve=%lu B",
          stage, reason, (unsigned long)bytes, (unsigned long)flac_heap_cost(bytes),
          (unsigned long)FLAC_HEAP_RESERVE);
    LOG_E("heap: free=%lu B, largest=%lu B, min=%lu B, blocks=%lu",
          (unsigned long)heap->free, (unsigned long)heap->largest_free,
          (unsigned long)heap->min_free, (unsigned long)heap->free_blocks);
}

/* 核心只允许打开时的一次申请；同时检查会话上限与系统空闲堆。 */
static void *flac_alloc(size_t bytes, void *ud)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ud;
    os_heap_info_t heap;
    uint32_t cost;
    if (ctx->allocation_locked || ctx->core || bytes > FLAC_HEAP_BUDGET) {
        ctx->error = ERR_NOT_SUPPORT;
        os_svc_get_heap_info(&heap);
        flac_allocation_failed("core", "locked or oversized", (uint32_t)bytes, &heap);
        return NULL;
    }
    cost = flac_heap_cost((uint32_t)bytes);
    if (cost + flac_heap_cost(ctx->allocation_bytes) > FLAC_HEAP_BUDGET) {
        ctx->error = ERR_NOT_SUPPORT;
        os_svc_get_heap_info(&heap);
        flac_allocation_failed("core", "session budget", (uint32_t)bytes, &heap);
        return NULL;
    }
    os_svc_get_heap_info(&heap);
    if (heap.free < cost + FLAC_HEAP_RESERVE) {
        ctx->error = ERR_NO_MEM;
        flac_allocation_failed("core", "reserve", (uint32_t)bytes, &heap);
        return NULL;
    }
    ctx->core = os_svc_malloc(bytes);
    if (!ctx->core) {
        ctx->error = ERR_NO_MEM;
        os_svc_get_heap_info(&heap);
        flac_allocation_failed("core", "allocator", (uint32_t)bytes, &heap);
    }
    else ctx->core_bytes = (uint32_t)bytes;
    return ctx->core;
}

static void flac_free(void *ptr, void *ud)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ud;
    if (ptr) os_svc_free(ptr);
    if (ptr == ctx->core) ctx->core = NULL;
}

static void *flac_init(const audio_meta_t *info)
{
    flac_ctx_t *ctx;
    drflac_allocation_callbacks alloc;
    os_heap_info_t heap;
    uint32_t frames, bytes, header_bytes, read_ahead, block, chunk;
    uint8_t prefetch_enabled = 0u;
    if (!s_pending.valid || !info || info->format != AUDIO_FORMAT_FLAC) return NULL;
    s_pending.valid = 0u;

    /* 较大的双声道内部块占用更多堆，对应缩减 PCM，以保持会话总预算。 */
    frames = info->num_channels == 2u && flac_be16(s_pending.header + 10u) > 4096u
           ? 1536u : FLAC_PCM_MAX_FRAMES;
    /* 低采样率限制两块排队时长，保持在输出层 400ms 等待上限内。 */
    if (info->sample_rate < 16000u) frames = 1024u;
    read_ahead = info->bits_per_sample == 24u ? FLAC_READ_AHEAD : 0u;
    /* 固定块等分，避免很短的块尾缩小下一次整块预解码的排队窗口。
     * 4096 -> 2x2048；4608 -> 3x1536。16/24-bit 采用相同的排队时序，
     * 是否分配输入预读缓存不影响内部预解码与 PCM FIFO。
     */
    block = flac_be16(s_pending.header + 10u);
    if (block == flac_be16(s_pending.header + 8u)) {
        chunk = frames < block ? frames : block;
        while (chunk >= 512u && block % chunk) chunk--;
        if (chunk >= 512u) {
            frames = chunk;
            prefetch_enabled = 1u;
        }
    }

    /* 上下文后紧接两块 16 位双声道 PCM，起点按 8 字节对齐。 */
    header_bytes = ((uint32_t)sizeof(*ctx) + 7u) & ~7u;
    bytes = header_bytes + frames * 8u;
    os_svc_get_heap_info(&heap);
    if (heap.free < flac_heap_cost(bytes) + FLAC_HEAP_RESERVE) {
        flac_allocation_failed("pcm", "reserve", bytes, &heap);
        return NULL;
    }
    ctx = (flac_ctx_t *)os_svc_malloc(bytes);
    if (!ctx) {
        os_svc_get_heap_info(&heap);
        flac_allocation_failed("pcm", "allocator", bytes, &heap);
        return NULL;
    }
    memset(ctx, 0, sizeof(*ctx));
    ctx->source = s_pending;
    ctx->allocation_bytes = bytes;
    ctx->pcm_frames = frames;
    ctx->prefetch_enabled = prefetch_enabled;
    ctx->pcm[0] = (int16_t *)((uint8_t *)ctx + header_bytes);
    ctx->pcm[1] = ctx->pcm[0] + frames * 2u;
    alloc.pUserData = ctx;
    alloc.onMalloc = flac_alloc;
    alloc.onRealloc = NULL;
    alloc.onFree = flac_free;
    if (!flac_input_seek(ctx, 0, DRFLAC_SEEK_SET)) {
        LOG_E("initial source seek failed (%d)", ctx->error);
        os_svc_free(ctx);
        return NULL;
    }
    ctx->decoder = drflac_open(flac_input_read, flac_input_seek, flac_input_tell, ctx, &alloc);
    if (!ctx->decoder || ctx->error) {
        LOG_E("dr_flac open failed (%d)", ctx->error);
        if (ctx->decoder) drflac_close(ctx->decoder);
        os_svc_free(ctx);
        return NULL;
    }
    /* 实际帧超过声明块长时拒绝扩容，防止播放中突破堆预算。 */
    ctx->allocation_locked = 1u;
    /* 预读可降级，须在必需的大块分配完成后申请。 */
    if (read_ahead) {
        uint32_t cost = flac_heap_cost(read_ahead);

        os_svc_get_heap_info(&heap);
        if (flac_heap_cost(bytes) + flac_heap_cost(ctx->core_bytes) + cost <= FLAC_HEAP_BUDGET &&
            heap.free >= cost + FLAC_HEAP_RESERVE && heap.largest_free >= cost)
            ctx->read_cache = os_svc_malloc(read_ahead);
        if (!ctx->read_cache) {
            os_svc_get_heap_info(&heap);
            LOG_W("read-ahead disabled: request=%lu B, free=%lu B, largest=%lu B, min=%lu B",
                  (unsigned long)read_ahead, (unsigned long)heap.free,
                  (unsigned long)heap.largest_free, (unsigned long)heap.min_free);
            read_ahead = 0u;
        }
    }
    os_svc_get_heap_info(&heap);
    LOG_I("dr_flac heap %lu B, free %lu B, PCM 2x%lu frames (%lu ms), read-ahead %lu B, prefetch %u",
          (unsigned long)(flac_heap_cost(ctx->allocation_bytes) + flac_heap_cost(ctx->core_bytes) +
                          (read_ahead ? flac_heap_cost(read_ahead) : 0u)),
          (unsigned long)heap.free, (unsigned long)frames,
          (unsigned long)(frames * 1000u / info->sample_rate), (unsigned long)read_ahead,
          prefetch_enabled);
    return ctx;
}

/* 在两块 PCM 均可能被 DMA 持有时，仅向核心已有的 int32 存储解码。 */
static int flac_prepare_frame(void *ctx_)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;
    uint32_t start, available;
    if (ctx->error) return ctx->error;
    ctx->prepare_ms = 0u;
    ctx->decode_read_ms = 0u;
    if (!ctx->prefetch_enabled ||
        ctx->decoder->currentPCMFrame >= ctx->decoder->totalPCMFrameCount) return ERR_OK;
    start = os_svc_get_tick_ms();
    available = pebby_drflac_prefetch_frame(ctx->decoder);
    ctx->prepare_ms = os_svc_get_tick_ms() - start;
    if (ctx->error) return ctx->error;
    return available ? ERR_OK : ERR_FRAME;
}

/* 交替返回两块 PCM；预解码启用时不跨内部块边界，避免占用输出缓冲后再解码。 */
static int flac_decode_frame(void *ctx_, audio_read_fn_t read, void *ud,
                            uint8_t **pcm_out, uint32_t *pcm_bytes, uint32_t *samples)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;
    drflac *d = ctx->decoder;
    uint64_t left;
    uint32_t n, want, start, elapsed;
    int16_t *pcm;
    (void)read;
    (void)ud;
    if (ctx->error) return ctx->error;
    if (d->currentPCMFrame >= d->totalPCMFrameCount) return 0;
    left = d->totalPCMFrameCount - d->currentPCMFrame;
    want = left < ctx->pcm_frames ? (uint32_t)left : ctx->pcm_frames;
    if (ctx->prefetch_enabled) {
        uint32_t available = d->currentFLACFrame.pcmFramesRemaining;
        if (!available) return ERR_FRAME;
        if (want > available) want = available;
    }
    pcm = ctx->pcm[ctx->next_pcm];
    start = os_svc_get_tick_ms();
    /* dr_flac 将源采样转换为 16 位；24-bit 源不扩大 PCM 双缓冲。 */
    n = (uint32_t)drflac_read_pcm_frames_s16(d, want, pcm);
    elapsed = os_svc_get_tick_ms() - start + ctx->prepare_ms;
    if (elapsed > ctx->worst_decode_ms) {
        ctx->worst_decode_ms = elapsed;
        ctx->worst_decode_read_ms = ctx->decode_read_ms;
    }
    if ((uint64_t)elapsed * d->sampleRate >
        (uint64_t)ctx->pcm_frames * (ctx->prefetch_enabled ? 2u : 1u) * 1000u)
        ctx->late_decodes++;
    ctx->prepare_ms = 0u;
    if (ctx->error) return ctx->error;
    /* 尚未达到声明总采样数便无输出，视为帧损坏或数据截断。 */
    if (!n) return ERR_FRAME;
    if (d->channels == 1u) {
        uint32_t i = n;
        /* 从尾部展开单声道，避免覆盖尚未复制的输入样本。 */
        while (i) {
            int16_t v = pcm[--i];
            pcm[2u * i] = v;
            pcm[2u * i + 1u] = v;
        }
    }
    ctx->next_pcm ^= 1u;
    *pcm_out = (uint8_t *)pcm;
    *pcm_bytes = n * 4u;
    *samples = n;
    return 1;
}

static void flac_deinit(void *ctx_)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;
    if (!ctx) return;
    LOG_I("dr_flac max decode/read %lu ms (I/O %lu ms), window %lu ms, late %lu",
          (unsigned long)ctx->worst_decode_ms, (unsigned long)ctx->worst_decode_read_ms,
          (unsigned long)(ctx->pcm_frames * (ctx->prefetch_enabled ? 2u : 1u) *
                          1000u / ctx->decoder->sampleRate),
          (unsigned long)ctx->late_decodes);
    drflac_close(ctx->decoder);
    os_svc_free(ctx->read_cache);
    os_svc_free(ctx);
}

static int flac_seek(void *ctx_, audio_read_fn_t read, audio_seek_fn_t seek,
                    void *ud, uint32_t target_ms, uint32_t *actual_ms)
{
    flac_ctx_t *ctx = (flac_ctx_t *)ctx_;
    uint64_t target;
    (void)read;
    (void)ud;
    if (!ctx || !seek || !actual_ms) return ERR_NOT_SUPPORT;
    if (ctx->error) return ctx->error;
    target = (uint64_t)target_ms * ctx->decoder->sampleRate / 1000u;
    if (target >= ctx->decoder->totalPCMFrameCount) target = ctx->decoder->totalPCMFrameCount - 1u;
    if (!drflac_seek_to_pcm_frame(ctx->decoder, target)) {
        /* 搜索失败可能已改变解码状态；返回会话错误，使服务结束当前播放。 */
        return ctx->error && ctx->error != ERR_NOT_SUPPORT ? ctx->error : ERR_FRAME;
    }
    if (ctx->error) return ctx->error;
    *actual_ms = (uint32_t)(target * 1000u / ctx->decoder->sampleRate);
    return ERR_OK;
}

const audio_codec_ops_t flac_codec_ops = {
    .probe         = flac_probe,
    .extract_info  = flac_extract_info,
    .init          = flac_init,
    .decode_frame  = flac_decode_frame,
    .deinit        = flac_deinit,
    .pcm_buffers   = 2u,
    .seek          = flac_seek,
    .prepare_frame = flac_prepare_frame,
};
