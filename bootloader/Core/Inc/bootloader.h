/**
 * @file    bootloader.h
 * @brief   Pebby Bootloader 公共常量与流程入口
 */

#ifndef BOOTLOADER_H
#define BOOTLOADER_H

#include <stdint.h>

#include "partition_map.h"
#include "fw_meta.h"

/* 升级文件：根目录固定 8.3 名称，不依赖 LFN */
#define BOOT_UPDATE_PATH        "0:/UPDATE.BIN"

/* 升级模式等待 / 强制模式无文件超时 */
#define BOOT_UPGRADE_WAIT_MS    30000u
#define BOOT_RETRY_PERIOD_MS    1000u
#define BOOT_SUCCESS_HOLD_MS    3000u
#define BOOT_FAIL_HOLD_MS       2000u

/* App 向量表校验 */
int boot_app_vector_valid(void);

/* 跳转到 App（不返回） */
void boot_jump_to_app(void);

#endif /* BOOTLOADER_H */
