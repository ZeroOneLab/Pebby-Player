/**
 * @file    flac_dec.c
 * @brief   FLAC 帧解码器实现（16-bit，≤2 声道）
 *
 * 结构：
 *   1. 位读取（MSB first，64-bit 缓存，带越界标记）
 *   2. CRC8（帧头校验）
 *   3. 帧头解析（块长/采样率/声道分配/位宽/帧号）
 *   4. 子帧解码（恒定/原样/固定预测/LPC + Rice 残差）
 *   5. 声道还原（独立 / 左-侧 / 右-侧 / 中-侧）与单声道扩展
 *
 * 设计约束：
 *   - 不使用动态内存、不使用浮点、不依赖任何 RTOS/驱动接口；
 *   - 解码通道 0 时把它写进 PCM 缓冲的后半段（见 flac_dec.h 的内存约定），
 *     通道 1 解码时逐样本还原并交织，避免再申请一块块缓冲；
 *   - 位宽只支持 16-bit（侧声道 17-bit），24-bit 由上层拒绝。
 *
 * 本实现参考 FFmpeg FLAC 解码器（LGPL-2.1+）与 FLAC 格式规范。
 */

#include "flac_dec.h"

#include <string.h>

/* 调试定位：定义 FLAC_DEBUG 后可用 g_flac_dbg 观察失败位置（发布构建无开销） */
#ifdef FLAC_DEBUG
volatile int g_flac_dbg;
#define FLAC_DBG(x) (g_flac_dbg = (x))
#else
#define FLAC_DBG(x) ((void)0)
#endif

/* ================================================================
 *  内部常量与工具
 * ================================================================ */

#define FLAC_UNARY_ERR      0xFFFFFFFFu

#if defined(__CC_ARM)
static inline uint32_t flac_clz(uint32_t v)
{
    return (uint32_t)__clz(v);
}
#else
static uint32_t flac_clz(uint32_t v)
{
    uint32_t n = 0u;
    if (!v) return 32u;
    while (!(v & 0x80000000u)) { v <<= 1; n++; }
    return n;
}
#endif

static inline uint32_t flac_be16(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8) | p[1];
}

static inline uint32_t flac_be24(const uint8_t *p)
{
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
}

/* ================================================================
 *  1. 位读取
 * ================================================================ */

typedef struct {
    const uint8_t *base;
    uint32_t       size;      /**< 可用字节数                 */
    uint32_t       pos;       /**< 已装入缓存的字节下标       */
    uint64_t       cache;     /**< 有效位在低位，MSB 在前     */
    uint32_t       nbits;     /**< cache 中的有效位数（≤39）  */
    uint32_t       consumed;  /**< 已消费位数                 */
    uint8_t        bad;       /**< 1=解码器已判定位流错误     */
} flac_br_t;

/* 越界判定按"已消费位数"算：为了预取，允许读指针略超缓冲区末尾，
 * 只要真正消费掉的位没有超出可用数据就仍然有效。 */
static inline int flac_br_bad(const flac_br_t *br)
{
    return br->bad || (br->consumed > (br->size << 3));
}

static void flac_br_init(flac_br_t *br, const uint8_t *data, uint32_t size)
{
    br->base     = data;
    br->size     = size;
    br->pos      = 0u;
    br->cache    = 0u;
    br->nbits    = 0u;
    br->consumed = 0u;
    br->bad      = 0u;
}

/* 保证缓存中至少 n 位（n ≤ 32）；缓冲区末尾之后按 0 处理 */
static void flac_br_fill(flac_br_t *br, uint32_t n)
{
    while (br->nbits < n) {
        uint32_t byte = 0u;
        if (br->pos < br->size) {
            byte = br->base[br->pos];
        }
        br->pos++;
        br->cache = (br->cache << 8) | (uint64_t)byte;
        br->nbits += 8u;
    }
}

static inline uint32_t flac_br_get(flac_br_t *br, uint32_t n)
{
    uint32_t v;

    if (!n) return 0u;
    flac_br_fill(br, n);
    v = (uint32_t)(br->cache >> (br->nbits - n));
    br->nbits -= n;
    br->consumed += n;
    return (n >= 32u) ? v : (v & ((1u << n) - 1u));
}

static inline int32_t flac_br_gets(flac_br_t *br, uint32_t n)
{
    uint32_t v;

    if (!n) return 0;
    v = flac_br_get(br, n);
    if (n >= 32u) return (int32_t)v;
    return (int32_t)(v << (32u - n)) >> (32u - n);
}

