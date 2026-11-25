#ifndef BOOT_OLED_H
#define BOOT_OLED_H

#include <stdint.h>

/* SSD1306 128x64，4 线 SPI（GPIO 模拟） */
int  boot_oled_init(void);
void boot_oled_clear(void);
void boot_oled_str(uint8_t x, uint8_t page, const char *s);
void boot_oled_msg(const char *line1, const char *line2);
void boot_oled_versions(uint32_t current, uint32_t next);
void boot_oled_stage(const char *stage);
void boot_oled_progress(uint8_t percent);

#endif /* BOOT_OLED_H */
