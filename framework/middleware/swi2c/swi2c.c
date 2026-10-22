/**
 * @file    swi2c.c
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

#include "swi2c.h"

static uint8_t delay_time[SWI2C_BUS_NUM];

static swi2c_status_t swi2c_port_status(swi2c_port_status_t status)
{
    switch (status)
    {
    case SWI2C_PORT_OK:            return SWI2C_OK;
    case SWI2C_PORT_ERR_PARAM:     return SWI2C_ERR_PARAM;
    case SWI2C_PORT_ERR_BUSY:      return SWI2C_ERR_BUSY;
    default:                       return SWI2C_ERR_NOT_READY;
    }
}

swi2c_status_t swi2c_init(void)
{
    swi2c_status_t result = SWI2C_OK;
    for (uint8_t i = 0; i < SWI2C_BUS_NUM; i++)
    {
        swi2c_status_t status = swi2c_port_status(swi2c_port_init(i));
        if (status != SWI2C_OK)
        {
            SWI2C_LOG_E("[I2C:%d][INIT][FAIL] status=%d", i, status);
            if (result == SWI2C_OK)
                result = status;
            continue;
        }
        delay_time[i] = 5u; /* 默认 100kHz */
#if SWI2C_SCAN_ENABLE
        swi2c_set_speed(i, 100);  /* 100kHz 标准模式 */
        swi2c_scan(i, 10);        /* 每地址最多等待互斥锁 10ms */
#endif
    }
    return result;
}

void swi2c_set_delay_time(uint8_t channel, uint32_t xus)
{
    if (channel >= SWI2C_BUS_NUM || xus == 0u || xus > UINT8_MAX) return;
    delay_time[channel] = (uint8_t)xus;
}

void swi2c_set_speed(uint8_t channel, uint32_t speed_khz)
{
    uint8_t delay_us;

    if (channel >= SWI2C_BUS_NUM || speed_khz == 0u) return;

    if (speed_khz >= 400u)
        delay_us = 1u;
    else if (speed_khz >= 200u)
        delay_us = 2u;
    else if (speed_khz >= 100u)
        delay_us = 5u;
    else
        delay_us = 10u;

    delay_time[channel] = delay_us;
}

void swi2c_start(uint8_t channel)
{
    swi2c_port_timing_begin(channel);
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 1);
    swi2c_port_scl_set(channel, 1);
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_sda_set(channel, 0); /* START信号: 当SCL为高时, SDA从高变成低, 表示起始信号 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0); /* 钳住I2C总线，准备发送或接收数据 */
    swi2c_port_timing_end(channel);
}

void swi2c_stop(uint8_t channel)
{
    swi2c_port_timing_begin(channel);
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 0); /* STOP信号: 当SCL为高时, SDA从低变成高, 表示停止信号 */
    swi2c_port_scl_set(channel, 0); /* STOP信号: 当SCL为高时, SDA从低变成高, 表示停止信号 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1);
    swi2c_port_delay_us(delay_time[channel]); /* STOP 建立时间：SCL 高后再释放 SDA */
    swi2c_port_sda_set(channel, 1); /* 发送I2C总线结束信号 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_timing_end(channel);
}

swi2c_status_t swi2c_wait_ack(uint8_t channel)
{
    uint32_t guard = SWI2C_STRETCH_TIMEOUT_US;
    swi2c_status_t status;

    swi2c_port_timing_begin(channel);
    swi2c_port_sda_set_in(channel);
    swi2c_port_sda_set(channel, 1); /* 第 9 位前释放 SDA */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1);

    /* 等待 ACK 阶段的 SCL 实际变高；超时按 NACK 处理。 */
    while (swi2c_port_scl_get(channel) == 0u) {
        if (guard == 0u) {
            swi2c_port_scl_set(channel, 0);
            swi2c_port_timing_end(channel);
            return SWI2C_ERR_NACK;
        }
        guard--;
        swi2c_port_delay_us(1u);
    }

    /* SCL 高后按配置的数据建立时间采样 SDA。 */
    swi2c_port_delay_us(delay_time[channel]);
    status = swi2c_port_sda_get(channel) ? SWI2C_ERR_NACK : SWI2C_OK;
    swi2c_port_scl_set(channel, 0);
    swi2c_port_timing_end(channel);
    return status;
}

