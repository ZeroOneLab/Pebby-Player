/**
 * @file    key_gpio.c
 * @brief   GPIO 型按键驱动 —— 电平采样 + 按下判定
 */

#include "key_dev.h"

#define LOG_TAG "key_gpio"

#include "log_svc.h"
#include "error_code.h"

#include "bsp_gpio.h"

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int key_gpio_init(key_base_t *base)
{
    if (!base) return ERR_PARAM;
    key_gpio_t *dev = container_of(base, key_gpio_t, base);
    /* 读取按下电平（由硬件电路决定），并初始化引脚为输入 */
    int status = bsp_gpio_get_active_level(dev->gpio_idx, &dev->press_level);
    if (status != ERR_OK)
        return status;
    return bsp_gpio_init(dev->gpio_idx);
}

static int key_gpio_deinit(key_base_t *base)
{
    if (!base) return ERR_PARAM;
    key_gpio_t *dev = container_of(base, key_gpio_t, base);
    UNUSED(dev);
    return ERR_OK;
}

static int key_gpio_read_level(key_base_t *base)
{
    if (!base) return ERR_PARAM;

    key_gpio_t *dev = container_of(base, key_gpio_t, base);
    uint8_t raw;
    if (bsp_gpio_read(dev->gpio_idx, &raw) != ERR_OK)
        return 0;   /* 读取失败按未按下处理 */

    return raw == dev->press_level ? 1 : 0;
}

static const key_ops_t key_gpio_ops = {
    .init       = key_gpio_init,
    .deinit     = key_gpio_deinit,
    .read_level = key_gpio_read_level,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int key_gpio_create(key_gpio_t *dev, const char *name,
                    uint8_t gpio_idx)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name        = name;
    dev->base.ops         = &key_gpio_ops;
    dev->base.info        = (key_dev_info_t){
        .vendor = "MCU",
        .model  = "key_gpio",
        .type   = "momentary",
        .iface  = "GPIO",
    };
    dev->base.level       = 0;
    dev->base.state       = KEY_STATE_IDLE;
    dev->base.event       = KEY_EVENT_NONE;
    dev->base.click_count = 0;
    dev->base.ref_tick    = 0;
    dev->base.press_tick  = 0;
    dev->base.hold_tick   = 0;
    dev->base.config      = (key_config_t)KEY_CONFIG_DEFAULT();
    dev->base.callback    = NULL;
    dev->base.callback_arg = NULL;

    dev->gpio_idx    = gpio_idx;
    dev->press_level = 0;   /* init 时读取按下电平 */

    int status = dev->base.ops->init(&dev->base);
    if (status != ERR_OK)
        goto fail;

    status = key_dev_registry_add(&dev->base);
    if (status != ERR_OK)
        goto fail;

    LOG_I("key_gpio '%s' created", name);
    return ERR_OK;

fail:
    /* 注册失败不移除同名设备；当前 GPIO deinit 不释放共享引脚资源。 */
    (void)dev->base.ops->deinit(&dev->base);
    dev->base.ops = NULL;
    dev->base.name = NULL;
    return status;
}
