/**
 * @file    bsp_flash.h
 * @brief   BSP 层内部 Flash 接口 —— 扇区信息 + 擦/写/锁
 *
 * STM32F103 高密度（256KB）：擦除页 = 2KB，编程 = 半字（16bit）。
 * 逻辑扇区 = 32KB（16 个擦除页），供 flash_internal 按扇区擦除。
 */

#ifndef BSP_FLASH_H
#define BSP_FLASH_H

#include <stdint.h>

/* ================================================================
 *  扇区信息
 * ================================================================ */

typedef struct {
    uint32_t start_addr;    /**< 扇区起始地址 */
    uint32_t size;          /**< 扇区大小（字节） */
} bsp_flash_sector_t;

uint8_t  bsp_flash_get_sector_count(void);
const bsp_flash_sector_t *bsp_flash_get_sector_info(uint8_t index);

/* ================================================================
 *  芯片属性
 * ================================================================ */

uint32_t bsp_flash_get_base_addr(void);
uint32_t bsp_flash_get_total_size(void);
uint32_t bsp_flash_get_write_align(void);

/* ================================================================
 *  Flash 操作
 * ================================================================ */

int bsp_flash_unlock(void);
int bsp_flash_lock(void);

/**
 * @brief   擦除指定逻辑扇区（32KB）
 * @param   [in] sector_index: 扇区索引（0 ~ sector_count-1）
 * @retval  ERR_OK  成功
 * @retval  ERR_IO  擦除失败
 */
int bsp_flash_erase_sector(uint8_t sector_index);

/**
 * @brief   按半字编程（地址需 2 字节对齐）
 * @param   [in] addr: Flash 地址
 * @param   [in] data: 16 位数据
 * @retval  ERR_OK  成功
 * @retval  ERR_IO  编程失败
 */
int bsp_flash_program_halfword(uint32_t addr, uint16_t data);

/**
 * @brief   按字编程（内部拆两次半字，地址需 4 字节对齐）
 * @param   [in] addr: Flash 地址
 * @param   [in] data: 32 位数据
 * @retval  ERR_OK  成功
 * @retval  ERR_IO  编程失败
 */
int bsp_flash_program_word(uint32_t addr, uint32_t data);

#endif /* BSP_FLASH_H */
