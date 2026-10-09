/**
 * @file    sht30.c
 * @brief   SHT30 温湿度传感器驱动实现
 */

#include "sht30.h"

#define LOG_TAG "sht30"

#include "log_svc.h"
#include "os_svc.h"
#include "bsp_i2c.h"
#include "error_code.h"

/* SHT30 命令 */
#define SHT30_CMD_MEAS_HIGH      0x2C06  /**< 单次测量，高重复性，时钟延展 */
#define SHT30_MEAS_DELAY_MS      20u     /**< 高重复性模式最大测量时间 */
#define SHT30_I2C_TIMEOUT_MS     100u    /**< I2C 操作超时（ms） */
#define SHT30_I2C_SPEED_KHZ      100u    /**< I2C 速率（kHz），100k 标准模式 */

/* CRC-8 校验多项式（x^8 + x^5 + x^4 + 1） */
static uint8_t sht30_crc8(const uint8_t *data, uint8_t len)
{
    uint8_t crc = 0xFF;

    for (uint8_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; b++) {
            if (crc & 0x80)
                crc = (uint8_t)((crc << 1) ^ 0x31);
            else
                crc <<= 1;
        }
    }
    return crc;
}

/* ================================================================
 *  私有辅助 — I2C 访问（封装速率设置）
 * ================================================================ */

static int sht30_i2c_send(sht30_t *dev, const uint8_t *data, uint16_t len)
{
    bsp_i2c_set_speed(dev->i2c_ch, SHT30_I2C_SPEED_KHZ);
    return bsp_i2c_send(dev->i2c_ch, dev->addr, data, len, SHT30_I2C_TIMEOUT_MS);
}

static int sht30_i2c_recv(sht30_t *dev, uint8_t *data, uint16_t len)
{
    bsp_i2c_set_speed(dev->i2c_ch, SHT30_I2C_SPEED_KHZ);
    return bsp_i2c_recv(dev->i2c_ch, dev->addr, data, len, SHT30_I2C_TIMEOUT_MS);
}

static int sht30_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return ERR_OK;
}

static int sht30_deinit(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return ERR_OK;
}

static int sht30_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    sht30_t  *dev  = container_of(base, sht30_t, base);
    uint8_t   cmd[2];
    uint8_t   buf[6];
    uint16_t  raw_temp, raw_hum;

    /* 发送测量命令 */
    cmd[0] = (uint8_t)(SHT30_CMD_MEAS_HIGH >> 8);
    cmd[1] = (uint8_t)(SHT30_CMD_MEAS_HIGH & 0xFF);

    if (sht30_i2c_send(dev, cmd, 2))
        return ERR_IO;

    os_svc_task_delay(SHT30_MEAS_DELAY_MS);

    /* 读取 6 字节：温度(2) + CRC(1) + 湿度(2) + CRC(1) */
    if (sht30_i2c_recv(dev, buf, 6))
        return ERR_IO;

    /* CRC 校验 */
    if (sht30_crc8(&buf[0], 2) != buf[2]) {
        LOG_W("sht30 temp CRC fail");
        return ERR_CRC;
    }
    if (sht30_crc8(&buf[3], 2) != buf[5]) {
        LOG_W("sht30 humi CRC fail");
        return ERR_CRC;
    }

    raw_temp = ((uint16_t)buf[0] << 8) | buf[1];
    raw_hum  = ((uint16_t)buf[3] << 8) | buf[4];

    dev->temp = -45.0f + 175.0f * ((float)raw_temp / 65535.0f);
    dev->humi  = 100.0f * ((float)raw_hum / 65535.0f);

    return ERR_OK;
}

static int sht30_channel_get(sensor_dev_base_t *base, sensor_dev_channel_t ch, void *val)
{
    sht30_t *dev = container_of(base, sht30_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_TEMP:
        *(float *)val = dev->temp;
        return ERR_OK;
    case SENSOR_DEV_CHAN_HUM:
        *(float *)val = dev->humi;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t sht30_ops = {
    .init        = sht30_init,
    .deinit      = sht30_deinit,
    .read        = sht30_read,
    .channel_get = sht30_channel_get,
};

int sht30_create(sht30_t *dev, const char *name,
                 uint8_t i2c_ch, uint8_t addr)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name   = name;
    dev->base.ops    = &sht30_ops;
    dev->base.info   = (sensor_dev_info_t){
        .vendor = "Sensirion",
        .model  = "SHT30",
        .type   = "temperature/humidity",
        .iface  = "I2C",
    };
    dev->i2c_ch = i2c_ch;
    dev->addr = addr;
    dev->temp = 0.0f;
    dev->humi  = 0.0f;

    LOG_I("sht30 '%s' created, addr=0x%02X", name, addr);
    return ERR_OK;
}
