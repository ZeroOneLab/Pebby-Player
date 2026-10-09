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

void swi2c_init(void)
{
    for (uint8_t i = 0; i < SWI2C_BUS_NUM; i++)
    {
        swi2c_port_init(i);
        delay_time[i] = 0;
#if SWI2C_SCAN_ENABLE
        swi2c_set_speed(i, 100);  /* 100kHz 标准模式，确保扫描可靠 */
        swi2c_scan(i, 10);        /* 每地址 10ms 超时 */
#endif
    }
}

void swi2c_set_delay_time(uint8_t channel, uint32_t xus)
{
    delay_time[channel] = xus;
}

void swi2c_set_speed(uint8_t channel, uint32_t speed_khz)
{
    uint8_t delay_us;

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
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 1);
    swi2c_port_scl_set(channel, 1);
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_sda_set(channel, 0); /* START信号: 当SCL为高时, SDA从高变成低, 表示起始信号 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0); /* 钳住I2C总线，准备发送或接收数据 */
}

void swi2c_stop(uint8_t channel)
{
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 0); /* STOP信号: 当SCL为高时, SDA从低变成高, 表示停止信号 */
    swi2c_port_scl_set(channel, 0); /* STOP信号: 当SCL为高时, SDA从低变成高, 表示停止信号 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1);
    swi2c_port_sda_set(channel, 1); /* 发送I2C总线结束信号 */
    swi2c_port_delay_us(delay_time[channel]);
}

swi2c_status_t swi2c_wait_ack(uint8_t channel, uint32_t timeout)
{
    uint32_t wait_time = swi2c_port_tick_get();

    swi2c_port_sda_set_in(channel);     /* 设置SDA为输入模式 */
    swi2c_port_sda_set(channel, 1);     /* 主机释放SDA线(此时外部器件可以拉低SDA线) */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1);     /* SCL=1, 此时从机可以返回ACK */
    swi2c_port_delay_us(delay_time[channel]);
    while (swi2c_port_sda_get(channel)) /* 等待应答 */
    {
        if ((swi2c_port_tick_get() - wait_time) >= timeout)
        {
            swi2c_stop(channel);
            return SWI2C_ERR_NACK;
        }
    }
    swi2c_port_scl_set(channel, 0); /* SCL=0, 结束ACK检查 */
    return SWI2C_OK;
}

void swi2c_ack(uint8_t channel)
{
    swi2c_port_scl_set(channel, 0); /* SCL 0 -> 1 时 SDA = 0,表示应答 */
    swi2c_port_sda_set_out(channel);
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_sda_set(channel, 0); /* SCL 0 -> 1 时 SDA = 0,表示应答 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1); /* 产生一个时钟 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0);
}

void swi2c_nack(uint8_t channel)
{
    swi2c_port_scl_set(channel, 0); /* 产生一个时钟 */
    swi2c_port_sda_set_out(channel);
    swi2c_port_sda_set(channel, 1); /* SCL 0 -> 1  时 SDA = 1,表示不应答 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 1); /* 产生一个时钟 */
    swi2c_port_delay_us(delay_time[channel]);
    swi2c_port_scl_set(channel, 0);
}

void swi2c_send_byte(uint8_t channel, const uint8_t data)
{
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
}

uint8_t swi2c_read_byte(uint8_t channel, uint8_t ack)
{
    uint8_t i, receive = 0;
    swi2c_port_sda_set(channel, 1);
    swi2c_port_sda_set_in(channel);            /* 设置SDA为输入模式 */
    for (i = 0; i < 8; i++) /* 接收1个字节数据 */
    {

        swi2c_port_scl_set(channel, 0);
        swi2c_port_delay_us(delay_time[channel]);
        swi2c_port_scl_set(channel, 1);
        receive <<= 1; /* 高位先输出,所以先收到的数据位要左移 */

        if (swi2c_port_sda_get(channel))
        {
            receive++;
        }
        swi2c_port_delay_us(delay_time[channel]);
    }
    if (!ack)
    {
        swi2c_nack(channel); /* 发送nACK */
    }
    else
    {
        swi2c_ack(channel); /* 发送ACK */
    }

    return receive;
}

swi2c_status_t swi2c_check_address(uint8_t channel, uint8_t slave_addr, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM)
        return SWI2C_ERR_PARAM;

    swi2c_port_enter_critical(channel);

    swi2c_start(channel);
    swi2c_send_byte(channel, (slave_addr << 1));

    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][CHECK][FAIL] addr=0x%02X, no ACK\n", channel, slave_addr);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }

    swi2c_stop(channel);

    swi2c_port_exit_critical(channel);
    return SWI2C_OK;
}