/* 一元码：数 0 的个数直到遇到 1；返回 FLAC_UNARY_ERR 表示越界 */
static inline uint32_t flac_br_unary(flac_br_t *br)
{
    uint32_t zeros = 0u;

    for (;;) {
        uint32_t w, z;

        if (flac_br_bad(br)) { br->bad = 1u; return FLAC_UNARY_ERR; }
        flac_br_fill(br, 32u);
        w = (uint32_t)(br->cache >> (br->nbits - 32u));
        if (w) {
            z = flac_clz(w);
            br->nbits -= z + 1u;
            br->consumed += z + 1u;
            return zeros + z;
        }
        br->nbits -= 32u;
        br->consumed += 32u;
        zeros += 32u;
        if (zeros > (1u << 24)) { br->bad = 1u; return FLAC_UNARY_ERR; }
    }
}

static inline void flac_br_align(flac_br_t *br)
{
    uint32_t skip = (8u - (br->consumed & 7u)) & 7u;
    if (skip) (void)flac_br_get(br, skip);
}

/* ================================================================
 *  2. CRC8
 * ================================================================ */

static uint8_t flac_crc8(const uint8_t *p, uint32_t n)
{
    uint8_t crc = 0u;
    uint32_t i;

    while (n--) {
        crc ^= *p++;
        for (i = 0u; i < 8u; i++) {
            crc = (uint8_t)((crc & 0x80u) ? ((crc << 1) ^ 0x07u) : (crc << 1));
        }
    }
    return crc;
}

/* ================================================================
 *  3. 帧头
 * ================================================================ */

/* UTF-8 风格的帧号/采样号（最长 7 字节） */
static int flac_utf8_number(flac_br_t *br, uint64_t *out)
{
    uint32_t b = flac_br_get(br, 8u);
    uint32_t ones, i;
    uint64_t v;

    if (!(b & 0x80u)) {
        *out = b;
        return FLAC_OK;
    }
    ones = 0u;
    while (b & (0x80u >> ones)) ones++;
    if (ones < 2u || ones > 7u) return FLAC_ERR_DATA;

    v = b & ((1u << (7u - ones)) - 1u);
    for (i = 1u; i < ones; i++) {
        uint32_t c = flac_br_get(br, 8u);
        if ((c & 0xC0u) != 0x80u) return FLAC_ERR_DATA;
        v = (v << 6) | (c & 0x3Fu);
    }
    *out = v;
    return FLAC_OK;
}

static const uint32_t s_sample_rate_tab[12] = {
    0u, 88200u, 176400u, 192000u, 8000u, 16000u,
    22050u, 24000u, 32000u, 44100u, 48000u, 96000u
};

static const uint8_t s_sample_size_tab[8] = { 0u, 8u, 12u, 0u, 16u, 20u, 24u, 0u };

