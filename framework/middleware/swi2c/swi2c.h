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
    SWI2C_ERR_NACK     = -1,   /**< 第 9 位采样为 NACK，或 ACK 等待超时 */
    SWI2C_ERR_PARAM    = -2,   /**< 参数非法 (channel 越界/指针为空) */
    SWI2C_ERR_BUSY     = -3,   /**< 等待总线互斥锁失败或超时 */
    SWI2C_ERR_NOT_READY = -4,  /**< 端口或互斥锁未就绪 */
} swi2c_status_t;

/** ACK 阶段等待 SCL 实际变高的上限（µs）。 */
#define SWI2C_STRETCH_TIMEOUT_US  10000u

/**
 * 事务 API 的 timeout 仅限制获取总线互斥锁的等待，不是整笔事务期限；
 * 0 为不等待，UINT32_MAX 为永久等待。
 * 仅 ACK 阶段等待 SCL 实际变高，并有独立的 µs 级上限；数据位等阶段不等待，
 * 不提供完整的 clock stretching 支持。
 * 超时按 NACK 返回。事务全程持有总线互斥锁；调度锁覆盖单个 GPIO 时序片段，
 * ACK 阶段的 SCL 等待也包含在内，等待期间其他任务不能切换。
 * 字节间允许任务切换，SCL 低电平可能被延长，实际器件兼容性需板测确认。
 * 直接调用 START/STOP、字节及 ACK 原语时，调用者须先获取总线互斥锁，
 * 并保证 channel 有效；这些原语不负责初始化或获取互斥锁。
 */

/**
 * @brief   初始化软件 I2C（任务启动阶段调用）
 * @param   无
 * @retval  SWI2C_OK: 全部端口就绪；其他值: 首个端口初始化错误
 */
swi2c_status_t swi2c_init(void);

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
 * @brief   等待并采样从机应答（标准 ACK 阶段）
 * @param   [in] channel:  I2C 通道号
 * @retval  SWI2C_OK:        收到 ACK
 * @retval  SWI2C_ERR_NACK:  采样为 NACK，或等待 SCL 变高超时
 * @note    释放 SDA 后释放 SCL，等待本 ACK 阶段的 SCL 实际变高，
 *          再按配置的数据建立时间采样 SDA；返回前拉低 SCL，由事务调用方统一产生 STOP。
 */
swi2c_status_t swi2c_wait_ack(uint8_t channel);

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
 * @param   [in] timeout:     总线互斥锁等待时间 (ms)
 * @retval  SWI2C_OK:        设备应答正常
 * @retval  SWI2C_ERR_NACK:  设备无应答
 * @retval  SWI2C_ERR_BUSY: 等待总线互斥锁失败或超时
 * @retval  SWI2C_ERR_NOT_READY: 端口或互斥锁未就绪
 * @retval  SWI2C_ERR_PARAM: 参数非法
 */
swi2c_status_t swi2c_check_address(uint8_t channel, uint8_t slave_addr, uint32_t timeout);

/**
 * @brief   I2C 总线扫描（探测 0x03~0x77 范围内的设备）
 * @param   [in] channel:  I2C 通道号
 * @param   [in] timeout:  单地址总线互斥锁等待时间 (ms)
 * @retval  无
 * @note    以 Debug 级别打印发现的设备，不打印未应答的地址；端口或取锁失败则终止扫描。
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
 * @param   [in] timeout:     总线互斥锁等待时间 (ms)
 * @retval  SWI2C_OK:        写入成功
 * @retval  SWI2C_ERR_BUSY: 等待总线互斥锁失败或超时
 * @retval  SWI2C_ERR_NOT_READY: 端口或互斥锁未就绪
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
 * @param   [in] timeout:     总线互斥锁等待时间 (ms)
 * @retval  SWI2C_OK:        写入成功
 * @retval  SWI2C_ERR_BUSY: 等待总线互斥锁失败或超时
 * @retval  SWI2C_ERR_NOT_READY: 端口或互斥锁未就绪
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
 * @param   [in]  timeout:     总线互斥锁等待时间 (ms)
 * @retval  SWI2C_OK:        读取成功
 * @retval  SWI2C_ERR_BUSY: 等待总线互斥锁失败或超时
 * @retval  SWI2C_ERR_NOT_READY: 端口或互斥锁未就绪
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
 * @param   [in]  timeout:     总线互斥锁等待时间 (ms)
 * @retval  SWI2C_OK:        读取成功
 * @retval  SWI2C_ERR_BUSY: 等待总线互斥锁失败或超时
 * @retval  SWI2C_ERR_NOT_READY: 端口或互斥锁未就绪
 * @retval  SWI2C_ERR_PARAM: 参数非法
 * @retval  SWI2C_ERR_NACK:  从机无应答
 */
swi2c_status_t swi2c_read_seq(uint8_t channel, uint8_t slave_addr, uint8_t *data, uint16_t len, uint32_t timeout);

#endif