void swi2c_ack(uint8_t channel)
{
    swi2c_port_timing_begin(channel);
    swi2c_port_scl_set(channel, 0); /* SCL 0 -> 1 时 SDA = 0,表示应答 */
    swi2c_port_sda_set_out(channel);
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_sda_set(channel, 0); /* SCL 0 -> 1 时 SDA = 0,表示应答 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1); /* 产生一个时钟 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0);
    swi2c_port_timing_end(channel);
}

void swi2c_nack(uint8_t channel)
{
    swi2c_port_timing_begin(channel);
    swi2c_port_scl_set(channel, 0); /* 产生一个时钟 */
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 1); /* SCL 0 -> 1  时 SDA = 1,表示不应答 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1); /* 产生一个时钟 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0);
    swi2c_port_timing_end(channel);
}

void swi2c_send_byte(uint8_t channel, const uint8_t data)
{
    swi2c_port_timing_begin(channel);
    swi2c_port_sda_set_out(channel);
    swi2c_port_scl_set(channel, 0); /* 产生一个时钟 */
    for (uint8_t i = 0; i < 8; i++)
    {
        swi2c_port_sda_set(channel, (((data << i) & 0x80) >> 7));
        swi2c_port_delay_us(delay_time[channel]);
        swi2c_port_scl_set(channel, 1);
        swi2c_port_delay_us(delay_time[channel]);
        swi2c_port_scl_set(channel, 0);
    }
    swi2c_port_timing_end(channel);
}

uint8_t swi2c_read_byte(uint8_t channel, uint8_t ack)
{
    uint8_t i, receive = 0;

    swi2c_port_timing_begin(channel);
    swi2c_port_sda_set(channel, 1);
    swi2c_port_sda_set_in(channel);            /* 设置SDA为输入模式 */
    for (i = 0; i < 8; i++) /* 接收1个字节数据 */
    {
        swi2c_port_scl_set(channel, 0);
        swi2c_port_delay_us(delay_time[channel]);
        swi2c_port_scl_set(channel, 1);
        swi2c_port_delay_us(delay_time[channel]);
        receive <<= 1; /* 高位先输出,所以先收到的数据位要左移 */
        if (swi2c_port_sda_get(channel))
            receive++;
    }
    swi2c_port_scl_set(channel, 0);
    swi2c_port_timing_end(channel);

    if (!ack)
        swi2c_nack(channel);
    else
        swi2c_ack(channel);

    return receive;
}

static swi2c_status_t swi2c_lock_bus(uint8_t channel, uint32_t timeout)
{
    swi2c_status_t status = swi2c_port_status(swi2c_port_lock_bus(channel, timeout));
    if (status != SWI2C_OK)
        SWI2C_LOG_E("[I2C:%d][LOCK][FAIL] status=%d", channel, status);
    return status;
}

/* 事务失败统一收尾：STOP + 释放总线，避免每个错误分支重复。 */
static swi2c_status_t swi2c_abort(uint8_t channel, swi2c_status_t status)
{
    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);
    return status;
}

swi2c_status_t swi2c_check_address(uint8_t channel, uint8_t slave_addr, uint32_t timeout)
{
    swi2c_status_t status;

    if (channel >= SWI2C_BUS_NUM || slave_addr > 0x7Fu)
        return SWI2C_ERR_PARAM;

    status = swi2c_lock_bus(channel, timeout);
    if (status != SWI2C_OK)
        return status;

    swi2c_start(channel);
    swi2c_send_byte(channel, (uint8_t)(slave_addr << 1));
    status = swi2c_wait_ack(channel);
    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);

    if (status != SWI2C_OK)
        SWI2C_LOG_E("[I2C:%d][CHECK][FAIL] addr=0x%02X, no ACK", channel, slave_addr);
    return status;
}

void swi2c_scan(uint8_t channel, uint32_t timeout)
{
    uint8_t found = 0;

    if (channel >= SWI2C_BUS_NUM) return;

    SWI2C_LOG_D("[I2C:%d][SCAN] starting...", channel);

    /* I2C 7-bit 有效地址范围：0x03 ~ 0x77（跳过保留地址 0x00-0x02 和 0x78-0x7F） */
    for (uint8_t addr = 0x03; addr <= 0x77; addr++) {
        swi2c_status_t status = swi2c_lock_bus(channel, timeout);
        if (status != SWI2C_OK)
            return;

        swi2c_start(channel);
        swi2c_send_byte(channel, (uint8_t)(addr << 1));
        status = swi2c_wait_ack(channel);
        swi2c_stop(channel);
        swi2c_port_unlock_bus(channel);

        if (status == SWI2C_OK) {
            SWI2C_LOG_D("[I2C:%d][SCAN] 0x%02X OK", channel, addr);
            found++;
        }
    }

    SWI2C_LOG_D("[I2C:%d][SCAN] done, %u device(s) found", channel, found);
}

