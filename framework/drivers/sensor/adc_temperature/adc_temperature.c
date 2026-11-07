/**
 * @file    adc_temperature.c
 * @brief   MCU 内部温度传感器驱动实现
 *
 * 设计说明：
 *   - 通过 bsp 层读取，不直接操作芯片寄存器；
 *   - 多次采样取平均再换算，压低末位跳动；
 *   - 优先使用出厂两点校准，未编程时按标称斜率换算。
 */

#include "adc_temperature.h"

#define LOG_TAG "adc_temperature"

#include "log_svc.h"
#include "bsp_adc.h"
#include "common.h"
#include "error_code.h"

#include <string.h>

/* ================================================================
 *  换算参数
 * ================================================================ */

/** @brief 单次读取的采样次数（温度变化慢，取平均即可） */
#define ADC_TEMP_SAMPLES      (4u)

/** @brief 12bit ADC 满量程 */
#define ADC_TEMP_RAW_FULL     (4095.0f)

/**
 * @brief F4 出厂温度校准值（VDDA = 3.3V 下测得），0xFFFF 表示未编程
 */
#define ADC_TEMP_CAL1_ADDR    ((const uint16_t *)0x1FFF7A2Cu)
#define ADC_TEMP_CAL2_ADDR    ((const uint16_t *)0x1FFF7A2Eu)
#define ADC_TEMP_CAL_VREF_MV  (3300.0f)
#define ADC_TEMP_CAL_T1       (30.0f)
#define ADC_TEMP_CAL_T2       (110.0f)

/** @brief 无出厂校准值时的回退参数（数据手册标称） */
#define ADC_TEMP_V25_MV       (760.0f)
#define ADC_TEMP_SLOPE_MV     (2.5f)

/* ================================================================
 *  私有辅助
 * ================================================================ */

/* 原始值 → 摄氏度：优先两点校准，未编程时按标称斜率 */
static float adc_temp_convert(uint16_t raw, float vdda_v)
{
    float vsense_mv = (float)raw / ADC_TEMP_RAW_FULL * vdda_v * 1000.0f;
    uint16_t cal1 = *ADC_TEMP_CAL1_ADDR;
    uint16_t cal2 = *ADC_TEMP_CAL2_ADDR;

    if (cal1 != 0xFFFFu && cal2 != 0xFFFFu && cal2 > cal1) {
        float v1 = (float)cal1 / ADC_TEMP_RAW_FULL * ADC_TEMP_CAL_VREF_MV;
        float v2 = (float)cal2 / ADC_TEMP_RAW_FULL * ADC_TEMP_CAL_VREF_MV;
        return ADC_TEMP_CAL_T1 +
               (vsense_mv - v1) * (ADC_TEMP_CAL_T2 - ADC_TEMP_CAL_T1) / (v2 - v1);
    }

    return (ADC_TEMP_V25_MV - vsense_mv) / ADC_TEMP_SLOPE_MV + 25.0f;
}

/* ================================================================
 *  虚表实现
 * ================================================================ */

/* ADC 由 BSP 层统一初始化（幂等）：多实例重复调用无副作用 */
static int adc_temp_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return bsp_adc_init();
}

static int adc_temp_deinit(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return ERR_OK;
}

/* 采样多次取平均后换算；温度周期远大于 ADC 单次耗时 */
static int adc_temp_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    adc_temperature_t *dev = container_of(base, adc_temperature_t, base);
    uint32_t sum = 0u;

    for (uint8_t i = 0; i < ADC_TEMP_SAMPLES; i++) {
        uint16_t raw;
        int ret = bsp_adc_read(dev->adc_index, &raw);
        if (ret != ERR_OK) return ERR_IO;
        sum += raw;
    }

    dev->adc_raw     = (uint16_t)(sum / ADC_TEMP_SAMPLES);
    dev->temperature = adc_temp_convert(dev->adc_raw, bsp_adc_get_vref());
    dev->valid       = 1u;

    if (base->dbg_log) {
        LOG_D("[%s] raw=%u temp=%.1fC",
              base->name, (unsigned)dev->adc_raw, dev->temperature);
    }

    return ERR_OK;
}

/* 按通道输出缓存值（不触发采样） */
static int adc_temp_channel_get(sensor_dev_base_t *base,
                                sensor_dev_channel_t ch, void *val)
{
    if (!base || !val) return ERR_PARAM;

    adc_temperature_t *dev = container_of(base, adc_temperature_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_TEMP:
        if (!dev->valid) return ERR_NOT_READY;
        *(float *)val = dev->temperature;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t s_adc_temp_ops = {
    .init        = adc_temp_init,
    .deinit      = adc_temp_deinit,
    .read        = adc_temp_read,
    .channel_get = adc_temp_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* ADC 温度传感器支持通道：温度（°C） */
static const sensor_chan_desc_t s_adc_temp_chan[] = {
    { SENSOR_DEV_CHAN_TEMP, "temp", "C", SENSOR_DEV_VAL_FLOAT },
};

int adc_temperature_create(adc_temperature_t *dev, const char *name,
                           uint8_t adc_index)
{
    if (!dev || !name) return ERR_PARAM;

    memset(dev, 0, sizeof(*dev));

    dev->base.name = name;
    dev->base.ops  = &s_adc_temp_ops;
    dev->base.info = (sensor_dev_info_t){
        .vendor = "MCU",
        .model  = "INT_TEMP",
        .type   = "temperature",
        .iface  = "ADC",
    };
    dev->adc_index = adc_index;

    dev->base.chan_desc  = s_adc_temp_chan;
    dev->base.chan_count = ARRAY_SIZE(s_adc_temp_chan);

    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }

    LOG_I("'%s' created, adc_index=%u", name, adc_index);
    return ERR_OK;
}
