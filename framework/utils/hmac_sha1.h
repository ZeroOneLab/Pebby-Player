#ifndef HMAC_SHA1_H
#define HMAC_SHA1_H

#include <stdint.h>

/**
 * @file    hmac_sha1.h
 * @brief   HMAC-SHA1 消息认证码（RFC 2104）
 *
 * 基于 RFC 2104 "HMAC: Keyed-Hashing for Message Authentication"
 * 使用 SHA-1 作为底层哈希函数。
 *
 * 使用方式：
 *   hmac_sha1(key, key_len, data, data_len, digest);
 *   // digest: 20 字节输出
 */

#define HMAC_SHA1_DIGEST_SIZE 20  /**< HMAC-SHA1 摘要长度（字节） */
#define HMAC_SHA1_BLOCK_SIZE  64  /**< SHA-1 内部块大小（字节）    */

/**
 * @brief   计算 HMAC-SHA1
 * @param   [in]  key:      密钥
 * @param   [in]  key_len:  密钥长度（字节）
 * @param   [in]  data:     消息数据
 * @param   [in]  data_len: 消息长度（字节）
 * @param   [out] digest:   20 字节 HMAC 输出
 * @retval  无
 */
void hmac_sha1(const uint8_t *key, uint32_t key_len,
               const uint8_t *data, uint32_t data_len,
               uint8_t digest[HMAC_SHA1_DIGEST_SIZE]);

#endif /* HMAC_SHA1_H */
