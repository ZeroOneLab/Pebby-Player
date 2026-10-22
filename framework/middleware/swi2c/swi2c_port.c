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
#include "bsp_gpio.h"
#include "bsp_delay.h"
#include "os_svc.h"
#include "error_code.h"

void swi2c_port_delay_us(uint32_t xus)
{
    bsp_delay_us(xus);
}

/* ================================================================
 *  I2C 通道互斥锁（防止多任务同时操作同一通道的 bit-bang 时序）
 * ================================================================ */

static os_mutex_handle_t s_i2c_mutex[SWI2C_BUS_NUM];

swi2c_port_status_t swi2c_port_init(uint8_t channel)
{
    switch (channel) {
    case 0: {
        if (s_i2c_mutex[0] != NULL)
            return SWI2C_PORT_OK;

        os_mutex_handle_t mutex = os_svc_mutex_create();
        if (mutex == NULL)
            return SWI2C_PORT_ERR_NOT_READY;

        /* I2C 总线：开漏输出，空闲态为高。配置完成前不发布互斥锁。 */
        if (bsp_gpio_init(BOARD_I2C_0_GPIO_SCL_IDX) != ERR_OK ||
            bsp_gpio_init(BOARD_I2C_0_GPIO_SDA_IDX) != ERR_OK ||
            bsp_gpio_write(BOARD_I2C_0_GPIO_SCL_IDX, 1) != ERR_OK ||
            bsp_gpio_write(BOARD_I2C_0_GPIO_SDA_IDX, 1) != ERR_OK) {
            os_svc_mutex_delete(mutex);
            return SWI2C_PORT_ERR_NOT_READY;
        }

        s_i2c_mutex[0] = mutex;
        return SWI2C_PORT_OK;
    }
    default:
        return SWI2C_PORT_ERR_PARAM;
    }
}

swi2c_port_status_t swi2c_port_lock_bus(uint8_t channel, uint32_t timeout_ms)
{
    switch (channel) {
    case 0: {
        if (s_i2c_mutex[0] == NULL)
            return SWI2C_PORT_ERR_NOT_READY;

        int status = os_svc_mutex_lock(s_i2c_mutex[0], timeout_ms);
        if (status == ERR_OK)
            return SWI2C_PORT_OK;
        if (status == ERR_TIMEOUT || status == ERR_BUSY)
            return SWI2C_PORT_ERR_BUSY;
        return SWI2C_PORT_ERR_NOT_READY;
    }
    default:
        return SWI2C_PORT_ERR_PARAM;
    }
}

void swi2c_port_unlock_bus(uint8_t channel)
{
    switch (channel) {
    case 0:
        if (s_i2c_mutex[0] != NULL)
            (void)os_svc_mutex_unlock(s_i2c_mutex[0]);
        break;
    default:
        break;
    }
}

void swi2c_port_sda_set(uint8_t channel, uint8_t level)
{
    switch (channel) {
    case 0:
        (void)bsp_gpio_write(BOARD_I2C_0_GPIO_SDA_IDX, level);
        break;
    default:
        break;
    }
}

void swi2c_port_scl_set(uint8_t channel, uint8_t level)
{
    switch (channel) {
    case 0:
        (void)bsp_gpio_write(BOARD_I2C_0_GPIO_SCL_IDX, level);
        break;
    default:
        break;
    }
}

uint8_t swi2c_port_sda_get(uint8_t channel)
{
    uint8_t ret = 1;

    switch (channel) {
    case 0:
        (void)bsp_gpio_read(BOARD_I2C_0_GPIO_SDA_IDX, &ret);   /* 读取失败按释放态处理 */
        break;
    default:
        break;
    }
    return ret;
}

uint8_t swi2c_port_scl_get(uint8_t channel)
{
    uint8_t ret = 1;

    switch (channel) {
    case 0:
        (void)bsp_gpio_read(BOARD_I2C_0_GPIO_SCL_IDX, &ret);   /* 读取失败按释放态处理 */
        break;
    default:
        break;
    }
    return ret;
}

void swi2c_port_sda_set_out(uint8_t channel)
{
    switch (channel) {
    case 0:
        /* 当前 bsp_gpio 通道表配置为开漏输出，写 1 即释放；保留接口供需要切换方向的端口使用。 */
        break;
    default:
        break;
    }
}

void swi2c_port_sda_set_in(uint8_t channel)
{
    switch (channel) {
    case 0:
        /* 开漏输出下读取输入寄存器即可；保留接口供需要切换方向的端口使用。 */
        break;
    default:
        break;
    }
}

void swi2c_port_timing_begin(uint8_t channel)
{
    switch (channel) {
    case 0:
        /* 只挂起调度，不屏蔽中断；保护一个有界的 GPIO 时序片段。 */
        os_svc_sched_lock();
        break;
    default:
        break;
    }
}

void swi2c_port_timing_end(uint8_t channel)
{
    switch (channel) {
    case 0:
        os_svc_sched_unlock();
        break;
    default:
        break;
    }
}
