/**
 * @file    hmac_sha1.c
 * @brief   HMAC-SHA1 消息认证码——RFC 2104 标准实现
 *
 * 原始来源：https://www.rfc-editor.org/rfc/rfc2104
 * 算法：
 *   HMAC(K, text) = H(K XOR opad, H(K XOR ipad, text))
 *
 * 适配：命名风格、嵌入式环境。
 */

#include "hmac_sha1.h"
#include "sha1.h"

#include <string.h>

/**
 *  HMAC-SHA1 核心计算
 *
 *  ipad = 0x36 重复 B 次 (B = 64)
 *  opad = 0x5C 重复 B 次
 */
void hmac_sha1(const uint8_t *key, uint32_t key_len,
               const uint8_t *data, uint32_t data_len,
               uint8_t digest[HMAC_SHA1_DIGEST_SIZE])
{
    if (!key || !data || !digest || !key_len || !data_len) return;

    sha1_context_t ctx;
    uint8_t        k_ipad[HMAC_SHA1_BLOCK_SIZE];
    uint8_t        k_opad[HMAC_SHA1_BLOCK_SIZE];
    uint8_t        tk[HMAC_SHA1_DIGEST_SIZE];

    /* 密钥 > 块大小时，先哈希再使用 */
    if (key_len > HMAC_SHA1_BLOCK_SIZE) {
        sha1_init(&ctx);
        sha1_update(&ctx, key, key_len);
        sha1_final(&ctx, tk);
        key     = tk;
        key_len = HMAC_SHA1_DIGEST_SIZE;
    }

    /* 构造 ipad / opad */
    memset(k_ipad, 0x36, HMAC_SHA1_BLOCK_SIZE);
    memset(k_opad, 0x5C, HMAC_SHA1_BLOCK_SIZE);

    for (uint32_t i = 0; i < key_len; i++) {
        k_ipad[i] ^= key[i];
        k_opad[i] ^= key[i];
    }

    /* 内层哈希：H(K XOR ipad || text) */
    sha1_init(&ctx);
    sha1_update(&ctx, k_ipad, HMAC_SHA1_BLOCK_SIZE);
    sha1_update(&ctx, data, data_len);
    sha1_final(&ctx, digest);

    /* 外层哈希：H(K XOR opad || inner_hash) */
    sha1_init(&ctx);
    sha1_update(&ctx, k_opad, HMAC_SHA1_BLOCK_SIZE);
    sha1_update(&ctx, digest, HMAC_SHA1_DIGEST_SIZE);
    sha1_final(&ctx, digest);
}
