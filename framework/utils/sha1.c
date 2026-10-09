/**
 * @file    sha1.c
 * @brief   SHA-1 安全哈希算法——RFC 3174 Appendix A 参考 C 实现
 *
 * 原始来源：https://www.rfc-editor.org/rfc/rfc3174
 * 适配：命名风格、类型、嵌入式环境。
 */

#include "sha1.h"

/*
 *  常量
 */

#define SHA1_MASK 0x0000000F  /**< 索引掩码 */

/*
 *  函数原型——前向声明（按调用关系排序，避免多余声明）
 */

static void sha1_process_message_block(sha1_context_t *ctx);
static void sha1_pad_message(sha1_context_t *ctx);

/* ================================================================
 *  公开 API
 * ================================================================ */

/**
 *  SHA-1 初始化 —— 重置摘要为初始常量
 */
void sha1_init(sha1_context_t *ctx)
{
    if (!ctx) return;

    ctx->length_low         = 0;
    ctx->length_high        = 0;
    ctx->message_block_index = 0;

    ctx->intermediate_hash[0] = 0x67452301;
    ctx->intermediate_hash[1] = 0xEFCDAB89;
    ctx->intermediate_hash[2] = 0x98BADCFE;
    ctx->intermediate_hash[3] = 0x10325476;
    ctx->intermediate_hash[4] = 0xC3D2E1F0;

    ctx->computed  = 0;
    ctx->corrupted = 0;
}

/**
 *  SHA-1 数据输入 —— 支持多次追加
 */
void sha1_update(sha1_context_t *ctx, const uint8_t *data, uint32_t len)
{
    if (!ctx || !data || !len) return;
    if (ctx->computed || ctx->corrupted) {
        ctx->corrupted = 1;
        return;
    }

    for (uint32_t i = 0; i < len; i++) {
        ctx->message_block[ctx->message_block_index++] = data[i];

        ctx->length_low += 8;
        if (ctx->length_low == 0) {
            ctx->length_high++;
            /* 超过 2^64 位 → 标记损坏 */
            if (ctx->length_high == 0) {
                ctx->corrupted = 1;
                return;
            }
        }

        if (ctx->message_block_index == 64)
            sha1_process_message_block(ctx);
    }
}

/**
 *  SHA-1 完成 —— 输出 20 字节摘要
 */
void sha1_final(sha1_context_t *ctx, uint8_t digest[SHA1_DIGEST_SIZE])
{
    if (!ctx || !digest) return;

    if (ctx->corrupted) {
        for (int i = 0; i < SHA1_DIGEST_SIZE; i++)
            digest[i] = 0;
        return;
    }

    if (!ctx->computed) {
        sha1_pad_message(ctx);
        ctx->computed = 1;
    }

    for (int i = 0; i < SHA1_DIGEST_SIZE; i++)
        digest[i] = (uint8_t)(ctx->intermediate_hash[i >> 2] >> (8 * (3 - (i & 0x03))));
}

/* ================================================================
 *  内部函数
 * ================================================================ */

/*
 *  循环左移 —— 从 RFC 3174 原样保留
 */
static uint32_t sha1_circular_shift(int bits, uint32_t word)
{
    return (word << bits) | (word >> (32 - bits));
}

/*
 *  处理 512-bit 消息块
 */
static void sha1_process_message_block(sha1_context_t *ctx)
{
    /* 常量定义 —— RFC 3174 标准常量 */
    static const uint32_t K[] = {
        0x5A827999, /*  0 <= t <= 19 */
        0x6ED9EBA1, /* 20 <= t <= 39 */
        0x8F1BBCDC, /* 40 <= t <= 59 */
        0xCA62C1D6, /* 60 <= t <= 79 */
    };

    uint32_t W[80];            /* 消息调度          */
    uint32_t temp;             /* 临时字            */
    uint32_t A, B, C, D, E;   /* 工作变量          */

    /* 初始化前 16 个字 */
    for (int t = 0; t < 16; t++) {
        W[t]  = (uint32_t)ctx->message_block[t * 4]     << 24;
        W[t] |= (uint32_t)ctx->message_block[t * 4 + 1] << 16;
        W[t] |= (uint32_t)ctx->message_block[t * 4 + 2] << 8;
        W[t] |= (uint32_t)ctx->message_block[t * 4 + 3];
    }

    for (int t = 16; t < 80; t++)
        W[t] = sha1_circular_shift(1, W[t - 3] ^ W[t - 8] ^ W[t - 14] ^ W[t - 16]);

    A = ctx->intermediate_hash[0];
    B = ctx->intermediate_hash[1];
    C = ctx->intermediate_hash[2];
    D = ctx->intermediate_hash[3];
    E = ctx->intermediate_hash[4];

    for (int t = 0; t < 20; t++) {
        temp = sha1_circular_shift(5, A) + ((B & C) | ((~B) & D)) + E + W[t] + K[0];
        E = D;
        D = C;
        C = sha1_circular_shift(30, B);
        B = A;
        A = temp;
    }

    for (int t = 20; t < 40; t++) {
        temp = sha1_circular_shift(5, A) + (B ^ C ^ D) + E + W[t] + K[1];
        E = D;
        D = C;
        C = sha1_circular_shift(30, B);
        B = A;
        A = temp;
    }

    for (int t = 40; t < 60; t++) {
        temp = sha1_circular_shift(5, A) + ((B & C) | (B & D) | (C & D)) + E + W[t] + K[2];
        E = D;
        D = C;
        C = sha1_circular_shift(30, B);
        B = A;
        A = temp;
    }

    for (int t = 60; t < 80; t++) {
        temp = sha1_circular_shift(5, A) + (B ^ C ^ D) + E + W[t] + K[3];
        E = D;
        D = C;
        C = sha1_circular_shift(30, B);
        B = A;
        A = temp;
    }

    ctx->intermediate_hash[0] += A;
    ctx->intermediate_hash[1] += B;
    ctx->intermediate_hash[2] += C;
    ctx->intermediate_hash[3] += D;
    ctx->intermediate_hash[4] += E;

    ctx->message_block_index = 0;
}

/*
 *  填充消息 —— 追加 1 位 + 补零 + 64-bit 长度
 */
static void sha1_pad_message(sha1_context_t *ctx)
{
    /* 检查是否需要额外块（当前块剩余空间 < 9 字节） */
    if (ctx->message_block_index > 55) {
        ctx->message_block[ctx->message_block_index++] = 0x80;
        while (ctx->message_block_index < 64)
            ctx->message_block[ctx->message_block_index++] = 0;

        sha1_process_message_block(ctx);

        while (ctx->message_block_index < 56)
            ctx->message_block[ctx->message_block_index++] = 0;
    } else {
        ctx->message_block[ctx->message_block_index++] = 0x80;
        while (ctx->message_block_index < 56)
            ctx->message_block[ctx->message_block_index++] = 0;
    }

    /* 追加 64-bit 消息长度（big-endian） */
    ctx->message_block[56] = (uint8_t)(ctx->length_high >> 24);
    ctx->message_block[57] = (uint8_t)(ctx->length_high >> 16);
    ctx->message_block[58] = (uint8_t)(ctx->length_high >> 8);
    ctx->message_block[59] = (uint8_t)(ctx->length_high);
    ctx->message_block[60] = (uint8_t)(ctx->length_low  >> 24);
    ctx->message_block[61] = (uint8_t)(ctx->length_low  >> 16);
    ctx->message_block[62] = (uint8_t)(ctx->length_low  >> 8);
    ctx->message_block[63] = (uint8_t)(ctx->length_low);

    sha1_process_message_block(ctx);
}