/* 解析帧头字段（不含 CRC8 校验） */
static int flac_header_read(const flac_stream_t *st, flac_br_t *br,
                            flac_frame_info_t *fi)
{
    uint32_t bs_code, sr_code, ch_code, ss_code;
    uint32_t blocksize, sample_rate, bps, channels, assignment;
    uint64_t number = 0u;
    uint8_t variable;

    (void)flac_br_get(br, 14u);              /* 同步字，入口已校验 */
    (void)flac_br_get(br, 1u);               /* 保留位             */
    variable = (uint8_t)flac_br_get(br, 1u); /* 块长策略           */
    bs_code  = flac_br_get(br, 4u);
    sr_code  = flac_br_get(br, 4u);
    ch_code  = flac_br_get(br, 4u);
    ss_code  = flac_br_get(br, 3u);
    if (flac_br_get(br, 1u) != 0u) return FLAC_ERR_DATA;   /* 保留位必须为 0 */

    if (flac_utf8_number(br, &number) != FLAC_OK) return FLAC_ERR_DATA;

    /* 块长 */
    if (bs_code == 0u) {
        return FLAC_ERR_DATA;                /* 保留值，真实文件不出现 */
    } else if (bs_code == 1u) {
        blocksize = 192u;
    } else if (bs_code <= 5u) {
        blocksize = 576u << (bs_code - 2u);
    } else if (bs_code == 6u) {
        blocksize = flac_br_get(br, 8u) + 1u;
    } else if (bs_code == 7u) {
        blocksize = flac_br_get(br, 16u) + 1u;
    } else {
        blocksize = 256u << (bs_code - 8u);
    }

    /* 采样率 */
    if (sr_code == 0u) {
        sample_rate = st->sample_rate;
    } else if (sr_code < 12u) {
        sample_rate = s_sample_rate_tab[sr_code];
    } else if (sr_code == 12u) {
        sample_rate = flac_br_get(br, 8u) * 1000u;
    } else if (sr_code == 13u) {
        sample_rate = flac_br_get(br, 16u);
    } else if (sr_code == 14u) {
        sample_rate = flac_br_get(br, 16u) * 10u;
    } else {
        return FLAC_ERR_DATA;
    }

    /* 位宽 */
    if (ss_code == 0u) {
        bps = st->bps;
    } else if (ss_code == 3u || ss_code == 7u) {
        return FLAC_ERR_DATA;
    } else {
        bps = s_sample_size_tab[ss_code];
    }

    /* 声道分配 */
    if (ch_code <= 7u) {
        assignment = ch_code;
        channels   = ch_code + 1u;
    } else if (ch_code <= 10u) {
        assignment = ch_code;
        channels   = 2u;
    } else {
        return FLAC_ERR_DATA;
    }

    if (channels != st->channels) return FLAC_ERR_DATA;
    if (bps != st->bps) return FLAC_ERR_DATA;
    if (!blocksize || blocksize > FLAC_MAX_BLOCK) return FLAC_ERR_UNSUPPORT;
    if (blocksize > st->max_blocksize) return FLAC_ERR_DATA;
    if (sample_rate != st->sample_rate) return FLAC_ERR_DATA;

    fi->blocksize   = blocksize;
    fi->sample_rate = sample_rate;
    fi->channels    = (uint8_t)channels;
    fi->assignment  = (uint8_t)assignment;
    fi->bps         = (uint8_t)bps;
    fi->variable    = variable;
    fi->number      = number;
    if (variable) {
        fi->start_sample = number;
    } else {
        uint32_t fixed = st->max_blocksize ? st->max_blocksize : blocksize;
        fi->start_sample = number * fixed;
    }
    return FLAC_OK;
}

int flac_frame_parse(const flac_stream_t *st, const uint8_t *p, uint32_t len,
                     flac_frame_info_t *fi)
{
    flac_br_t br;
    int rc;

    if (!st || !p || !fi || len < 6u) return FLAC_ERR_PARAM;
    if (p[0] != 0xFFu || (p[1] & 0xFCu) != 0xF8u) return FLAC_ERR_DATA;

    flac_br_init(&br, p, len);
    rc = flac_header_read(st, &br, fi);
    if (rc != FLAC_OK) return rc;
    if (flac_br_bad(&br)) return FLAC_ERR_DATA;

    fi->header_bytes = ((br.consumed + 7u) >> 3) + 1u;   /* 含 CRC8 字节 */
    if (fi->header_bytes > len) return FLAC_ERR_DATA;
    fi->frame_bytes = 0u;
    if (flac_crc8(p, fi->header_bytes - 1u) != p[fi->header_bytes - 1u]) {
        return FLAC_ERR_DATA;
    }
    return FLAC_OK;
}

/* ================================================================
 *  4. 子帧解码
 * ================================================================ */

typedef struct {
    flac_br_t br;
    int16_t  *pcm;       /**< 交织输出，2*bs 个 int16            */
    int16_t  *ch0;       /**< 通道 0 平面暂存，bs 个 int16       */
    uint8_t  *ch0_hi;    /**< right-side 帧的通道 0 第 17 位     */
    uint32_t  bs;
    uint8_t   assignment;
    uint8_t   bps;
    uint8_t   ch;
    uint8_t   wasted;
} flac_dec_t;

/* 写入一个已还原的样本：通道 0 进平面缓冲，通道 1 交织输出 */
static inline void flac_put(flac_dec_t *d, uint32_t i, int32_t v)
{
    v <<= d->wasted;

    if (d->ch == 0u) {
        if (d->assignment == 9u) {
            /* right-side：通道 0 是 side，需要 17 bit，高位进位图 */
            d->ch0[i] = (int16_t)(uint16_t)v;
            if (((uint32_t)v >> 16) & 1u) {
                d->ch0_hi[i >> 3] |= (uint8_t)(1u << (i & 7u));
            }
        } else {
            d->ch0[i] = (int16_t)v;
        }
        return;
    }

    {
        int32_t s0 = d->ch0[i];
        int32_t l, r;

        if (d->assignment == 9u) {
            int32_t side = (int32_t)(uint16_t)s0;
            if (d->ch0_hi[i >> 3] & (uint8_t)(1u << (i & 7u))) side |= 0x10000;
            side = (side << 15) >> 15;         /* 符号扩展到 17 bit */
            r = v;
            l = side + r;
        } else if (d->assignment == 8u) {
            l = s0;
            r = s0 - v;
        } else if (d->assignment == 10u) {
            int32_t m2 = (s0 << 1) | (v & 1);
            l = (m2 + v) >> 1;
            r = (m2 - v) >> 1;
        } else {
            l = s0;
            r = v;
        }
        d->pcm[2u * i]      = (int16_t)l;
        d->pcm[2u * i + 1u] = (int16_t)r;
    }
}

