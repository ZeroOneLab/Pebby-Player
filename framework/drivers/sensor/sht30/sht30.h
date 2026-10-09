/**
 * @file    sht30.h
 * @brief   SHT30 温湿度传感器驱动（I2C）
 *
 * 单次测量模式，每次 sensor_dev_read() 触发一次采样。
 * 测量时间约 15ms（高重复性模式）。
 *
 * 使用示例（软件 I2C）：
 *   sht30_t sht30;
 *   sht30_create(&sht30, "sht30", 0, 0x44);
 *   sensor_dev_read(&sht30.base);
 *
 *   float t, h;
 *   sensor_dev_channel_get(&sht30.base, SENSOR_DEV_CHAN_TEMP, &t);
 *   sensor_dev_channel_get(&sht30.base, SENSOR_DEV_CHAN_HUM,  &h);
 *   LOG_I("T=%.2f°C RH=%.2f%%", t, h);
 *
 * 硬件 I2C 示例（I2C 通道 1）：
 *   sht30_create(&sht30, "sht30", 1, 0x44);
 */

#ifndef SHT30_H
#define SHT30_H

#include "sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;
    uint8_t           i2c_ch; /**< I2C 通道号 */
    uint8_t           addr;   /**< 设备地址（7位，默认 0x44） */
    float             temp;   /**< 温度（°C），sensor_dev_read() 后更新 */
    float             humi;    /**< 相对湿度（%RH），sensor_dev_read() 后更新 */
} sht30_t;

/**
 * @brief   创建 SHT30 传感器实例
 * @param   [out] dev:    实例指针
 * @param   [in]  name:   设备名称
 * @param   [in]  i2c_ch: I2C 通道号
 * @param   [in]  addr:   7 位 I2C 地址（0x44 或 0x45）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 */
int sht30_create(sht30_t *dev, const char *name,
                 uint8_t i2c_ch, uint8_t addr);

#endif
