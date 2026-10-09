#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>

/**
 * @file    sha1.h
 * @brief   SHA-1 安全哈希算法（RFC 3174 参考实现）
 *
 * 基于 RFC 3174 "US Secure Hash Algorithm 1 (SHA1)" Appendix A
 * 的参考 C 实现，适配嵌入式环境。
 *
 * 使用方式：
 *   sha1_context_t ctx;
 *   sha1_init(&ctx);
 *   sha1_update(&ctx, data, len);   // 可多次调用
 *   sha1_final(&ctx, digest);       // digest: 20 字节输出
 */

#define SHA1_DIGEST_SIZE 20  /**< SHA-1 摘要长度（字节） */

/** SHA-1 计算上下文 */
typedef struct {
    uint32_t intermediate_hash[SHA1_DIGEST_SIZE / 4]; /**< 中间哈希状态   */
    uint32_t length_low;                              /**< 消息长度低 32 位 */
    uint32_t length_high;                             /**< 消息长度高 32 位 */
    uint8_t  message_block[64];                       /**< 512-bit 消息块缓冲区 */
    int16_t  message_block_index;                     /**< 消息块缓冲区索引 */
    int8_t   computed;                                /**< 是否已计算完成      */
    int8_t   corrupted;                               /**< 输入超长标记        */
} sha1_context_t;

/**
 * @brief   初始化 SHA-1 上下文
 * @param   [in] ctx:  SHA-1 上下文指针
 * @retval  无
 */
void sha1_init(sha1_context_t *ctx);

/**
 * @brief   输入待哈希数据
 * @param   [in] ctx:   SHA-1 上下文指针
 * @param   [in] data:  数据缓冲区
 * @param   [in] len:   数据长度（字节）
 * @retval  无
 * @note    若累计输入超过 2^64 位，ctx->corrupted 标记为真，后续 final 返回全零
 */
void sha1_update(sha1_context_t *ctx, const uint8_t *data, uint32_t len);

/**
 * @brief   完成 SHA-1 计算，输出 20 字节摘要
 * @param   [in]  ctx:     SHA-1 上下文指针
 * @param   [out] digest:  20 字节摘要输出缓冲区
 * @retval  无
 * @note    若 ctx->corrupted 为真，输出全零
 */
void sha1_final(sha1_context_t *ctx, uint8_t digest[SHA1_DIGEST_SIZE]);

#endif /* SHA1_H */
