/**
 * @file    md5.c
 * @brief   MD5 消息摘要算法（RFC 1321）—— 嵌入式轻量实现
 *
 * 公有领域实现，参考 RFC 1321 规范。
 * 无动态内存分配，无全局变量，完全可重入。
 */

#include "md5.h"
#include <string.h>

/* ================================================================
 *  内部辅助
 * ================================================================ */

#define S11  7
#define S12 12
#define S13 17
#define S14 22
#define S21  5
#define S22  9
#define S23 14
#define S24 20
#define S31  4
#define S32 11
#define S33 16
#define S34 23
#define S41  6
#define S42 10
#define S43 15
#define S44 21

#define F(x, y, z) (((x) & (y)) | ((~(x)) & (z)))
#define G(x, y, z) (((x) & (z)) | ((y) & (~(z))))
#define H(x, y, z) ((x) ^ (y) ^ (z))
#define I(x, y, z) ((y) ^ ((x) | (~(z))))

#define ROTATE_LEFT(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

#define FF(a, b, c, d, x, s, ac)  \
    do {                          \
        (a) += F((b), (c), (d)) + (x) + (uint32_t)(ac); \
        (a)  = ROTATE_LEFT((a), (s));                    \
        (a) += (b);                                      \
    } while (0)

#define GG(a, b, c, d, x, s, ac)  \
    do {                          \
        (a) += G((b), (c), (d)) + (x) + (uint32_t)(ac); \
        (a)  = ROTATE_LEFT((a), (s));                    \
        (a) += (b);                                      \
    } while (0)

#define HH(a, b, c, d, x, s, ac)  \
    do {                          \
        (a) += H((b), (c), (d)) + (x) + (uint32_t)(ac); \
        (a)  = ROTATE_LEFT((a), (s));                    \
        (a) += (b);                                      \
    } while (0)

#define II(a, b, c, d, x, s, ac)  \
    do {                          \
        (a) += I((b), (c), (d)) + (x) + (uint32_t)(ac); \
        (a)  = ROTATE_LEFT((a), (s));                    \
        (a) += (b);                                      \
    } while (0)

/* ================================================================
 *  核心变换（4 轮 × 16 步）
 * ================================================================ */

