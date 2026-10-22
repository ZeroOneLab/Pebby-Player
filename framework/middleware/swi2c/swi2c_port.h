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
#include <stddef.h>

#include "log_svc.h"

#define SWI2C_LOG_D(...)  LOG_TAG_D("swi2c", __VA_ARGS__)
#define SWI2C_LOG_W(...)  LOG_TAG_W("swi2c", __VA_ARGS__)
#define SWI2C_LOG_E(...)  LOG_TAG_E("swi2c", __VA_ARGS__)

/* 本 port 实现的通道数；新增通道时同步每个 switch 的 case 和 board_config 引脚。 */
#define SWI2C_BUS_NUM 1

#ifndef SWI2C_SCAN_ENABLE
#define SWI2C_SCAN_ENABLE  1  /**< 启动时扫描 I2C 总线设备，生产环境可置 0 */
#endif

/** 端口状态，由 core 转换为 SWI2C 状态码。 */
typedef enum {
    SWI2C_PORT_OK = 0,
    SWI2C_PORT_ERR_PARAM,
    SWI2C_PORT_ERR_BUSY,
    SWI2C_PORT_ERR_NOT_READY,
} swi2c_port_status_t;

/**
 * @brief   软件 I2C 端口初始化（任务启动阶段调用，可重试）
 * @param   [in] channel:  I2C 通道号
 * @retval  SWI2C_PORT_OK: 成功；其他值: 参数无效或端口未就绪
 */
swi2c_port_status_t swi2c_port_init(uint8_t channel);

/**
 * @brief   获取整笔事务的总线互斥锁
 * @param   [in] channel:     I2C 通道号
 * @param   [in] timeout_ms:  等待毫秒数，0 为不等待，UINT32_MAX 为永久等待
 * @retval  SWI2C_PORT_OK: 已持锁；其他值: 不得开始 GPIO 交易或调用 unlock
 * @note    仅供任务上下文调用。
 */
swi2c_port_status_t swi2c_port_lock_bus(uint8_t channel, uint32_t timeout_ms);

/** @brief 释放已成功获取的总线互斥锁（调度器必须已恢复）。 */
void swi2c_port_unlock_bus(uint8_t channel);

/**
 * @brief   软件 I2C 微秒级延时
 * @param   [in] xus:  延时时间 (us)
 * @retval  无
 */
void swi2c_port_delay_us(uint32_t xus);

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
 * @brief   读取 I2C SCL 引脚电平
 * @param   [in] channel:  I2C 通道号
 * @retval  1 = 高电平，0 = 低电平
 * @note    用于标准 ACK 阶段的 clock stretching 等待。
 */
uint8_t swi2c_port_scl_get(uint8_t channel);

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
 * @brief   进入时序保护：挂起调度，保护一个有界的 GPIO 时序片段
 * @param   [in] channel:  已持有事务互斥锁的 I2C 通道号
 * @retval  无
 * @note    不屏蔽中断，只阻止任务切换；区间内禁止日志和阻塞等待。
 */
void swi2c_port_timing_begin(uint8_t channel);

/**
 * @brief   退出时序保护，事务互斥锁仍保持
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_port_timing_end(uint8_t channel);

#endif
