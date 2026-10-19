/**
 * @file    fw_meta.h
 * @brief   UPDATE.BIN 文件头 / App 尾部 trailer 的 16 字节元信息
 *
 * 文件布局：16B fw_meta_t + App 二进制
 * App 布局：App 二进制 + 末尾 16B fw_meta_t（由 Bootloader 写入）
 */

#ifndef FW_META_H
#define FW_META_H

#include <stdint.h>

#define FW_MAGIC        0x57464250u   /* 小端内存字节：'P' 'B' 'F' 'W' */
#define FW_META_SIZE    16u

typedef struct {
    uint32_t magic;
    uint32_t version;   /* major<<16 | minor<<8 | patch */
    uint32_t size;      /* App 二进制大小（不含本结构） */
    uint32_t crc32;     /* App 二进制 CRC32 */
} fw_meta_t;

/* 编译期确认结构体严格为 16 字节 */
typedef char fw_meta_size_check[(sizeof(fw_meta_t) == FW_META_SIZE) ? 1 : -1];

#define FW_VERSION_MAKE(major, minor, patch) \
    ((((uint32_t)(major) & 0xFFu) << 16) | \
     (((uint32_t)(minor) & 0xFFu) << 8)  | \
     ((uint32_t)(patch) & 0xFFu))

#define FW_VERSION_MAJOR(v)  (((v) >> 16) & 0xFFu)
#define FW_VERSION_MINOR(v)  (((v) >> 8) & 0xFFu)
#define FW_VERSION_PATCH(v)  ((v) & 0xFFu)

#endif /* FW_META_H */
