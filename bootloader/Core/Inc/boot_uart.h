#ifndef BOOT_UART_H
#define BOOT_UART_H

#include <stdint.h>

/* 调试串口，实例/引脚/波特率由 boot_board.h 配置；Boot 只主动发送 */
int  boot_uart_init(void);
void boot_uart_send(const uint8_t *data, uint16_t len);
void boot_puts(const char *s);
void boot_put_u32(uint32_t value);
void boot_put_hex8(uint8_t value);
void boot_put_version(uint32_t version);

#endif /* BOOT_UART_H */
