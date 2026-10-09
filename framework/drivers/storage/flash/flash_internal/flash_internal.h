/**
 * @file    flash_internal.h
 * @brief   内部 Flash 设备驱动
 */

#ifndef FLASH_INTERNAL_H
#define FLASH_INTERNAL_H

#include "../flash_dev.h"

/* ================================================================
 *  具体类型 —— 继承 flash_dev_t
 * ================================================================ */

typedef struct {
    flash_dev_t base;       /**< 基类（必须放在第一个） */
} flash_internal_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   创建内部 Flash 设备实例
 * @param   [out] dev:  设备实例指针
 * @param   [in]  name: 设备注册名称（功能逻辑名，如 "flash0"）
 * @retval  0: 成功
 * @note    填充基类字段（name/ops/info），并调用 init 解锁 Flash 控制器。
 */
int flash_internal_create(flash_internal_t *dev, const char *name);

#endif /* FLASH_INTERNAL_H */