swi2c_status_t swi2c_write_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    swi2c_status_t status;

    if (channel >= SWI2C_BUS_NUM || slave_addr > 0x7Fu || data == NULL || len == 0u)
        return SWI2C_ERR_PARAM;

    status = swi2c_lock_bus(channel, timeout);
    if (status != SWI2C_OK)
        return status;

    swi2c_start(channel);

    /* 从设备地址 + 写命令 */
    swi2c_send_byte(channel, (uint8_t)(slave_addr << 1));
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, no ACK", channel, slave_addr);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    /* 寄存器地址 */
    swi2c_send_byte(channel, reg_address);
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, reg=0x%02X, no ACK", channel, slave_addr, reg_address);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    /* 数据 */
    for (uint16_t i = 0; i < len; i++) {
        swi2c_send_byte(channel, data[i]);
        if (swi2c_wait_ack(channel) != SWI2C_OK) {
            SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, reg=0x%02X, data[%u]=0x%02X, no ACK",
                        channel, slave_addr, reg_address, (unsigned)i, data[i]);
            return swi2c_abort(channel, SWI2C_ERR_NACK);
        }
    }

    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);
    return SWI2C_OK;
}

swi2c_status_t swi2c_write_seq(uint8_t channel, uint8_t slave_addr, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    swi2c_status_t status;

    if (channel >= SWI2C_BUS_NUM || slave_addr > 0x7Fu || data == NULL || len == 0u)
        return SWI2C_ERR_PARAM;

    status = swi2c_lock_bus(channel, timeout);
    if (status != SWI2C_OK)
        return status;

    swi2c_start(channel);

    swi2c_send_byte(channel, (uint8_t)(slave_addr << 1));
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, no ACK", channel, slave_addr);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    for (uint16_t i = 0; i < len; i++) {
        swi2c_send_byte(channel, data[i]);
        if (swi2c_wait_ack(channel) != SWI2C_OK) {
            SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, data[%u]=0x%02X, no ACK",
                        channel, slave_addr, (unsigned)i, data[i]);
            return swi2c_abort(channel, SWI2C_ERR_NACK);
        }
    }

    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);
    return SWI2C_OK;
}

swi2c_status_t swi2c_read_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, uint8_t *data, uint16_t len, uint32_t timeout)
{
    swi2c_status_t status;

    if (channel >= SWI2C_BUS_NUM || slave_addr > 0x7Fu || data == NULL || len == 0u)
        return SWI2C_ERR_PARAM;

    status = swi2c_lock_bus(channel, timeout);
    if (status != SWI2C_OK)
        return status;

    swi2c_start(channel);

    /* 从设备地址 + 写命令 */
    swi2c_send_byte(channel, (uint8_t)(slave_addr << 1));
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, no ACK", channel, slave_addr);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    /* 寄存器地址 */
    swi2c_send_byte(channel, reg_address);
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, reg=0x%02X, no ACK", channel, slave_addr, reg_address);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    /* 重复 START + 读命令 */
    swi2c_start(channel);
    swi2c_send_byte(channel, (uint8_t)((slave_addr << 1) | 0x01u));
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, reg=0x%02X, no ACK (read mode)",
                    channel, slave_addr, reg_address);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    for (uint16_t i = 0; i < len; i++)
        data[i] = swi2c_read_byte(channel, (uint8_t)(i < len - 1u ? 1u : 0u));

    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);
    return SWI2C_OK;
}

swi2c_status_t swi2c_read_seq(uint8_t channel, uint8_t slave_addr, uint8_t *data, uint16_t len, uint32_t timeout)
{
    swi2c_status_t status;

    if (channel >= SWI2C_BUS_NUM || slave_addr > 0x7Fu || data == NULL || len == 0u)
        return SWI2C_ERR_PARAM;

    status = swi2c_lock_bus(channel, timeout);
    if (status != SWI2C_OK)
        return status;

    swi2c_start(channel);
    swi2c_send_byte(channel, (uint8_t)((slave_addr << 1) | 0x01u));
    if (swi2c_wait_ack(channel) != SWI2C_OK) {
        SWI2C_LOG_E("[I2C:%d][SEQ][FAIL] addr=0x%02X, no ACK", channel, slave_addr);
        return swi2c_abort(channel, SWI2C_ERR_NACK);
    }

    for (uint16_t i = 0; i < len; i++)
        data[i] = swi2c_read_byte(channel, (uint8_t)(i < len - 1u ? 1u : 0u));

    swi2c_stop(channel);
    swi2c_port_unlock_bus(channel);
    return SWI2C_OK;
}
