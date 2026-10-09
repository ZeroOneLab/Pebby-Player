#include "crc32.h"

/* ================================================================
 *  实现细节
 * ================================================================ */

#define CRC32_POLY  0xEDB88320u  /**< IEEE 802.3 反向多项式 */
#define CRC32_XOR   0xFFFFFFFFu  /**< 初始值 / 最终异或值   */

/* 逐字节按位计算，不使用查表以节省 ROM */
uint32_t crc32_init(void)
{
    return CRC32_XOR;
}

uint32_t crc32_update(uint32_t crc, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;

    for (size_t i = 0; i < len; i++) {
        crc ^= p[i];
        for (int k = 0; k < 8; k++) {
            if (crc & 1u) {
                crc = (crc >> 1) ^ CRC32_POLY;
            } else {
                crc = crc >> 1;
            }
        }
    }
    return crc;
}

uint32_t crc32_final(uint32_t crc)
{
    return crc ^ CRC32_XOR;
}

uint32_t crc32_calc(const void *buf, size_t len)
{
    return crc32_final(crc32_update(crc32_init(), buf, len));
}