void swi2c_scan(uint8_t channel, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM) return;

    uint8_t found = 0;

    SWI2C_LOG_D("[I2C:%d][SCAN] starting...", channel);

    /* I2C 7-bit 有效地址范围：0x03 ~ 0x77（跳过保留地址 0x00-0x02 和 0x78-0x7F） */
    for (uint8_t addr = 0x03; addr <= 0x77; addr++) {
        swi2c_port_enter_critical(channel);

        swi2c_start(channel);
        swi2c_send_byte(channel, (uint8_t)(addr << 1));

        if (swi2c_wait_ack(channel, timeout) == SWI2C_OK) {
            SWI2C_LOG_D("[I2C:%d][SCAN] 0x%02X OK", channel, addr);
            found++;
        }

        swi2c_stop(channel);
        swi2c_port_exit_critical(channel);
    }

    SWI2C_LOG_D("[I2C:%d][SCAN] done, %u device(s) found", channel, found);
}

swi2c_status_t swi2c_write_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM || data == NULL || len == 0)
        return SWI2C_ERR_PARAM;

    swi2c_port_enter_critical(channel);
    // 产生起始信号
    swi2c_start(channel);

    // 发送从设备地址 + 写命令
    swi2c_send_byte(channel, (slave_addr << 1));
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, no ACK\n", channel, slave_addr);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }

    // 发送寄存器地址
    swi2c_send_byte(channel, reg_address);
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, reg=0x%02X, no ACK\n", channel, slave_addr, reg_address);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }

    // 发送数据
    for (uint16_t i = 0; i < len; i++)
    {
        swi2c_send_byte(channel, data[i]);
        if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
        {
            swi2c_stop(channel);
            SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, reg=0x%02X, data[%d]=0x%02X, no ACK\n", channel, slave_addr, reg_address, i, data[i]);
            swi2c_port_exit_critical(channel);
            return SWI2C_ERR_NACK;
        }
    }

    // 产生停止信号
    swi2c_stop(channel);
    swi2c_port_exit_critical(channel);

    return SWI2C_OK;
}

swi2c_status_t swi2c_write_seq(uint8_t channel, uint8_t slave_addr, const uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM || data == NULL || len == 0)
        return SWI2C_ERR_PARAM;

    swi2c_port_enter_critical(channel);
    // 产生起始信号
    swi2c_start(channel);

    // 发送从设备地址 + 写命令
    swi2c_send_byte(channel, (slave_addr << 1));
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, no ACK\n", channel, slave_addr);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }

    // 发送数据（无寄存器地址阶段）
    for (uint16_t i = 0; i < len; i++)
    {
        swi2c_send_byte(channel, data[i]);
        if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
        {
            swi2c_stop(channel);
            SWI2C_LOG_E("[I2C:%d][WRITE][FAIL] addr=0x%02X, data[%d]=0x%02X, no ACK\n", channel, slave_addr, i, data[i]);
            swi2c_port_exit_critical(channel);
            return SWI2C_ERR_NACK;
        }
    }

    // 产生停止信号
    swi2c_stop(channel);
    swi2c_port_exit_critical(channel);

    return SWI2C_OK;
}

swi2c_status_t swi2c_read_data(uint8_t channel, uint8_t slave_addr, uint8_t reg_address, uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM || data == NULL || len == 0)
        return SWI2C_ERR_PARAM;

    swi2c_port_enter_critical(channel);
    // 产生起始信号
    swi2c_start(channel);

    // 发送从设备地址 + 写命令
    swi2c_send_byte(channel, (slave_addr << 1));
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, no ACK\n", channel, slave_addr);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }
    // 发送寄存器地址
    swi2c_send_byte(channel, reg_address);
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, reg=0x%02X, no ACK\n", channel, slave_addr, reg_address);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }
    // 产生起始信号
    swi2c_start(channel);
    // 发送从设备地址 + 读命令
    swi2c_send_byte(channel, (slave_addr << 1) | 0x01);
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][READ][FAIL] addr=0x%02X, reg=0x%02X, no ACK (read mode)\n", channel, slave_addr, reg_address);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }

    // 读取数据
    for (uint16_t i = 0; i < len; i++)
    {
        data[i] = swi2c_read_byte(channel, i < len - 1 ? 1 : 0);
    }

    // 产生停止信号
    swi2c_stop(channel);
    swi2c_port_exit_critical(channel);

    return SWI2C_OK;
}

swi2c_status_t swi2c_read_seq(uint8_t channel, uint8_t slave_addr, uint8_t *data, uint16_t len, uint32_t timeout)
{
    if (channel >= SWI2C_BUS_NUM || data == NULL || len == 0)
        return SWI2C_ERR_PARAM;

    swi2c_port_enter_critical(channel);
    // 产生起始信号
    swi2c_start(channel);
    // 发送从设备地址 + 读命令
    swi2c_send_byte(channel, (slave_addr << 1) | 0x01);
    if (swi2c_wait_ack(channel, timeout) != SWI2C_OK)
    {
        swi2c_stop(channel);
        SWI2C_LOG_E("[I2C:%d][SEQ][FAIL] addr=0x%02X, no ACK\n", channel, slave_addr);
        swi2c_port_exit_critical(channel);
        return SWI2C_ERR_NACK;
    }
    // 读取数据
    for (uint16_t i = 0; i < len; i++)
    {
        data[i] = swi2c_read_byte(channel, i < len - 1 ? 1 : 0);
    }

    // 产生停止信号
    swi2c_stop(channel);
    swi2c_port_exit_critical(channel);

    return SWI2C_OK;
}
