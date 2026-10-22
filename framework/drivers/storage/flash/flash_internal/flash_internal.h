/**
 * @file    flash_internal.h
 * @brief   内部 Flash 设备驱动（按区域裁剪）
 *
 * 设备只暴露一个连续区域，ops 地址均为区域偏移。
 * 区域必须从一个物理扇区起始，长度必须是若干个完整扇区，避免误擦区域外内容。
 * 区域起址与长度由调用方传入，本驱动不决定分区策略。
 */

#ifndef FLASH_INTERNAL_H
#define FLASH_INTERNAL_H

#include "../flash_dev.h"

/* ================================================================
 *  具体类型 —— 继承 flash_dev_t
 * ================================================================ */

typedef struct {
    flash_dev_t base;           /**< 基类（必须放在第一个） */
    uint32_t    base_addr;      /**< 区域绝对起始地址 */
    uint32_t    size;           /**< 区域大小（字节） */
    uint8_t     sector_start;   /**< 起始物理扇区号 */
    uint8_t     sector_count;   /**< 覆盖的物理扇区数 */
} flash_internal_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   创建内部 Flash 区域设备实例
 * @param   [out] dev:       设备实例指针
 * @param   [in]  name:      设备注册名称（如 "flash0"）
 * @param   [in]  base_addr: 区域绝对起始地址（必须扇区对齐）
 * @param   [in]  size:      区域大小（必须是完整扇区之和）
 * @retval  0: 成功
 * @note    只允许访问本区域；擦除/读写都做区域边界检查。
 */
int flash_internal_create_region(flash_internal_t *dev, const char *name,
                                 uint32_t base_addr, uint32_t size);

#endif /* FLASH_INTERNAL_H */
