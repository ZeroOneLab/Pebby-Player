/**
 * @file    swi2c_port.c
 * @version v1.0
 * @date    2026-02-28
 * @author  ZeroOneLab
 * @website https://github.com/ZeroOneLab/SWI2C.git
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

#include "swi2c_port.h"

#include "board_config.h"
#include "bsp_system.h"
#include "bsp_gpio.h"
#include "bsp_delay.h"
#include "os_svc.h"

void swi2c_port_delay_us(uint32_t xus)
{
    bsp_delay_us(xus);
}

uint32_t swi2c_port_tick_get(void)
{
    return bsp_system_get_tick_ms();
}

/* ================================================================
 *  I2C 通道互斥锁（防止多任务同时操作同一通道的 bit-bang 时序）
 * ================================================================ */

static os_mutex_handle_t s_i2c_mutex[SWI2C_BUS_NUM];

void swi2c_port_init(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        /* I2C 总线：开漏输出，空闲态为高 */
        bsp_gpio_init(BOARD_I2C_0_GPIO_SCL_IDX);
        bsp_gpio_init(BOARD_I2C_0_GPIO_SDA_IDX);
        bsp_gpio_write(BOARD_I2C_0_GPIO_SCL_IDX, 1);
        bsp_gpio_write(BOARD_I2C_0_GPIO_SDA_IDX, 1);
        s_i2c_mutex[0] = os_svc_mutex_create();
        break;
    case 1:
        break;
    default:
        break;
    }
}

void swi2c_port_sda_set(uint8_t channel, uint8_t level)
{
    switch (channel)
    {
    case 0:
        bsp_gpio_write(BOARD_I2C_0_GPIO_SDA_IDX, level);
        break;
    case 1:
        break;
    default:
        break;
    }
}

void swi2c_port_scl_set(uint8_t channel, uint8_t level)
{
    switch (channel)
    {
    case 0:
        bsp_gpio_write(BOARD_I2C_0_GPIO_SCL_IDX, level);
        break;
    case 1:
        break;
    default:
        break;
    }
}

uint8_t swi2c_port_sda_get(uint8_t channel)
{
    uint8_t ret = 0;
    switch (channel)
    {
    case 0:
        (void)bsp_gpio_read(BOARD_I2C_0_GPIO_SDA_IDX, &ret);   /* 读取失败保持 0 */
        break;
    case 1:
        break;
    default:
        break;
    }
    return ret;
}

void swi2c_port_sda_set_out(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        break;
    case 1:
        break;
    default:
        break;
    }
}

void swi2c_port_sda_set_in(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        break;
    case 1:
        break;
    default:
        break;
    }
}

void swi2c_port_enter_critical(uint8_t channel)
{
    switch (channel)
    {
    case 0:
        os_svc_mutex_lock(s_i2c_mutex[0], OS_WAIT_FOREVER);
        break;
    case 1:
        break;
    default:
        break;
    }

    /* 挂起调度器：bit-bang 时序期间禁止任务切换，防止 SCL/SDA 波形被抢占破坏 */
    os_svc_sched_lock();
}

void swi2c_port_exit_critical(uint8_t channel)
{
    /* 恢复调度器：允许其他任务运行 */
    os_svc_sched_unlock();

    switch (channel)
    {
    case 0:
        os_svc_mutex_unlock(s_i2c_mutex[0]);
        break;
    case 1:
        break;
    default:
        break;
    }
}
