/**
 * @file    boot_uart.c
 * @brief   Bootloader 调试串口（实例/引脚/波特率由 boot_board.h 配置）
 */

#include "boot_uart.h"

#include <string.h>

#include "boot_board.h"
#include "fw_meta.h"

static UART_HandleTypeDef s_uart;
static uint8_t s_ready;

int boot_uart_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    BOOT_UART_GPIO_CLK_ENABLE();
    BOOT_UART_CLK_ENABLE();

    gpio.Pin       = BOOT_UART_TX_PIN | BOOT_UART_RX_PIN;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = BOOT_UART_GPIO_AF;
    HAL_GPIO_Init(BOOT_UART_GPIO_PORT, &gpio);

    s_uart.Instance          = BOOT_UART_INSTANCE;
    s_uart.Init.BaudRate     = BOOT_UART_BAUD;
    s_uart.Init.WordLength   = UART_WORDLENGTH_8B;
    s_uart.Init.StopBits     = UART_STOPBITS_1;
    s_uart.Init.Parity       = UART_PARITY_NONE;
    s_uart.Init.Mode         = UART_MODE_TX_RX;
    s_uart.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    s_uart.Init.OverSampling = UART_OVERSAMPLING_16;

    if (HAL_UART_Init(&s_uart) != HAL_OK) return -1;

    s_ready = 1u;
    return 0;
}

void boot_uart_send(const uint8_t *data, uint16_t len)
{
    if (!s_ready || !data || len == 0u) return;
    (void)HAL_UART_Transmit(&s_uart, (uint8_t *)data, len, 1000u);
}

void boot_puts(const char *s)
{
    if (!s) return;
    boot_uart_send((const uint8_t *)s, (uint16_t)strlen(s));
}

void boot_put_u32(uint32_t value)
{
    char buf[11];
    uint32_t i = sizeof(buf) - 1u;

    buf[i] = '\0';
    do {
        buf[--i] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value && i);

    boot_puts(&buf[i]);
}

void boot_put_hex8(uint8_t value)
{
    static const char hex[] = "0123456789ABCDEF";
    char buf[5];

    buf[0] = '0';
    buf[1] = 'x';
    buf[2] = hex[(value >> 4) & 0x0Fu];
    buf[3] = hex[value & 0x0Fu];
    buf[4] = '\0';
    boot_puts(buf);
}

void boot_put_version(uint32_t version)
{
    boot_put_u32(FW_VERSION_MAJOR(version));
    boot_puts(".");
    boot_put_u32(FW_VERSION_MINOR(version));
    boot_puts(".");
    boot_put_u32(FW_VERSION_PATCH(version));
}
