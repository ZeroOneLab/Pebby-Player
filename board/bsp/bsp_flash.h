/**
 * @file    bsp_flash.h
 * @brief   BSP 层内部 Flash 接口 —— STM32F401RE 扇区信息 + 擦/写/锁
 *
 * F401RE 内部 Flash 512KB，扇区大小不一致：
 *   Sector 0~3 = 16KB，Sector 4 = 64KB，Sector 5~7 = 128KB。
 * 本层只暴露“物理扇区”语义，按扇区擦除；编程支持字节/半字/字。
 *
 * 注意：F4 的 ART data cache 不会在 HAL_FLASH_Program() 后自动失效，
 *       批量编程结束后调用 bsp_flash_flush_cache() 再回读。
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
