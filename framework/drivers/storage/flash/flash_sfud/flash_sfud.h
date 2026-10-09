/**
 * @file    flash_sfud.h
 * @brief   外部 SPI NOR Flash 设备驱动（基于 SFUD）—— flash_dev_ops_t 实现
 *
 * 依赖链：flash_sfud → SFUD（芯片级）→ bsp_spi（平台 SPI）。
 * 芯片无关：换 SPI NOR 只需改 sfud_cfg.h 设备表，本驱动不变。
 */

#ifndef FLASH_SFUD_H
#define FLASH_SFUD_H

#include "../flash_dev.h"

/* ================================================================
 *  具体类型 —— 继承 flash_dev_t
 * ================================================================ */

typedef struct {
    flash_dev_t base;       /**< 基类（必须放在第一个） */
    uint8_t     sfud_idx;   /**< SFUD 设备序号（硬件绑定，见 sfud_cfg.h） */
} flash_sfud_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   创建外部 SPI NOR 设备实例（初始化 SFUD + 注册到 flash_dev_registry）
 * @param   [out] dev:     设备实例指针
 * @param   [in]  name:    设备注册名称（功能逻辑名，如 "flash0"）
 * @param   [in]  sfud_idx: SFUD 设备序号（sfud_cfg.h 中的索引）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 * @retval  ERR_HW       SFUD 初始化 / 芯片识别失败
 */
int flash_sfud_create(flash_sfud_t *dev, const char *name, uint8_t sfud_idx);

#endif /* FLASH_SFUD_H */
