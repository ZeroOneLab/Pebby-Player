/**
 * @file    din_dev.c
 * @brief   DI 设备 dispatch —— 虚表转发 + 参数校验
 */

#include "din_dev.h"

#define LOG_TAG "din_dev"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include <string.h>

/* ================================================================
 *  din_dev_init
 * ================================================================ */

int din_dev_init(din_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->init)
        return ERR_PARAM;

    return dev->ops->init(dev);
}

/* ================================================================
 *  din_dev_deinit
 * ================================================================ */

int din_dev_deinit(din_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->deinit)
        return ERR_PARAM;

    return dev->ops->deinit(dev);
}

/* ================================================================
 *  din_dev_read（采样一次，更新 state）
 * ================================================================ */

int din_dev_read(din_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->read)
        return ERR_PARAM;

    return dev->ops->read(dev);
}

/* ================================================================
 *  din_dev_get_state
 * ================================================================ */

int din_dev_get_state(din_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->get_state)
        return ERR_PARAM;

    return dev->ops->get_state(dev);
}

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

#define DIN_DEV_REGISTRY_MAX  16

static din_dev_t *s_registry[DIN_DEV_REGISTRY_MAX];
static uint8_t    s_registry_cnt;

int din_dev_registry_add(din_dev_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= DIN_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

din_dev_t* din_dev_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int din_dev_registry_remove(const char *name)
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

uint8_t din_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

din_dev_t* din_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
