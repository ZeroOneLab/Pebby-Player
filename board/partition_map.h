/**
 * @file    partition_map.h
 * @brief   F401RE 512KB 内部 Flash 分区唯一事实来源
 *
 * App / Bootloader 共用本头文件，避免两边地址漂移。
 * 所有地址为芯片绝对地址，所有大小单位为字节。
 *
 *   0x08000000 ~ 0x08007FFF  32KB  Bootloader  Sector 0-1
 *   0x08008000 ~ 0x0800FFFF  32KB  KV 参数区    Sector 2-3
 *   0x08010000 ~ 0x0807FFFF  448KB App          Sector 4-7
 *                                 App 尾部最后 16B 为 fw_meta_t trailer
 */

#ifndef PARTITION_MAP_H
#define PARTITION_MAP_H

#include <stdint.h>

#ifndef FLASH_BASE_ADDR
#define FLASH_BASE_ADDR             0x08000000u
#endif

#ifndef FLASH_TOTAL_SIZE
#define FLASH_TOTAL_SIZE            (512u * 1024u)
#endif

#define FLASH_BOOT_START            FLASH_BASE_ADDR
#define FLASH_BOOT_SIZE             (32u * 1024u)

#define FLASH_KV_START              (FLASH_BOOT_START + FLASH_BOOT_SIZE)
#define FLASH_KV_SIZE               (32u * 1024u)

#define FLASH_APP_START             (FLASH_KV_START + FLASH_KV_SIZE)
#define FLASH_APP_SIZE              (FLASH_TOTAL_SIZE - FLASH_BOOT_SIZE - FLASH_KV_SIZE)

/* F4 sector layout for the App area. Override these for another platform. */
#ifndef FLASH_APP_FIRST_SECTOR
#define FLASH_APP_FIRST_SECTOR      4u
#endif
#ifndef FLASH_APP_SECTOR_COUNT
#define FLASH_APP_SECTOR_COUNT      4u
#endif

#define FLASH_APP_TRAILER_SIZE      16u
#define FLASH_APP_TRAILER_ADDR      (FLASH_APP_START + FLASH_APP_SIZE - FLASH_APP_TRAILER_SIZE)

/* App 代码/常量区可用大小：尾部 16B 预留给 trailer */
#define FLASH_APP_IROM_SIZE         (FLASH_APP_SIZE - FLASH_APP_TRAILER_SIZE)

/* 相对 Flash 基址的偏移，供 VTOR / FAL partition 使用 */
#define FLASH_KV_OFFSET             (FLASH_KV_START - FLASH_BASE_ADDR)
#define FLASH_APP_OFFSET            (FLASH_APP_START - FLASH_BASE_ADDR)

#if (FLASH_BOOT_SIZE % 0x4000u) != 0
#error "Bootloader size must align to 16KB"
#endif
#if (FLASH_KV_SIZE % 0x8000u) != 0
#error "KV size must align to two 16KB sectors for FlashDB"
#endif
#if (FLASH_KV_OFFSET % 0x4000u) != 0
#error "KV offset must align to 16KB"
#endif
#if (FLASH_APP_SIZE % 0x4000u) != 0
#error "App size must align to 16KB"
#endif
#if (FLASH_BOOT_SIZE + FLASH_KV_SIZE + FLASH_APP_SIZE) != FLASH_TOTAL_SIZE
#error "Partition map must fill the internal flash"
#endif

#endif /* PARTITION_MAP_H */
