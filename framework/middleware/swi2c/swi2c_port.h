/**
 * @file    swi2c_port.h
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

#ifndef SWI2C_PORT_H
#define SWI2C_PORT_H

#include <stdint.h>
#include <stdio.h>

#include "log_svc.h"

// #define SWI2C_LOG_D(...)  printf(__VA_ARGS__)
#define SWI2C_LOG_D(...)  LOG_TAG_D("swi2c", __VA_ARGS__)
#define SWI2C_LOG_W(...)  LOG_TAG_W("swi2c", __VA_ARGS__)
#define SWI2C_LOG_E(...)  LOG_TAG_E("swi2c", __VA_ARGS__)

#define SWI2C_BUS_NUM 1 /**< 总共支持的 I2C 总线数量 */

#define SWI2C_SCAN_ENABLE  1  /**< 启动时扫描 I2C 总线设备，生产环境可置 0 */

/**
 * @brief   软件 I2C 端口初始化
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_init(uint8_t channel);

/**
 * @brief   软件 I2C 微秒级延时
 * @param   [in] xus:  延时时间 (us)
 * @retval  无
 */
void swi2c_port_delay_us(uint32_t xus);

/**
 * @brief   获取系统毫秒时间戳
 * @param   无
 * @retval  当前系统时间 (ms)
 */
uint32_t swi2c_port_tick_get(void);

/**
 * @brief   设置 I2C SDA 引脚电平
 * @param   [in] channel:  I2C 通道号
 * @param   [in] level:    1 = 高电平，0 = 低电平
 * @retval  无
 */
void swi2c_port_sda_set(uint8_t channel, uint8_t level);

/**
 * @brief   设置 I2C SCL 引脚电平
 * @param   [in] channel:  I2C 通道号
 * @param   [in] level:    1 = 高电平，0 = 低电平
 * @retval  无
 */
void swi2c_port_scl_set(uint8_t channel, uint8_t level);

/**
 * @brief   读取 I2C SDA 引脚电平
 * @param   [in] channel:  I2C 通道号
 * @retval  1 = 高电平，0 = 低电平
 */
uint8_t swi2c_port_sda_get(uint8_t channel);

/**
 * @brief   设置 I2C SDA 引脚为输出模式
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_sda_set_out(uint8_t channel);

/**
 * @brief   设置 I2C SDA 引脚为输入模式
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_sda_set_in(uint8_t channel);

/**
 * @brief   进入 I2C 临界区
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_enter_critical(uint8_t channel);

/**
 * @brief   退出 I2C 临界区
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_exit_critical(uint8_t channel);

#endif
