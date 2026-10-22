/**
 * @file    bsp_flash.h
 * @brief   BSP 层内部 Flash 接口 —— 物理扇区查询、擦除、编程与锁控制
 *
 * 按物理扇区擦除，扇区起始地址与大小通过查询接口获取。
 * 批量编程后须刷新数据缓存再回读。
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
 * @brief   擦除指定物理扇区
 * @param   [in] sector_index: 0 ~ sector_count-1
 * @retval  ERR_OK  成功
 * @retval  ERR_IO  擦除失败
 */
int bsp_flash_erase_sector(uint8_t sector_index);

/**
 * @brief   按字节编程（地址任意）
 * @param   [in] addr: Flash 绝对地址
 * @param   [in] data: 8 位数据
 * @retval  ERR_OK  成功
 * @retval  ERR_IO  编程失败
 */
int bsp_flash_program_byte(uint32_t addr, uint8_t data);

/**
 * @brief   按半字编程（地址需 2 字节对齐）
 */
int bsp_flash_program_halfword(uint32_t addr, uint16_t data);

/**
 * @brief   按字编程（地址需 4 字节对齐）
 */
int bsp_flash_program_word(uint32_t addr, uint32_t data);

/**
 * @brief   刷新 ART instruction/data cache
 * @note    批量编程结束后、回读校验前必须调用。
 */
void bsp_flash_flush_cache(void);

#endif /* BSP_FLASH_H */