/* 残差头：输出分区数、分区样本数、参数位数 */
static int flac_residual_head(flac_dec_t *d, uint32_t order, uint32_t *parts,
                              uint32_t *psize, uint32_t *param_bits)
{
    uint32_t method = flac_br_get(&d->br, 2u);
    uint32_t porder, n;

    if (method > 1u) return FLAC_ERR_DATA;
    porder = flac_br_get(&d->br, 4u);
    n = d->bs >> porder;
    if (!n || ((n << porder) != d->bs)) return FLAC_ERR_DATA;
    if (order > n) return FLAC_ERR_DATA;

    *parts      = 1u << porder;
    *psize      = n;
    *param_bits = method ? 5u : 4u;
    return FLAC_OK;
}

/* 解码一条 Rice 码的残差值 */
static inline int32_t flac_rice(flac_br_t *br, uint32_t k)
{
    uint32_t q = flac_br_unary(br);
    uint32_t v;

    if (q == FLAC_UNARY_ERR) {
        br->bad = 1u;
        return 0;
    }
    v = q << k;
    if (k) v |= flac_br_get(br, k);
    return (int32_t)(v >> 1) ^ -(int32_t)(v & 1u);
}

/* 固定预测（order 0..4） */
static int flac_decode_fixed(flac_dec_t *d, uint32_t order, uint32_t bps)
{
    int32_t  w[4] = { 0, 0, 0, 0 };
    int32_t  h0 = 0, h1 = 0, h2 = 0, h3 = 0, s;
    uint32_t i, p, parts, psize, pbits, n;
    int rc;

    for (i = 0u; i < order; i++) {
        w[i] = flac_br_gets(&d->br, bps);
        flac_put(d, i, w[i]);
    }
    switch (order) {
    case 1: h0 = w[0]; break;
    case 2: h0 = w[1]; h1 = w[0]; break;
    case 3: h0 = w[2]; h1 = w[1]; h2 = w[0]; break;
    case 4: h0 = w[3]; h1 = w[2]; h2 = w[1]; h3 = w[0]; break;
    default: break;
    }

    rc = flac_residual_head(d, order, &parts, &psize, &pbits);
    if (rc != FLAC_OK) return rc;

    i = order;
    for (p = 0u; p < parts; p++) {
        uint32_t param = flac_br_get(&d->br, pbits);
        int      escape = (param == ((pbits == 4u) ? 15u : 31u));
        uint32_t eb = 0u;

        if (escape) eb = flac_br_get(&d->br, 5u);
        n = psize - ((p == 0u) ? order : 0u);

        for (; n; n--, i++) {
            int32_t r = escape ? flac_br_gets(&d->br, eb) : flac_rice(&d->br, param);

            switch (order) {
            case 0:  s = r; break;
            case 1:  s = r + h0; break;
            case 2:  s = r + (h0 << 1) - h1; break;
            case 3:  s = r + 3 * h0 - 3 * h1 + h2; break;
            default: s = r + (h0 << 2) - 6 * h1 + (h2 << 2) - h3; break;
            }
            h3 = h2; h2 = h1; h1 = h0; h0 = s;
            flac_put(d, i, s);
        }
        if (flac_br_bad(&d->br)) return FLAC_ERR_DATA;
    }
    return FLAC_OK;
}

