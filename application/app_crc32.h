#ifndef APP_CRC32_H
#define APP_CRC32_H

#include <stdint.h>

/** 计算存档使用的 CRC-32/ISO-HDLC。 */
uint32_t app_crc32(const uint8_t *data, uint32_t size);

#endif /* APP_CRC32_H */
