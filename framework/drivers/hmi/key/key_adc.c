/**
 * @file    key_adc.c
 * @brief   ADC 型按键驱动 —— 电压采样 + 档位判定
 */

#include "key_dev.h"

#define LOG_TAG "key_adc"

#include "log_svc.h"
#include "error_code.h"
#include "bsp_adc.h"

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int key_adc_init(key_base_t *base)
{
    if (!base) return ERR_PARAM;
    key_adc_t *dev = container_of(base, key_adc_t, base);
    UNUSED(dev);
    /* ADC 由 HAL 层初始化，此处保留扩展点 */
    return ERR_OK;
}

static int key_adc_deinit(key_base_t *base)
{
    if (!base) return ERR_PARAM;
    key_adc_t *dev = container_of(base, key_adc_t, base);
    UNUSED(dev);
    return ERR_OK;
}

static int key_adc_read_level(key_base_t *base)
{
    if (!base) return ERR_PARAM;

    key_adc_t *dev = container_of(base, key_adc_t, base);

    uint16_t adc_val;
    if (bsp_adc_read(dev->adc_ch, &adc_val) != ERR_OK)
        return 0;   /* 读取失败按未按下处理 */

    return (adc_val >= dev->threshold_low && adc_val <= dev->threshold_high) ? 1 : 0;
}

static const key_ops_t key_adc_ops = {
    .init       = key_adc_init,
    .deinit     = key_adc_deinit,
    .read_level = key_adc_read_level,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int key_adc_create(key_adc_t *dev, const char *name,
                   uint8_t adc_ch, uint32_t channel,
                   uint16_t low, uint16_t high)
{
    if (!dev || !name || low > high) return ERR_PARAM;

    dev->base.name        = name;
    dev->base.ops         = &key_adc_ops;
    dev->base.info        = (key_dev_info_t){
        .vendor = "MCU",
        .model  = "key_adc",
        .type   = "momentary",
        .iface  = "ADC",
    };
    dev->base.state       = KEY_STATE_IDLE;
    dev->base.event       = KEY_EVENT_NONE;
    dev->base.click_count = 0;
    dev->base.config      = (key_config_t)KEY_CONFIG_DEFAULT();
    dev->base.callback    = NULL;
    dev->base.callback_arg = NULL;

    dev->adc_ch         = adc_ch;
    dev->channel        = channel;
    dev->threshold_low  = low;
    dev->threshold_high = high;

    dev->base.ops->init(&dev->base);

    LOG_I("key_adc '%s' created, threshold [%u, %u]", name, low, high);
    return ERR_OK;
}
