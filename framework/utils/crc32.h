#ifndef CRC32_H
#define CRC32_H

#include <stdint.h>
#include <stddef.h>

/**
 * @brief   获取 CRC32 初始值（IEEE 802.3）
 * @param   无
 * @retval  初始累加值
 */
uint32_t crc32_init(void);

/**
 * @brief   增量累加一段数据到 CRC32
 * @param   [in] crc: 当前累加值（首次传 crc32_init()）
 * @param   [in] buf: 数据缓冲区
 * @param   [in] len: 数据长度（字节）
 * @retval  更新后的累加值
 */
uint32_t crc32_update(uint32_t crc, const void *buf, size_t len);

/**
 * @brief   结束累加，得到最终 CRC32
 * @param   [in] crc: 当前累加值
 * @retval  最终 CRC32 值
 */
uint32_t crc32_final(uint32_t crc);

/**
 * @brief   一次性计算整段数据的 CRC32
 * @param   [in] buf: 数据缓冲区
 * @param   [in] len: 数据长度（字节）
 * @retval  CRC32 值
 */
uint32_t crc32_calc(const void *buf, size_t len);

#endif /* CRC32_H */
