/**
 * @file    adc_voltage.c
 * @brief   通用 ADC 电压传感器驱动实现
 *
 * 设计说明：
 *   - 通过 bsp 层读取 ADC 引脚电压，不直接操作芯片寄存器；
 *   - 分压换算（实际电压 = 引脚电压 × 分压比）在本驱动内完成；
 *   - 多测量点只需创建多个实例，实例之间互不影响。
 */

#include "adc_voltage.h"

#define LOG_TAG "adc_voltage"

#include "log_svc.h"
#include "bsp_adc.h"
#include "common.h"
#include "error_code.h"

#include <string.h>

/* ================================================================
 *  虚表实现
 * ================================================================ */

/* ADC 由 BSP 层统一初始化（幂等）：放在此处，驱动自成闭环，多实例重复调用无副作用 */
static int adc_voltage_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return bsp_adc_init();
}

static int adc_voltage_deinit(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return ERR_OK;
}

/* 采样一次：原始值 + 引脚电压（校准 VDDA 换算）→ × 分压比 = 被测电压 */
static int adc_voltage_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    adc_voltage_t *dev = container_of(base, adc_voltage_t, base);

    uint16_t raw;
    float    pin_volt;
    int      ret;

    ret = bsp_adc_read(dev->adc_index, &raw);
    if (ret != ERR_OK) return ERR_IO;
    dev->adc_raw = raw;

    ret = bsp_adc_read_voltage(dev->adc_index, &pin_volt);
    if (ret != ERR_OK) return ERR_IO;

    float ratio  = (dev->r1_kohm + dev->r2_kohm) / dev->r2_kohm;
    dev->voltage = pin_volt * ratio;

    if (base->dbg_log) {
        LOG_D("[%s] raw=%u pin=%.3fV voltage=%.3fV",
              base->name, (unsigned)raw, pin_volt, dev->voltage);
    }

    return ERR_OK;
}

/* 按通道输出缓存值（不触发采样） */
static int adc_voltage_channel_get(sensor_dev_base_t *base,
                                   sensor_dev_channel_t ch, void *val)
{
    if (!base || !val) return ERR_PARAM;

    adc_voltage_t *dev = container_of(base, adc_voltage_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_VOLTAGE:
        *(float *)val = dev->voltage;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t s_adc_voltage_ops = {
    .init        = adc_voltage_init,
    .deinit      = adc_voltage_deinit,
    .read        = adc_voltage_read,
    .channel_get = adc_voltage_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* ADC 电压传感器支持通道：电压（V） */
static const sensor_chan_desc_t s_adc_voltage_chan[] = {
    { SENSOR_DEV_CHAN_VOLTAGE, "voltage", "V", SENSOR_DEV_VAL_FLOAT },
};

int adc_voltage_create(adc_voltage_t *dev, const char *name,
                       uint8_t adc_index, float r1_kohm, float r2_kohm)
{
    if (!dev || !name) return ERR_PARAM;
    if (r2_kohm == 0.0f) return ERR_PARAM;   /* 分压比分母，防除零 */

    memset(dev, 0, sizeof(*dev));

    dev->base.name = name;
    dev->base.ops  = &s_adc_voltage_ops;
    dev->base.info = (sensor_dev_info_t){
        .vendor = "MCU",
        .model  = "ADC_VOLTAGE",
        .type   = "voltage",
        .iface  = "ADC",
    };
    dev->adc_index = adc_index;
    dev->r1_kohm   = r1_kohm;
    dev->r2_kohm   = r2_kohm;

    dev->base.chan_desc  = s_adc_voltage_chan;
    dev->base.chan_count = ARRAY_SIZE(s_adc_voltage_chan);

    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }

    LOG_I("'%s' created, adc_index=%u R1=%.0fk R2=%.0fk",
          name, adc_index, r1_kohm, r2_kohm);
    return ERR_OK;
}
