/**
 * @file    dout_pwm.c
 * @brief   PWM 数字量输出
 */

#include "dout_dev.h"

#define LOG_TAG "dout_pwm"
#include "log_svc.h"
#include "common.h"
#include "error_code.h"

#include "bsp_pwm.h"

/* ================================================================
 *  ops 实现
 * ================================================================ */

static int dout_pwm_init(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    dout_pwm_t *dev = container_of(base, dout_pwm_t, base);
    return bsp_pwm_init(dev->pwm_ch);
}

static int dout_pwm_deinit(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    dout_pwm_t *dev = container_of(base, dout_pwm_t, base);
    return bsp_pwm_stop(dev->pwm_ch);
}

static int dout_pwm_set_duty(dout_dev_t *base, uint16_t per_mille)
{
    if (!base) return ERR_PARAM;

    dout_pwm_t *dev = container_of(base, dout_pwm_t, base);
    /* 千分比 0-1000 → 底层满量程（四舍五入，减小量化误差） */
    uint16_t duty = (uint16_t)(((uint32_t)per_mille * dev->duty_max + 500u) / 1000u);

    /* 非零占空比：自动启动 PWM（幂等，已在运行无副作用）。
     * 这样应用层只需 set_duty 即可输出，无需先 on()。 */
    int ret = ERR_OK;

    ret = bsp_pwm_set_duty(dev->pwm_ch, duty);
    if (ret == ERR_OK)
        base->state = per_mille;   /* 当前输出值 = 千分比 */

    if (per_mille > 0)
        ret = bsp_pwm_start(dev->pwm_ch);
    else
        ret = bsp_pwm_stop(dev->pwm_ch);
    if (ret != ERR_OK)
        return ret;

    return ret;
}

static int dout_pwm_set_duty_raw(dout_dev_t *base, uint16_t raw)
{
    if (!base) return ERR_PARAM;

    dout_pwm_t *dev = container_of(base, dout_pwm_t, base);
    /* 原始量程：0~duty_max，不缩放直接透传（满量程语义由创建时 duty_max 决定） */
    if (raw > dev->duty_max)
        return ERR_PARAM;

    int ret = ERR_OK;

    ret = bsp_pwm_set_duty(dev->pwm_ch, raw);
    if (ret == ERR_OK)
        /* 原始量程 → 千分比（四舍五入），state 统一存千分比 */
        base->state = (uint16_t)(((uint32_t)raw * 1000u + dev->duty_max / 2u) / dev->duty_max);

    if (raw > 0)
        ret = bsp_pwm_start(dev->pwm_ch);
    else
        ret = bsp_pwm_stop(dev->pwm_ch);
    if (ret != ERR_OK)
        return ret;

    return ret;
}

static int dout_pwm_on(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    return dout_pwm_set_duty(base, 1000);   /* 全通 */
}

static int dout_pwm_off(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    return dout_pwm_set_duty(base, 0);
}

static int dout_pwm_toggle(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;

    if (base->state)
        return dout_pwm_off(base);
    else
        return dout_pwm_on(base);
}

static int dout_pwm_get_state(dout_dev_t *base)
{
    if (!base) return ERR_PARAM;
    return base->state;   /* 千分比 0~1000（非零即开） */
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const dout_dev_ops_t s_pwm_ops = {
    .init         = dout_pwm_init,
    .deinit       = dout_pwm_deinit,
    .on           = dout_pwm_on,
    .off          = dout_pwm_off,
    .toggle       = dout_pwm_toggle,
    .set_duty     = dout_pwm_set_duty,
    .set_duty_raw = dout_pwm_set_duty_raw,
    .get_state    = dout_pwm_get_state,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int dout_pwm_create(dout_pwm_t *dev, const char *name, uint8_t pwm_ch)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name     = name;
    dev->base.ops      = &s_pwm_ops;
    dev->base.state    = 0;
    dev->base.type     = DOUT_TYPE_PWM;
    dev->pwm_ch        = pwm_ch;
    dev->duty_max      = 0;

    /* 满量程与有效电平极性均为通道级固定配置：从 bsp 通道表读取 */
    if (bsp_pwm_get_duty_max(pwm_ch, &dev->duty_max) != ERR_OK) {
        LOG_E("dout_pwm '%s': channel %u not configured", name, pwm_ch);
        return ERR_PARAM;
    }
    (void)bsp_pwm_get_on_level(pwm_ch, &dev->base.on_level);

    /* 初始化 → 关断（硬件绑定与使用参数由底层通道表决定） */
    dev->base.ops->init(&dev->base);
    dev->base.ops->off(&dev->base);

    /* 自动登记到全局注册表，供 dout_dev_registry_find 按名查找 */
    int ret = dout_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("dout_pwm '%s' created (ch%u, duty_max=%u)", name, pwm_ch, dev->duty_max);
    return ERR_OK;
}