/* LPC 预测（order 1..32） */
static int flac_decode_lpc(flac_dec_t *d, uint32_t order, uint32_t bps)
{
    int32_t  hist[FLAC_MAX_LPC_ORDER];
    int32_t  coeff[FLAC_MAX_LPC_ORDER];
    uint32_t h = 0u, i, p, parts, psize, pbits, n, j;
    uint32_t prec;
    int32_t  qlevel, s;
    int rc;

    if (order > FLAC_MAX_LPC_ORDER) return FLAC_ERR_DATA;

    for (i = 0u; i < order; i++) {
        s = flac_br_gets(&d->br, bps);
        hist[h] = s;
        h = (h + 1u) & (FLAC_MAX_LPC_ORDER - 1u);
        flac_put(d, i, s);
    }

    prec = flac_br_get(&d->br, 4u) + 1u;
    qlevel = flac_br_gets(&d->br, 5u);
    if (prec == 16u || qlevel < 0 || qlevel > 15) return FLAC_ERR_DATA;
    for (i = 0u; i < order; i++) {
        coeff[i] = flac_br_gets(&d->br, prec);
    }

    rc = flac_residual_head(d, order, &parts, &psize, &pbits);
    if (rc != FLAC_OK) return rc;

    i = order;
    for (p = 0u; p < parts; p++) {
        uint32_t param = flac_br_get(&d->br, pbits);
        int      escape = (param == ((pbits == 4u) ? 15u : 31u));
        uint32_t eb = 0u;

        if (escape) eb = flac_br_get(&d->br, 5u);
        n = psize - ((p == 0u) ? order : 0u);

        for (; n; n--, i++) {
            int32_t r = escape ? flac_br_gets(&d->br, eb) : flac_rice(&d->br, param);
            int64_t pred = 0;
            uint32_t idx = h;

            for (j = 0u; j < order; j++) {
                idx = (idx - 1u) & (FLAC_MAX_LPC_ORDER - 1u);
                pred += (int64_t)coeff[j] * hist[idx];
            }
            s = r + (int32_t)(pred >> qlevel);
            hist[h] = s;
            h = (h + 1u) & (FLAC_MAX_LPC_ORDER - 1u);
            flac_put(d, i, s);
        }
        if (flac_br_bad(&d->br)) return FLAC_ERR_DATA;
    }
    return FLAC_OK;
}

/* 解码一个子帧 */
static int flac_subframe(flac_dec_t *d, uint32_t ch)
{
    uint32_t type;
    int32_t  bps = d->bps;
    uint32_t i;

    d->ch     = (uint8_t)ch;
    d->wasted = 0u;

    if (flac_br_get(&d->br, 1u) != 0u) { FLAC_DBG(201); return FLAC_ERR_DATA; } /* 零填充位 */
    type = flac_br_get(&d->br, 6u);

    if (flac_br_get(&d->br, 1u) != 0u) {                       /* wasted bits */
        uint32_t zeros = flac_br_unary(&d->br);
        if (zeros == FLAC_UNARY_ERR || zeros > 15u) { FLAC_DBG(202); return FLAC_ERR_DATA; }
        d->wasted = (uint8_t)(zeros + 1u);
    }

    /* 侧声道比主声道多 1 bit */
    if (d->assignment == 9u && ch == 0u) bps++;
    if ((d->assignment == 8u || d->assignment == 10u) && ch == 1u) bps++;
    bps -= d->wasted;
    if (bps < 1 || bps > 32) { FLAC_DBG(203); return FLAC_ERR_DATA; }

    if (type == 0u) {                                          /* 恒定 */
        int32_t v = flac_br_gets(&d->br, (uint32_t)bps);
        for (i = 0u; i < d->bs; i++) flac_put(d, i, v);
        return FLAC_OK;
    }
    if (type == 1u) {                                          /* 原样 */
        for (i = 0u; i < d->bs; i++) {
            flac_put(d, i, flac_br_gets(&d->br, (uint32_t)bps));
        }
        return FLAC_OK;
    }
    if (type >= 8u && type <= 12u) {                           /* 固定预测 */
        int rc = flac_decode_fixed(d, type & 7u, (uint32_t)bps);
        if (rc != FLAC_OK) FLAC_DBG(204 + (int)(type & 7u));
        return rc;
    }
    if (type >= 32u) {                                         /* LPC */
        int rc = flac_decode_lpc(d, (type & 31u) + 1u, (uint32_t)bps);
        if (rc != FLAC_OK) FLAC_DBG(212);
        return rc;
    }
    FLAC_DBG(219);
    return FLAC_ERR_DATA;                                      /* 保留类型 */
}

/* ================================================================
 *  5. 整帧
 * ================================================================ */

