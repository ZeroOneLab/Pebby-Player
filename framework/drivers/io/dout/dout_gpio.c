/**
 * @file    dout_gpio.c
 * @brief   GPIO 数字量输出 —— 继电器 / 普通 MOS 管
 */

#include "dout_dev.h"

#define LOG_TAG "dout_gpio"
#include "log_svc.h"
#include "common.h"
#include "error_code.h"

#include "bsp_gpio.h"

/* ================================================================
 *  ops 实现
 * ================================================================ */

static int dout_gpio_init(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    dout_gpio_t *dev = container_of(base, dout_gpio_t, base);
    /* 读取有效电平（由硬件电路决定） */
    if (bsp_gpio_get_active_level(dev->gpio_idx, &base->on_level) != ERR_OK)
        return ERR_HW;
    return bsp_gpio_init(dev->gpio_idx);
}

static int dout_gpio_deinit(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    dout_gpio_t *dev = container_of(base, dout_gpio_t, base);
    UNUSED(dev);
    return ERR_OK;
}

static int dout_gpio_on(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;

    dout_gpio_t *dev = container_of(base, dout_gpio_t, base);
    int rc = bsp_gpio_write(dev->gpio_idx, base->on_level);
    if (rc != ERR_OK) return rc;
    base->state = 1;
    return ERR_OK;
}

static int dout_gpio_off(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;

    dout_gpio_t *dev = container_of(base, dout_gpio_t, base);
    int rc = bsp_gpio_write(dev->gpio_idx, !base->on_level);
    if (rc != ERR_OK) return rc;
    base->state = 0;
    return ERR_OK;
}

static int dout_gpio_toggle(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;

    if (base->state)
        return dout_gpio_off(base);
    else
        return dout_gpio_on(base);
}

static int dout_gpio_get_state(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    return base->state;
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const dout_dev_ops_t s_gpio_ops = {
    .init         = dout_gpio_init,
    .deinit       = dout_gpio_deinit,
    .on           = dout_gpio_on,
    .off          = dout_gpio_off,
    .toggle       = dout_gpio_toggle,
    .set_duty     = NULL,      /* GPIO 型不支持 PWM */
    .set_duty_raw = NULL,      /* GPIO 型不支持 PWM */
    .get_state    = dout_gpio_get_state,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int dout_gpio_create(dout_gpio_t *dev, const char *name,
                     uint8_t gpio_idx)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name     = name;
    dev->base.ops      = &s_gpio_ops;
    dev->base.state    = 0;
    dev->base.on_level = 0;   /* init 时读取有效电平 */
    dev->base.type     = DOUT_TYPE_GPIO;
    dev->gpio_idx      = gpio_idx;

    /* 初始化状态：关断 */
    dev->base.ops->init(&dev->base);
    dev->base.ops->off(&dev->base);

    /* 自动登记到全局注册表，供 dout_dev_registry_find 按名查找 */
    int ret = dout_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("dout_gpio '%s' created", name);
    return ERR_OK;
}
