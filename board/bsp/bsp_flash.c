/**
 * @file    bsp_flash.c
 * @brief   BSP 层内部 Flash 实现（STM32F401RE / HAL）
 *
 * 物理扇区：
 *   Sector 0~3 = 16KB，Sector 4 = 64KB，Sector 5~7 = 128KB。
 * 编程支持字节/半字/字；擦除按物理扇区。
 *
 * F4 的 ART data cache 在 HAL_FLASH_Program() 后不会自动失效：
 * 批量编程结束必须调用 bsp_flash_flush_cache()，否则回读可能拿到旧数据。
 */

#include "bsp_flash.h"

#include <stddef.h>

#include "stm32f4xx_hal.h"
#include "error_code.h"
#include "board_config.h"
#include "common.h"

#define FLASH_SECTOR_COUNT  8u

static const bsp_flash_sector_t s_sectors[FLASH_SECTOR_COUNT] = {
    { 0x08000000u, 16u * 1024u },   /* Sector 0 */
    { 0x08004000u, 16u * 1024u },   /* Sector 1 */
    { 0x08008000u, 16u * 1024u },   /* Sector 2 */
    { 0x0800C000u, 16u * 1024u },   /* Sector 3 */
    { 0x08010000u, 64u * 1024u },   /* Sector 4 */
    { 0x08020000u, 128u * 1024u },  /* Sector 5 */
    { 0x08040000u, 128u * 1024u },  /* Sector 6 */
    { 0x08060000u, 128u * 1024u },  /* Sector 7 */
};

#define FLASH_ERROR_FLAGS (FLASH_FLAG_EOP   | FLASH_FLAG_OPERR | \
                           FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | \
                           FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR)

/* ================================================================
 *  扇区 / 芯片属性
 * ================================================================ */

uint8_t bsp_flash_get_sector_count(void)
{
    return (uint8_t)FLASH_SECTOR_COUNT;
}

const bsp_flash_sector_t *bsp_flash_get_sector_info(uint8_t index)
{
    if (index >= FLASH_SECTOR_COUNT) return NULL;
    return &s_sectors[index];
}

uint32_t bsp_flash_get_base_addr(void)
{
    return s_sectors[0].start_addr;
}

uint32_t bsp_flash_get_total_size(void)
{
    return BOARD_CHIP_FLASH_TOTAL_SIZE;
}

uint32_t bsp_flash_get_write_align(void)
{
    return BOARD_CHIP_FLASH_WRITE_GRAN / 8u;
}

/* ================================================================
 *  锁
 * ================================================================ */

int bsp_flash_unlock(void)
{
    HAL_FLASH_Unlock();
    return ERR_OK;
}

int bsp_flash_lock(void)
{
    HAL_FLASH_Lock();
    return ERR_OK;
}

/* ================================================================
 *  擦除
 * ================================================================ */

int bsp_flash_erase_sector(uint8_t sector_index)
{
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t sector_error = 0xFFFFFFFFu;
    HAL_StatusTypeDef status;

    if (sector_index >= FLASH_SECTOR_COUNT) return ERR_PARAM;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_ERROR_FLAGS);

    erase.TypeErase    = FLASH_TYPEERASE_SECTORS;
    erase.VoltageRange = FLASH_VOLTAGE_RANGE_3;   /* 2.7V ~ 3.6V */
    erase.Sector       = sector_index;            /* FLASH_SECTOR_0..7 */
    erase.NbSectors    = 1u;

    status = HAL_FLASHEx_Erase(&erase, &sector_error);
    HAL_FLASH_Lock();

    /* HAL_FLASHEx_Erase 内部会 flush cache，这里再刷一次作为契约保证 */
    bsp_flash_flush_cache();

    if (status != HAL_OK || sector_error != 0xFFFFFFFFu) return ERR_IO;
    return ERR_OK;
}

/* ================================================================
 *  编程
 * ================================================================ */

static int flash_program(uint32_t type, uint32_t addr, uint64_t data)
{
    HAL_StatusTypeDef status;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_ERROR_FLAGS);
    status = HAL_FLASH_Program(type, addr, data);
    HAL_FLASH_Lock();

    return (status == HAL_OK) ? ERR_OK : ERR_IO;
}

int bsp_flash_program_byte(uint32_t addr, uint8_t data)
{
    return flash_program(FLASH_TYPEPROGRAM_BYTE, addr, (uint64_t)data);
}

int bsp_flash_program_halfword(uint32_t addr, uint16_t data)
{
    if (addr & 0x1u) return ERR_PARAM;
    return flash_program(FLASH_TYPEPROGRAM_HALFWORD, addr, (uint64_t)data);
}

int bsp_flash_program_word(uint32_t addr, uint32_t data)
{
    if (addr & 0x3u) return ERR_PARAM;
    return flash_program(FLASH_TYPEPROGRAM_WORD, addr, (uint64_t)data);
}

/* ================================================================
 *  Cache
 * ================================================================ */

void bsp_flash_flush_cache(void)
{
    FLASH_FlushCaches();
}
