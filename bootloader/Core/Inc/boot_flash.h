#ifndef BOOT_FLASH_H
#define BOOT_FLASH_H

#include <stdint.h>

/* 擦除整个 App 区（Sector 4~7） */
int  boot_flash_erase_app(void);

/* 写入 App 区；addr 为绝对地址 */
int  boot_flash_write(uint32_t addr, const uint8_t *data, uint32_t size);

/* 刷 ART cache；批量写/回读校验前调用 */
void boot_flash_flush(void);

#endif /* BOOT_FLASH_H */
