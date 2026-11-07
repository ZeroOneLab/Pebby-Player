/**
 * @file    adc_temperature.h
 * @brief   MCU 内部温度传感器驱动（ADC 内部通道 + 出厂两点校准）
 *
 * 设计说明：
 *   - 通过 bsp 层读取，不直接操作芯片寄存器；
 *   - 换算优先使用 F4 出厂校准值 TS_CAL1 / TS_CAL2（30°C / 110°C），
 *     未编程时回退数据手册标称值（V25 = 0.76V，2.5mV/°C）；
 *   - 测量的是芯片结温，高于环境温度，且随工作负载变化。
 */

#ifndef ADC_TEMPERATURE_H
#define ADC_TEMPERATURE_H

#include "sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;
    uint8_t  adc_index;   /**< BSP 逻辑 ADC 通道号（内部温度传感器） */
    uint16_t adc_raw;     /**< 最近一次平均后的原始值              */
    float    temperature; /**< 最近一次温度（°C）                  */
    uint8_t  valid;       /**< 已完成首次有效换算                  */
} adc_temperature_t;

/**
 * @brief   创建 MCU 内部温度传感器实例
 * @param   [out] dev:       实例指针
 * @param   [in]  name:      设备名称（注册表键）
 * @param   [in]  adc_index: BSP 逻辑 ADC 通道号
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int adc_temperature_create(adc_temperature_t *dev, const char *name, uint8_t adc_index);

#endif /* ADC_TEMPERATURE_H */
