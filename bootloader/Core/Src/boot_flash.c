/**
 * @file    boot_flash.c
 * @brief   Bootloader 对 App 区的擦除/编程（F401 HAL）
 */

#include "boot_flash.h"

#include "boot_board.h"

#define FLASH_ERROR_FLAGS (FLASH_FLAG_EOP   | FLASH_FLAG_OPERR | \
                           FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | \
                           FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR)

int boot_flash_erase_app(void)
{
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t sector_error = 0xFFFFFFFFu;
    HAL_StatusTypeDef status;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_ERROR_FLAGS);

    erase.TypeErase    = FLASH_TYPEERASE_SECTORS;
    erase.VoltageRange = BOOT_APP_FLASH_VOLTAGE_RANGE;
    erase.Sector       = BOOT_APP_FLASH_FIRST_SECTOR;
    erase.NbSectors    = BOOT_APP_FLASH_SECTOR_COUNT;

    status = HAL_FLASHEx_Erase(&erase, &sector_error);
    HAL_FLASH_Lock();
    FLASH_FlushCaches();

    if (status != HAL_OK || sector_error != 0xFFFFFFFFu) return -1;
    return 0;
}

int boot_flash_write(uint32_t addr, const uint8_t *data, uint32_t size)
{
    uint32_t pos = 0;
    HAL_StatusTypeDef status = HAL_OK;

    if (size == 0u) return 0;
    if (!data || addr < BOOT_APP_START || addr >= BOOT_APP_START + BOOT_APP_SIZE ||
        size > BOOT_APP_START + BOOT_APP_SIZE - addr) return -1;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_ERROR_FLAGS);

    while (pos < size) {
        uint32_t byte_addr = addr + pos;
        uint32_t remaining = size - pos;

        if ((byte_addr & 0x3u) == 0u && remaining >= 4u) {
            uint32_t word = ((uint32_t)data[pos + 0])
                          | ((uint32_t)data[pos + 1] << 8)
                          | ((uint32_t)data[pos + 2] << 16)
                          | ((uint32_t)data[pos + 3] << 24);
            status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, byte_addr, word);
            pos += 4u;
        } else if ((byte_addr & 0x1u) == 0u && remaining >= 2u) {
            uint16_t half = (uint16_t)((uint16_t)data[pos]
                          | ((uint16_t)data[pos + 1] << 8));
            status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, byte_addr, half);
            pos += 2u;
        } else {
            status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, byte_addr, data[pos]);
            pos += 1u;
        }

        if (status != HAL_OK) break;
    }

    HAL_FLASH_Lock();
    FLASH_FlushCaches();

    return (status == HAL_OK) ? 0 : -1;
}

void boot_flash_flush(void)
{
    FLASH_FlushCaches();
}
