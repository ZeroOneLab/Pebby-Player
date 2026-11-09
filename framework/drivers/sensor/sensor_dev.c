/**
 * @file    sensor_dev.c
 * @brief   传感器设备驱动抽象层实现 —— 虚表转发 + 参数校验
 */

#include "sensor_dev.h"

#define LOG_TAG "sensor_dev"

#include "log_svc.h"
#include "error_code.h"

#include <string.h>

/* ================================================================
 *  核心 API —— thin dispatch
 *
 *  设计原则：
 *    - 仅做参数校验 + 转发，不包含状态机/错误计数/恢复逻辑
 *    - 所有生命周期管理由 sensor_svc 服务层负责
 * ================================================================ */

int sensor_dev_init(sensor_dev_base_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->init) return ERR_PARAM;

    return dev->ops->init(dev);
}

int sensor_dev_deinit(sensor_dev_base_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->deinit) return ERR_PARAM;

    return dev->ops->deinit(dev);
}

int sensor_dev_read(sensor_dev_base_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->read) return ERR_NOT_SUPPORT;

    return dev->ops->read(dev);
}

int sensor_dev_channel_get(sensor_dev_base_t *dev, sensor_dev_channel_t ch, void *val)
{
    if (!dev)   return ERR_PARAM;
    if (!val)   return ERR_PARAM;
    if (!dev->ops)         return ERR_PARAM;
    if (!dev->ops->channel_get) return ERR_NOT_SUPPORT;

    return dev->ops->channel_get(dev, ch, val);
}

const sensor_dev_info_t *sensor_dev_get_info(sensor_dev_base_t *dev)
{
    if (!dev) return NULL;
    return &dev->info;
}

/* ================================================================
 *  设备注册表（增/删/查）
 * ================================================================ */

#define SENSOR_DEV_REGISTRY_MAX  8   /**< 设备注册表容量，当前使用 2 个 */

static sensor_dev_base_t *s_registry[SENSOR_DEV_REGISTRY_MAX];
static uint8_t             s_registry_cnt;

int sensor_dev_registry_add(sensor_dev_base_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= SENSOR_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

sensor_dev_base_t* sensor_dev_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int sensor_dev_registry_remove(const char *name)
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

uint8_t sensor_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

sensor_dev_base_t* sensor_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