int flac_frame_decode(const flac_stream_t *st, const uint8_t *p, uint32_t len,
                      int16_t *pcm, uint32_t max_frames, uint8_t *ch0_hi,
                      flac_frame_info_t *fi)
{
    flac_dec_t d;
    int rc;
    uint32_t i;

    if (!st || !p || !pcm || !fi || len < 6u || !max_frames) return FLAC_ERR_PARAM;
    if (p[0] != 0xFFu || (p[1] & 0xFCu) != 0xF8u) return FLAC_ERR_DATA;

    memset(&d, 0, sizeof(d));
    flac_br_init(&d.br, p, len);
    rc = flac_header_read(st, &d.br, fi);
    if (rc != FLAC_OK) { FLAC_DBG(101); return rc; }
    if (flac_br_bad(&d.br)) { FLAC_DBG(102); return FLAC_ERR_DATA; }

    fi->header_bytes = ((d.br.consumed + 7u) >> 3) + 1u;   /* 含 CRC8 字节 */
    if (fi->header_bytes > len) { FLAC_DBG(103); return FLAC_ERR_DATA; }
    if (flac_crc8(p, fi->header_bytes - 1u) != p[fi->header_bytes - 1u]) {
        FLAC_DBG(104);
        return FLAC_ERR_DATA;
    }
    if (fi->blocksize > max_frames) { FLAC_DBG(105); return FLAC_ERR_PARAM; }
    if (fi->bps != 16u) { FLAC_DBG(106); return FLAC_ERR_UNSUPPORT; }
    (void)flac_br_get(&d.br, 8u);             /* 跳过帧头 CRC8 字节 */

    d.pcm        = pcm;
    d.ch0        = pcm + fi->blocksize;
    d.ch0_hi     = ch0_hi;
    d.bs         = fi->blocksize;
    d.assignment = fi->assignment;
    d.bps        = fi->bps;

    if (fi->assignment == 9u) {
        if (!ch0_hi) { FLAC_DBG(107); return FLAC_ERR_PARAM; }
        memset(ch0_hi, 0, (fi->blocksize + 7u) >> 3);
    }

    rc = flac_subframe(&d, 0u);
    if (rc != FLAC_OK) return rc;

    if (fi->channels == 2u) {
        rc = flac_subframe(&d, 1u);
        if (rc != FLAC_OK) return rc;
    } else {
        /* 单声道：展开成双声道；先取值，避免最后一个样本被覆盖 */
        for (i = 0u; i < fi->blocksize; i++) {
            int16_t s = d.ch0[i];
            pcm[2u * i]      = s;
            pcm[2u * i + 1u] = s;
        }
    }

    flac_br_align(&d.br);
    (void)flac_br_get(&d.br, 16u);            /* 帧尾 CRC16，不校验 */
    if (flac_br_bad(&d.br)) { FLAC_DBG(110); return FLAC_ERR_DATA; }

    fi->frame_bytes = (d.br.consumed + 7u) >> 3;
    if (fi->frame_bytes > len) { FLAC_DBG(111); return FLAC_ERR_DATA; }
    return FLAC_OK;
}

/* ================================================================
 *  6. STREAMINFO
 * ================================================================ */

int flac_streaminfo_parse(const uint8_t *data, flac_stream_t *st)
{
    if (!data || !st) return FLAC_ERR_PARAM;

    memset(st, 0, sizeof(*st));
    st->min_blocksize = (uint16_t)flac_be16(data);
    st->max_blocksize = (uint16_t)flac_be16(data + 2);
    st->min_framesize = flac_be24(data + 4);
    st->max_framesize = flac_be24(data + 7);
    st->sample_rate   = ((uint32_t)data[10] << 12)
                      | ((uint32_t)data[11] << 4)
                      | ((uint32_t)data[12] >> 4);
    st->channels      = (uint8_t)(((data[12] >> 1) & 0x07u) + 1u);
    st->bps           = (uint8_t)((((uint32_t)data[12] & 0x01u) << 4)
                      | ((uint32_t)data[13] >> 4)) + 1u;
    st->total_samples = ((uint64_t)(data[13] & 0x0Fu) << 32)
                      | ((uint64_t)data[14] << 24)
                      | ((uint64_t)data[15] << 16)
                      | ((uint64_t)data[16] << 8)
                      | (uint64_t)data[17];
    st->variable_blocksize = (uint8_t)(st->min_blocksize != st->max_blocksize);

    if (!st->sample_rate) return FLAC_ERR_DATA;
    if (st->channels < 1u || st->channels > 8u) return FLAC_ERR_DATA;
    if (st->bps < 4u || st->bps > 32u) return FLAC_ERR_DATA;
    if (!st->max_blocksize) return FLAC_ERR_DATA;
    return FLAC_OK;
}
