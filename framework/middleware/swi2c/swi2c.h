/**
 * @file    swi2c.h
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

#ifndef SWI2C_H
#define SWI2C_H

#include "swi2c_port.h"
#include <stdint.h>

/** SWI2C 状态码 */
typedef enum {
    SWI2C_OK           =  0,   /**< 操作成功                */
    SWI2C_ERR_NACK     = -1,   /**< 从机未应答 (NACK/超时)   */
    SWI2C_ERR_PARAM    = -2,   /**< 参数非法 (channel 越界/指针为空) */
} swi2c_status_t;

/**
 * @brief   初始化软件 I2C
 * @param   无
 * @retval  无
 */
void swi2c_init(void);

/**
 * @brief   设置 I2C 延时时间
 * @param   [in] channel:  I2C 通道号
 * @param   [in] xus:      延时时间 (单位: us)
 * @retval  无
 */
void swi2c_set_delay_time(uint8_t channel, uint32_t xus);

/**
 * @brief   设置 I2C 速率
 * @param   [in] channel:    I2C 通道号
 * @param   [in] speed_khz:  I2C 速率 (单位: kHz，常用 100/400)
 * @retval  无
 * @note    内部自动换算为延时值：400kHz → 1µs，100kHz → 5µs
 */
void swi2c_set_speed(uint8_t channel, uint32_t speed_khz);

/**
 * @brief   产生 I2C 起始信号
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_start(uint8_t channel);

/**
 * @brief   产生 I2C 停止信号
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_stop(uint8_t channel);

/**
 * @brief   等待从机应答信号
 * @param   [in] channel:  I2C 通道号
 * @param   [in] timeout:  超时时间 (ms)
 * @retval  SWI2C_OK:        收到 ACK
 * @retval  SWI2C_ERR_NACK:  超时未收到 ACK
 */
swi2c_status_t swi2c_wait_ack(uint8_t channel, uint32_t timeout);

/**
 * @brief   发送 ACK 应答
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_ack(uint8_t channel);

/**
 * @brief   发送 NACK 不应答
 * @param   [in] channel:  I2C 通道号
 * @retval  无
 */
void swi2c_nack(uint8_t channel);

/**
 * @brief   I2C 发送一个字节
 * @param   [in] channel:  I2C 通道号
 * @param   [in] data:     要发送的数据
 * @retval  无
 */
void swi2c_send_byte(uint8_t channel, const uint8_t data);

/**
 * @brief   I2C 读取一个字节
 * @param   [in] channel:  I2C 通道号
 * @param   [in] ack:      1 = 主机发送 ACK，0 = 主机发送 NACK
 * @retval  接收到的数据
 */
uint8_t swi2c_read_byte(uint8_t channel, uint8_t ack);

/**
 * @brief   检查从设备地址是否可达
 * @param   [in] channel:     I2C 通道号
 * @param   [in] slave_addr:  从设备 7 位地址
 * @param   [in] timeout:     超时时间 (ms)
 * @retval  SWI2C_OK:        设备应答正常
 * @retval  SWI2C_ERR_NACK:  设备无应答
 * @retval  SWI2C_ERR_PARAM: 参数非法
 */
swi2c_status_t swi2c_check_address(uint8_t channel, uint8_t slave_addr, uint32_t timeout);

/**
 * @brief   I2C 总线扫描（探测 0x03~0x77 范围内的设备）
 * @param   [in] channel:  I2C 通道号
 * @param   [in] timeout:  单地址超时时间 (ms)
 * @retval  无
 * @note    仅打印发现的设备地址（Warning 级别），不打印未应答的地址。
 *          需先调用 swi2c_set_speed() 设置合适速率。
 */
void swi2c_scan(uint8_t channel, uint32_t timeout);

/**
 * @brief   软件 I2C 连续写数据
 * @param   [in] channel:     I2C 通道号
 * @param   [in] slave_addr:  从设备 7 位地址
 * @param   [in] reg_address: 寄存器地址
 * @param   [in] data:        发送数据缓冲区
 * @param   [in] len:         数据长度 (字节)
 * @param   [in] timeout:     超时时间 (ms)
 * @retval  SWI2C_OK:        写入成功
 * @retval  SWI2C_ERR_PARAM: 参数非法
 * @retval  SWI2C_ERR_NACK:  从机无应答
 */
swi2c_status_t swi2c_write_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, const uint8_t *data, uint16_t len, uint32_t timeout);

/**
 * @brief   直接写 N 字节序列（无寄存器地址阶段）
 * @param   [in] channel:     I2C 通道号
 * @param   [in] slave_addr:  从设备 7 位地址
 * @param   [in] data:        发送数据缓冲区
 * @param   [in] len:         数据长度 (字节)
 * @param   [in] timeout:     超时时间 (ms)
 * @retval  SWI2C_OK:        写入成功
 * @retval  SWI2C_ERR_PARAM: 参数非法
 * @retval  SWI2C_ERR_NACK:  从机无应答
 */
swi2c_status_t swi2c_write_seq(uint8_t channel, uint8_t slave_addr, const uint8_t *data, uint16_t len, uint32_t timeout);

/**
 * @brief   软件 I2C 连续读数据
 * @param   [in]  channel:     I2C 通道号
 * @param   [in]  slave_addr:  从设备 7 位地址
 * @param   [in]  reg_address: 寄存器地址
 * @param   [out] data:        接收数据缓冲区
 * @param   [in]  len:         数据长度 (字节)
 * @param   [in]  timeout:     超时时间 (ms)
 * @retval  SWI2C_OK:        读取成功
 * @retval  SWI2C_ERR_PARAM: 参数非法
 * @retval  SWI2C_ERR_NACK:  从机无应答
 */
swi2c_status_t swi2c_read_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, uint8_t *data, uint16_t len, uint32_t timeout);

/**
 * @brief   直接读 N 字节序列（无寄存器地址阶段）
 * @param   [in]  channel:     I2C 通道号
 * @param   [in]  slave_addr:  从设备 7 位地址
 * @param   [out] data:        接收数据缓冲区
 * @param   [in]  len:         数据长度 (字节)
 * @param   [in]  timeout:     超时时间 (ms)
 * @retval  SWI2C_OK:        读取成功
 * @retval  SWI2C_ERR_PARAM: 参数非法
 * @retval  SWI2C_ERR_NACK:  从机无应答
 */
swi2c_status_t swi2c_read_seq(uint8_t channel, uint8_t slave_addr, uint8_t *data, uint16_t len, uint32_t timeout);

#endif
