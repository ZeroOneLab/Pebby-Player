/**
 * @file    bootloader.h
 * @brief   Pebby Bootloader 公共常量与流程入口
 */

#ifndef BOOTLOADER_H
#define BOOTLOADER_H

#include <stdint.h>

#include "boot_board.h"
#include "fw_meta.h"

/* Bootloader 独立版本，不参与 SD 卡 App 升级包的版本比较。 */
#define BOOT_FIRMWARE_VERSION   "1.1"

/* 升级文件：FAT32 和 exFAT 共用根目录固定文件名 */
#define BOOT_UPDATE_PATH        "0:/UPDATE.BIN"

/* 升级模式等待 / 强制模式无文件超时 */
#define BOOT_UPGRADE_WAIT_MS    30000u
#define BOOT_RETRY_PERIOD_MS    1000u
#define BOOT_SUCCESS_HOLD_MS    1000u
#define BOOT_FAIL_HOLD_MS       2000u

/* App 向量表校验 */
int boot_app_vector_valid(void);

/* 跳转到 App（不返回） */
void boot_jump_to_app(void);

#endif /* BOOTLOADER_H */
