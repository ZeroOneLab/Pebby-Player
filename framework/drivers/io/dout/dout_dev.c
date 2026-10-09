/**
 * @file    dout_dev.c
 * @brief   DO 设备 dispatch —— 虚表转发 + 参数校验
 */

#include "dout_dev.h"

#define LOG_TAG "dout_dev"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include <string.h>

/* ================================================================
 *  dout_dev_on
 * ================================================================ */

int dout_dev_on(dout_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->on)
        return ERR_PARAM;

    return dev->ops->on(dev);
}

/* ================================================================
 *  dout_dev_off
 * ================================================================ */

int dout_dev_off(dout_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->off)
        return ERR_PARAM;

    return dev->ops->off(dev);
}

/* ================================================================
 *  dout_dev_toggle
 * ================================================================ */

int dout_dev_toggle(dout_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->toggle)
        return ERR_PARAM;

    return dev->ops->toggle(dev);
}

/* ================================================================
 *  dout_dev_set_duty
 * ================================================================ */

int dout_dev_set_duty(dout_dev_t *dev, uint16_t per_mille)
{
    if (!dev || !dev->ops)
        return ERR_PARAM;

    if (!dev->ops->set_duty)
        return ERR_NOT_SUPPORT;

    if (per_mille > 1000)
        return ERR_PARAM;

    return dev->ops->set_duty(dev, per_mille);
}

/* ================================================================
 *  dout_dev_set_duty_raw
 * ================================================================ */

int dout_dev_set_duty_raw(dout_dev_t *dev, uint16_t raw)
{
    if (!dev || !dev->ops)
        return ERR_PARAM;

    if (!dev->ops->set_duty_raw)
        return ERR_NOT_SUPPORT;

    return dev->ops->set_duty_raw(dev, raw);
}

/* ================================================================
 *  dout_dev_get_state
 * ================================================================ */

int dout_dev_get_state(dout_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->get_state)
        return ERR_PARAM;

    return dev->ops->get_state(dev);
}

/* ================================================================
 *  全局注册表
 * ================================================================ */

#define DOUT_DEV_REGISTRY_MAX  16

static dout_dev_t *s_registry[DOUT_DEV_REGISTRY_MAX];
static uint8_t     s_registry_cnt;

int dout_dev_registry_add(dout_dev_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= DOUT_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

dout_dev_t* dout_dev_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int dout_dev_registry_remove(const char *name)
{
    if (!name)
        return ERR_PARAM;

    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            s_registry[i] = s_registry[--s_registry_cnt];
            return ERR_OK;
        }
    }
    return ERR_NOT_FOUND;
}

uint8_t dout_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

dout_dev_t* dout_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
