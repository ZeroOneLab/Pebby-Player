#ifndef _FAL_CFG_H_
#define _FAL_CFG_H_

#include <fdb_cfg.h>
#include "app_config.h"

/* ================================================================
 *  Flash 设备表 —— 单 Flash 语义
 *   硬件由 board_config.h 选型（BOARD_FLASH_SFUD/INTERNAL_EN），
 *   设备注册名由 app_config.h 指定（APP_FLASH0_DEV_NAME）。
 * ================================================================ */

#include "board_config.h"   /* 本平台 Flash 硬件参数 */

extern const struct fal_flash_dev fal_flash0;

#if APP_FLASH0_DEV_EN
#define FAL_FLASH_DEV_TABLE         { &fal_flash0 }
#else
#define FAL_FLASH_DEV_TABLE         { 0 }
#endif

/* ================================================================
 *  分区表
 * ================================================================ */
#ifdef FAL_PART_HAS_TABLE_CFG

#if APP_FLASH0_DEV_EN
/* flash0 设备本身只覆盖 KV 区，因此分区偏移固定为 0 */
#define FAL_PART_TABLE              { { FAL_PART_MAGIC_WORD, APP_STORAGE_PARAM_PARTITION, APP_FLASH0_DEV_NAME, \
                                        0, APP_FLASH0_KV_SIZE, 0 }, }
#else
#define FAL_PART_TABLE              { 0 }
#endif

#endif /* FAL_PART_HAS_TABLE_CFG */

#endif /* _FAL_CFG_H_ */