static void md5_transform(uint32_t state[4], const uint8_t block[64])
{
    uint32_t a = state[0];
    uint32_t b = state[1];
    uint32_t c = state[2];
    uint32_t d = state[3];
    uint32_t x[16];

    /* 将 64 字节块解码为 16 个 32-bit 小端字 */
    for (int i = 0; i < 16; i++) {
        x[i] = (uint32_t)block[i * 4]
             | ((uint32_t)block[i * 4 + 1] << 8)
             | ((uint32_t)block[i * 4 + 2] << 16)
             | ((uint32_t)block[i * 4 + 3] << 24);
    }

    /* Round 1 */
    FF(a, b, c, d, x[ 0], S11, 0xD76AA478);
    FF(d, a, b, c, x[ 1], S12, 0xE8C7B756);
    FF(c, d, a, b, x[ 2], S13, 0x242070DB);
    FF(b, c, d, a, x[ 3], S14, 0xC1BDCEEE);
    FF(a, b, c, d, x[ 4], S11, 0xF57C0FAF);
    FF(d, a, b, c, x[ 5], S12, 0x4787C62A);
    FF(c, d, a, b, x[ 6], S13, 0xA8304613);
    FF(b, c, d, a, x[ 7], S14, 0xFD469501);
    FF(a, b, c, d, x[ 8], S11, 0x698098D8);
    FF(d, a, b, c, x[ 9], S12, 0x8B44F7AF);
    FF(c, d, a, b, x[10], S13, 0xFFFF5BB1);
    FF(b, c, d, a, x[11], S14, 0x895CD7BE);
    FF(a, b, c, d, x[12], S11, 0x6B901122);
    FF(d, a, b, c, x[13], S12, 0xFD987193);
    FF(c, d, a, b, x[14], S13, 0xA679438E);
    FF(b, c, d, a, x[15], S14, 0x49B40821);

    /* Round 2 */
    GG(a, b, c, d, x[ 1], S21, 0xF61E2562);
    GG(d, a, b, c, x[ 6], S22, 0xC040B340);
    GG(c, d, a, b, x[11], S23, 0x265E5A51);
    GG(b, c, d, a, x[ 0], S24, 0xE9B6C7AA);
    GG(a, b, c, d, x[ 5], S21, 0xD62F105D);
    GG(d, a, b, c, x[10], S22, 0x02441453);
    GG(c, d, a, b, x[15], S23, 0xD8A1E681);
    GG(b, c, d, a, x[ 4], S24, 0xE7D3FBC8);
    GG(a, b, c, d, x[ 9], S21, 0x21E1CDE6);
    GG(d, a, b, c, x[14], S22, 0xC33707D6);
    GG(c, d, a, b, x[ 3], S23, 0xF4D50D87);
    GG(b, c, d, a, x[ 8], S24, 0x455A14ED);
    GG(a, b, c, d, x[13], S21, 0xA9E3E905);
    GG(d, a, b, c, x[ 2], S22, 0xFCEFA3F8);
    GG(c, d, a, b, x[ 7], S23, 0x676F02D9);
    GG(b, c, d, a, x[12], S24, 0x8D2A4C8A);

    /* Round 3 */
    HH(a, b, c, d, x[ 5], S31, 0xFFFA3942);
    HH(d, a, b, c, x[ 8], S32, 0x8771F681);
    HH(c, d, a, b, x[11], S33, 0x6D9D6122);
    HH(b, c, d, a, x[14], S34, 0xFDE5380C);
    HH(a, b, c, d, x[ 1], S31, 0xA4BEEA44);
    HH(d, a, b, c, x[ 4], S32, 0x4BDECFA9);
    HH(c, d, a, b, x[ 7], S33, 0xF6BB4B60);
    HH(b, c, d, a, x[10], S34, 0xBEBFBC70);
    HH(a, b, c, d, x[13], S31, 0x289B7EC6);
    HH(d, a, b, c, x[ 0], S32, 0xEAA127FA);
    HH(c, d, a, b, x[ 3], S33, 0xD4EF3085);
    HH(b, c, d, a, x[ 6], S34, 0x04881D05);
    HH(a, b, c, d, x[ 9], S31, 0xD9D4D039);
    HH(d, a, b, c, x[12], S32, 0xE6DB99E5);
    HH(c, d, a, b, x[15], S33, 0x1FA27CF8);
    HH(b, c, d, a, x[ 2], S34, 0xC4AC5665);

    /* Round 4 */
    II(a, b, c, d, x[ 0], S41, 0xF4292244);
    II(d, a, b, c, x[ 7], S42, 0x432AFF97);
    II(c, d, a, b, x[14], S43, 0xAB9423A7);
    II(b, c, d, a, x[ 5], S44, 0xFC93A039);
    II(a, b, c, d, x[12], S41, 0x655B59C3);
    II(d, a, b, c, x[ 3], S42, 0x8F0CCC92);
    II(c, d, a, b, x[10], S43, 0xFFEFF47D);
    II(b, c, d, a, x[ 1], S44, 0x85845DD1);
    II(a, b, c, d, x[ 8], S41, 0x6FA87E4F);
    II(d, a, b, c, x[15], S42, 0xFE2CE6E0);
    II(c, d, a, b, x[ 6], S43, 0xA3014314);
    II(b, c, d, a, x[13], S44, 0x4E0811A1);
    II(a, b, c, d, x[ 4], S41, 0xF7537E82);
    II(d, a, b, c, x[11], S42, 0xBD3AF235);
    II(c, d, a, b, x[ 2], S43, 0x2AD7D2BB);
    II(b, c, d, a, x[ 9], S44, 0xEB86D391);

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

void md5_init(md5_ctx_t *ctx)
{
    ctx->count[0] = 0;
    ctx->count[1] = 0;

    /* RFC 1321 初始常量 */
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xEFCDAB89u;
    ctx->state[2] = 0x98BADCFEu;
    ctx->state[3] = 0x10325476u;
}

void md5_update(md5_ctx_t *ctx, const uint8_t *data, uint32_t len)
{
    uint32_t index = (ctx->count[0] >> 3) & 0x3Fu; /* 已缓冲字节数 (0~63) */
    uint32_t bit_len;

    /* 更新总比特数 */
    bit_len = len << 3;
    ctx->count[0] += bit_len;
    if (ctx->count[0] < bit_len) {
        ctx->count[1]++; /* 进位 */
    }
    ctx->count[1] += len >> 29;

    uint32_t space = 64u - index; /* 缓冲区剩余空间 */

    if (len >= space) {
        /* 填满当前缓冲块并变换 */
        memcpy(&ctx->buffer[index], data, space);
        md5_transform(ctx->state, ctx->buffer);

        /* 处理完整的 64 字节块 */
        uint32_t i;
        for (i = space; i + 63 < len; i += 64) {
            md5_transform(ctx->state, &data[i]);
        }
        index = 0;
        data += i;
        len  -= i;
    }

    /* 缓冲剩余数据 */
    if (len > 0) {
        memcpy(&ctx->buffer[index], data, len);
    }
}

void md5_final(md5_ctx_t *ctx, uint8_t *digest)
{
    static const uint8_t padding[64] = { 0x80 }; /* 首个填充字节 0x80，其余为 0 */

    uint8_t  bits[8];
    uint32_t index  = (ctx->count[0] >> 3) & 0x3Fu;
    uint32_t pad_len;

    /* 填充长度：至少 1 字节 + 8 字节长度，凑够 64 的倍数 */
    if (index < 56) {
        pad_len = 56u - index;
    } else {
        pad_len = 120u - index;
    }

    /* 保存原始比特长度（小端序 64-bit） */
    for (int i = 0; i < 8; i++) {
        bits[i] = (uint8_t)((ctx->count[i >> 2] >> ((i & 3) * 8)) & 0xFF);
    }

    /* 填充 */
    md5_update(ctx, padding, pad_len);
    md5_update(ctx, bits, 8);

    /* 输出摘要（小端序） */
    for (int i = 0; i < 4; i++) {
        digest[i * 4]     = (uint8_t)(ctx->state[i] & 0xFF);
        digest[i * 4 + 1] = (uint8_t)((ctx->state[i] >> 8) & 0xFF);
        digest[i * 4 + 2] = (uint8_t)((ctx->state[i] >> 16) & 0xFF);
        digest[i * 4 + 3] = (uint8_t)((ctx->state[i] >> 24) & 0xFF);
    }
}
