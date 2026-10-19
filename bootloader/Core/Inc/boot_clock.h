#ifndef BOOT_CLOCK_H
#define BOOT_CLOCK_H

/**
 * @brief   配置 Bootloader 系统时钟
 * @retval  0 成功；-1 失败
 * @note    HSE 8MHz -> SYSCLK 84MHz，PLLQ=7 -> 48MHz（SDIO/USB）
 */
int boot_clock_init(void);

#endif /* BOOT_CLOCK_H */
