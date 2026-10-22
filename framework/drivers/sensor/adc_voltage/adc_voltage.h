/**
 * @file    adc_voltage.h
 * @brief   通用 ADC 电压传感器驱动
 *
 * 通过电阻分压 + MCU 内部 ADC 测量电压。适用于电池电压检测、外部电源
 * 监控等场景。多个测量点只需创建多个实例。
 *
 * 测量值 = pin_voltage * (R1 + R2) / R2
 * pin_voltage 由 bsp 层 ADC 读取提供（已完成量程换算）
 *
 * 使用示例：
 *   adc_voltage_t voltage;
 *   adc_voltage_create(&voltage, "voltage0", adc_idx, r1_kohm, r2_kohm);
 *   sensor_dev_init(&voltage.base);
 *   sensor_dev_read(&voltage.base);
 *
 *   float v;
 *   sensor_dev_channel_get(&voltage.base, SENSOR_DEV_CHAN_VOLTAGE, &v);
 *   LOG_I("voltage=%.2fV", v);
 */

#ifndef ADC_VOLTAGE_H
#define ADC_VOLTAGE_H

#include "../sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;
    uint8_t           adc_index; /**< ADC 逻辑通道索引 */
    float             r1_kohm;   /**< 上分压电阻（kΩ） */
    float             r2_kohm;   /**< 下分压电阻（kΩ） */
    float             voltage;   /**< 缓存：电压（V），sensor_dev_read() 后更新 */
    uint16_t          adc_raw;   /**< 缓存：ADC 原始值（0~4095），sensor_dev_read() 后更新 */
} adc_voltage_t;

/**
 * @brief   创建 ADC 电压传感器实例
 * @param   [out] dev:       实例指针
 * @param   [in]  name:      设备名称（供 sensor_dev_registry_find 查找）
 * @param   [in]  adc_index: bsp_adc 逻辑通道索引
 * @param   [in]  r1_kohm:   上分压电阻阻值（kΩ）
 * @param   [in]  r2_kohm:   下分压电阻阻值（kΩ，不可为 0）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int adc_voltage_create(adc_voltage_t *dev, const char *name,
                       uint8_t adc_index, float r1_kohm, float r2_kohm);

#endif
