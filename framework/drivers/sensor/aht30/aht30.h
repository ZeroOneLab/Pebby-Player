/**
 * @file    aht30.h
 * @brief   AHT30 温湿度传感器驱动（I2C）
 *
 * 单次测量模式，每次 sensor_dev_read() 触发一次采样。
 * 测量时间约 80ms，I2C 地址固定 0x38。
 *
 * 使用示例（软件 I2C）：
 *   aht30_t aht30;
 *   aht30_create(&aht30, "aht30", <i2c_ch>, 0x38);
 *   sensor_dev_read(&aht30.base);
 *
 *   float t, h;
 *   sensor_dev_channel_get(&aht30.base, SENSOR_DEV_CHAN_TEMP, &t);
 *   sensor_dev_channel_get(&aht30.base, SENSOR_DEV_CHAN_HUM,  &h);
 *   LOG_I("T=%.2f°C RH=%.2f%%", t, h);
 *
 * 硬件 I2C 示例（I2C 通道 1）：
 *   aht30_create(&aht30, "aht30", 1, 0x38);
 */

#ifndef AHT30_H
#define AHT30_H

#include "sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;
    uint8_t           i2c_ch; /**< I2C 通道号 */
    uint8_t           addr;   /**< 设备地址（7位，固定 0x38） */
    float             temp;   /**< 温度（°C），sensor_dev_read() 后更新 */
    float             humi;    /**< 相对湿度（%RH），sensor_dev_read() 后更新 */
} aht30_t;

/**
 * @brief   创建 AHT30 传感器实例
 * @param   [out] dev:    实例指针
 * @param   [in]  name:   设备名称
 * @param   [in]  i2c_ch: I2C 通道号
 * @param   [in]  addr:   7 位 I2C 地址（固定 0x38）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int aht30_create(aht30_t *dev, const char *name,
                 uint8_t i2c_ch, uint8_t addr);

#endif
