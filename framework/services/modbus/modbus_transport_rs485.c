/**
 * @file    modbus_transport_rs485.c
 * @brief   Modbus 传输适配 —— RS-485 半双工（唯一硬件适配点）
 *
 * 换总线 / 换引脚 / 换 DE 极性 / 换板 → 只改本文件。
 */

#include "modbus_transport.h"

#include "board_config.h"
#include "bsp_uart.h"
#include "bsp_gpio.h"

/* 链路初始化：UART 通道 + DE/RE 引脚，默认置于接收态 */
int modbus_transport_init(void)
{
    if (bsp_uart_init(BOARD_RS485_0_UART_IDX) != ERR_OK ||
        bsp_gpio_init(BOARD_RS485_0_GPIO_DE_IDX) != ERR_OK) {
        return ERR_HW;
    }

    bsp_gpio_write(BOARD_RS485_0_GPIO_DE_IDX, 0);   /* 低=接收 */
    return ERR_OK;
}

/* 链路速率：读 UART 通道表（波特率硬编码于 bsp 通道表） */
uint32_t modbus_transport_baud(void)
{
    uint32_t baud = 0u;

    (void)bsp_uart_get_baud(BOARD_RS485_0_UART_IDX, &baud);
    return baud;
}

/* 发送：拉高 DE 发送、发完拉低回接收态；返回发送字节数，负值表示传输错误 */
int32_t modbus_transport_write(const uint8_t *buf, uint16_t count, int32_t timeout_ms)
{
    bsp_gpio_write(BOARD_RS485_0_GPIO_DE_IDX, 1);   /* 高=发送（RE/DE 短接） */

    int ret = bsp_uart_send(BOARD_RS485_0_UART_IDX, buf, count, (uint32_t)timeout_ms);

    bsp_gpio_write(BOARD_RS485_0_GPIO_DE_IDX, 0);   /* 低=接收 */
    return (ret == ERR_OK) ? (int32_t)count : ERR_IO;
}

/* 接收：收齐 count 字节；timeout_ms<=0 按“不等待”处理（清空线路残帧） */
int32_t modbus_transport_read(uint8_t *buf, uint16_t count, int32_t timeout_ms)
{
    uint32_t wait_ms = (timeout_ms > 0) ? (uint32_t)timeout_ms : 0U;

    int ret = bsp_uart_recv(BOARD_RS485_0_UART_IDX, buf, count, wait_ms);
    if (ret == ERR_OK) return (int32_t)count;
    if (ret == ERR_PARAM) return ERR_IO;   /* 通道无效 / 空指针：按传输错误上报 */
    return 0;                              /* 无响应：按超时上报 */
}
