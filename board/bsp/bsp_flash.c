/**
 * @file    bsp_flash.c
 * @brief   BSP 层内部 Flash 实现（STM32F103 高密度 / 标准外设库）
 *
 * F103RC（256KB）：擦除页 = 2KB，编程 = 半字（16bit）。
 * 逻辑扇区 = 32KB（16 个擦除页），供 flash_internal 按扇区擦除。
 */

#include "bsp_flash.h"

#include "stm32f10x.h"
#include "stm32f10x_flash.h"
#include "error_code.h"
#include "common.h"

/* ================================================================
 *  扇区表 —— 8 × 32KB（逻辑扇区，供按扇区擦除）
 * ================================================================ */

#define FLASH_PAGE_SIZE   (2u * 1024u)  /**< 高密度 F103 擦除页（2KB） */

static const bsp_flash_sector_t s_sectors[] = {
    { 0x08000000u, 32u * 1024u },
    { 0x08008000u, 32u * 1024u },
    { 0x08010000u, 32u * 1024u },
    { 0x08018000u, 32u * 1024u },
    { 0x08020000u, 32u * 1024u },
    { 0x08028000u, 32u * 1024u },
    { 0x08030000u, 32u * 1024u },
    { 0x08038000u, 32u * 1024u },
};

/* ================================================================
 *  扇区信息
 * ================================================================ */

uint8_t bsp_flash_get_sector_count(void)
{
    return (uint8_t)ARRAY_SIZE(s_sectors);
}

const bsp_flash_sector_t *bsp_flash_get_sector_info(uint8_t index)
{
    if (index >= ARRAY_SIZE(s_sectors)) return NULL;
    return &s_sectors[index];
}

/* ================================================================
 *  芯片属性
 * ================================================================ */

uint32_t bsp_flash_get_base_addr(void)
{
    return s_sectors[0].start_addr;
}

uint32_t bsp_flash_get_total_size(void)
{
    uint32_t total = 0;
    for (uint8_t i = 0; i < ARRAY_SIZE(s_sectors); i++) {
        total += s_sectors[i].size;
    }
    return total;
}

uint32_t bsp_flash_get_write_align(void)
{
    return 2u;  /* F103 Flash 半字对齐 */
}

/* ================================================================
 *  Flash 操作
 * ================================================================ */

int bsp_flash_unlock(void)
{
    FLASH_Unlock();
    return ERR_OK;
}

int bsp_flash_lock(void)
{
    FLASH_Lock();
    return ERR_OK;
}

int bsp_flash_erase_sector(uint8_t sector_index)
{
    const bsp_flash_sector_t *s;
    uint32_t page;

    if (sector_index >= ARRAY_SIZE(s_sectors)) return ERR_PARAM;

    s = &s_sectors[sector_index];

    /* 逻辑扇区 32KB = 16 个 2KB 擦除页 */
    for (page = 0; page < s->size; page += FLASH_PAGE_SIZE) {
        FLASH_ErasePage(s->start_addr + page);
        if (FLASH_GetStatus() != FLASH_COMPLETE) return ERR_IO;
    }

    return ERR_OK;
}

int bsp_flash_program_halfword(uint32_t addr, uint16_t data)
{
    if (addr & 0x1u) return ERR_PARAM;

    FLASH_ProgramHalfWord(addr, data);
    return (FLASH_GetStatus() == FLASH_COMPLETE) ? ERR_OK : ERR_IO;
}

int bsp_flash_program_word(uint32_t addr, uint32_t data)
{
    if (addr & 0x3u) return ERR_PARAM;

    if (bsp_flash_program_halfword(addr, (uint16_t)(data & 0xFFFFu)) != ERR_OK)
        return ERR_IO;
    return bsp_flash_program_halfword(addr + 2u, (uint16_t)(data >> 16));
}
