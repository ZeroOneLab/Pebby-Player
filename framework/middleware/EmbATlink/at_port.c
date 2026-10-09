/**
 * @file    at_port.c
 * @version v3.0
 * @date    2026-10-08
 * @author  ZeroOneLab
 * @website https://github.com/ZeroOneLab/EmbATlink.git
 *
 * @license MIT License
 * Copyright (c) 2026 ZeroOneLab
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "at_port.h"

#include "at_driver.h"

#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#include "bsp_system.h"
#include "bsp_uart.h"
#include "board_config.h"
#include "error_code.h"

static SemaphoreHandle_t s_at_mutex[AT_CHANNEL_MAX];

/* ==================== 初始化 ==================== */

/* 串口中断回调 —— 逐字节注入 AT 驱动接收缓冲（arg = AT 通道号） */
static void at_rx_hook(void *arg, uint8_t byte)
{
    at_recv_push((uint8_t)(uintptr_t)arg, &byte, 1);
}

/* 初始化 AT 通道硬件 */
void at_port_init(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        s_at_mutex[0] = xSemaphoreCreateRecursiveMutex();
        bsp_uart_init(BOARD_ESP8266_0_UART_IDX);
        bsp_uart_set_rx_hook(BOARD_ESP8266_0_UART_IDX, at_rx_hook,
                             (void *)(uintptr_t)channel);
        break;
    case 1:
        break;
    default:
        break;
    }
}

/* ==================== 时间 ==================== */

/* 毫秒延时 */
void at_port_delay_ms(uint32_t delay_ms)
{
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
}

/* 获取系统毫秒时间戳 */
uint32_t at_port_get_tick_ms(void)
{
    return bsp_system_get_tick_ms();
}

/* ==================== 数据收发 ==================== */

/* 通过通道发送一段数据（成功返回 0，失败返回非 0） */
int at_port_send(uint8_t channel, const void *buf, uint16_t len)
{
    int ret;

    switch (channel)
    {
    case 0:
        ret = bsp_uart_send(BOARD_ESP8266_0_UART_IDX, (const uint8_t *)buf, len, 1000);
        return (ret == ERR_OK) ? 0 : -1;
    case 1:
        return -1;
    default:
        LOG_E("[at_port] invalid channel %u", (unsigned)channel);
        return -1;
    }
}

/* ==================== 同步 ==================== */

/* 进入 AT 临界区（获取递归互斥锁） */
void at_port_lock(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        /* 通道 0 的锁由 at_port_init 创建；未初始化时直接返回，避免空指针进内核 */
        if (s_at_mutex[0] != NULL)
            xSemaphoreTakeRecursive(s_at_mutex[0], portMAX_DELAY);
        break;
    case 1:
        break;
    default:
        break;
    }
}

/* 退出 AT 临界区（释放递归互斥锁） */
void at_port_unlock(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        if (s_at_mutex[0] != NULL)
            xSemaphoreGiveRecursive(s_at_mutex[0]);
        break;
    case 1:
        break;
    default:
        break;
    }
}
