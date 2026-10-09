/**
 * @file    din_gpio.c
 * @brief   GPIO 数字量输入 —— 干接点 / 门磁 / 限位 / 继电器触点
 *
 * 设计说明：
 *   - 仅做 GPIO 输入上拉初始化 + 电平采样 + 逻辑态换算（thin，无状态机）；
 *   - 逻辑态为中性物理量（1=闭合 0=断开），具体解读由应用层决定；
 *   - 通过 bsp 层访问 GPIO，不直接操作芯片寄存器。
 */

#include "din_dev.h"

#include "common.h"
#include "error_code.h"
#include "bsp_gpio.h"

/* ================================================================
 *  ops 实现
 * ================================================================ */

static int din_gpio_init(din_dev_t *base)
{
    din_gpio_t *dev = container_of(base, din_gpio_t, base);

    /* 读取闭合电平（由硬件电路决定） */
    if (bsp_gpio_get_active_level(dev->gpio_idx, &base->closed_level) != ERR_OK)
        return ERR_HW;

    /* 输入 + 内部上拉（接线：一端接 GPIO，一端接地；闭合/断开决定电平） */
    return bsp_gpio_init(dev->gpio_idx);
}

static int din_gpio_deinit(din_dev_t *base)
{
    UNUSED(base);
    return ERR_OK;
}

static int din_gpio_read(din_dev_t *base)
{
    din_gpio_t *dev = container_of(base, din_gpio_t, base);

    /* 逻辑态：闭合 = 读到电平 == closed_level；否则为断开 */
    uint8_t raw;
    if (bsp_gpio_read(dev->gpio_idx, &raw) != ERR_OK)
        return ERR_IO;
    base->state = (raw == base->closed_level) ? 1 : 0;
    return ERR_OK;
}

static int din_gpio_get_state(din_dev_t *base)
{
    return base->state;
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const din_dev_ops_t s_din_gpio_ops = {
    .init       = din_gpio_init,
    .deinit     = din_gpio_deinit,
    .read       = din_gpio_read,
    .get_state  = din_gpio_get_state,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int din_gpio_create(din_gpio_t *dev, const char *name,
                    uint8_t gpio_idx)
{
    if (!dev || !name)
        return ERR_PARAM;

    dev->base.name         = name;
    dev->base.ops          = &s_din_gpio_ops;
    dev->base.state        = 0;
    dev->base.closed_level = 0;   /* init 时读取闭合电平 */
    dev->gpio_idx          = gpio_idx;

    /* 初始化输入上拉 */
    din_gpio_init(&dev->base);

    /* 登记到全局注册表，供 din_dev_registry_find 按名查找 */
    int ret = din_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        return ret;
    }
    return ERR_OK;
}
