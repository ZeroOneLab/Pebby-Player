#ifndef MD5_H
#define MD5_H

/**
 * @file    md5.h
 * @brief   轻量 MD5 哈希（RFC 1321），嵌入式优化
 *
 * 接口风格参考标准 MD5 实现，无需动态内存分配。
 * 典型用法：
 *   md5_ctx_t ctx;
 *   md5_init(&ctx);
 *   md5_update(&ctx, data1, len1);
 *   md5_update(&ctx, data2, len2);
 *   md5_final(&ctx, digest);   // digest 指向 uint8_t[16]
 *
 * ROM 占用：约 1KB（含 64 字节 T 表）
 * RAM 占用：约 120 字节（md5_ctx_t）
 */

#include <stdint.h>

/* ================================================================
 *  类型定义
 * ================================================================ */

/** @brief MD5 上下文（调用方分配，如栈变量） */
typedef struct {
    uint32_t state[4];      /**< A, B, C, D 状态寄存器          */
    uint32_t count[2];      /**< 已处理比特数（64-bit）          */
    uint8_t  buffer[64];    /**< 输入缓冲（512-bit 块）          */
} md5_ctx_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   初始化 MD5 上下文
 * @param   [in] ctx: MD5 上下文指针
 * @retval  无
 */
void md5_init(md5_ctx_t *ctx);

/**
 * @brief   更新 MD5 计算（追加数据）
 * @param   [in] ctx:  MD5 上下文指针
 * @param   [in] data: 输入数据
 * @param   [in] len:  数据长度（字节）
 * @retval  无
 * @note    可多次调用，累计处理任意长度数据。
 */
void md5_update(md5_ctx_t *ctx, const uint8_t *data, uint32_t len);

/**
 * @brief   完成 MD5 计算，输出 128-bit 摘要
 * @param   [in]  ctx:    MD5 上下文指针
 * @param   [out] digest: 16 字节缓冲区（uint8_t[16]）
 * @retval  无
 * @note    调用后 ctx 不可再用于 md5_update。
 *          如需重新计算，需再次 md5_init。
 */
void md5_final(md5_ctx_t *ctx, uint8_t *digest);

#endif /* MD5_H */
