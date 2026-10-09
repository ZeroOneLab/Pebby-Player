/**
 * @file    stepper.c
 * @brief   步进电机驱动抽象层实现
 *
 * 设计原则：
 *   - 仅做参数校验 + 转发，不包含状态机/错误计数/恢复逻辑；
 *   - 位置/使能等公共字段由基类统一维护；
 *   - 具体型号通过 stepper_ops_t 虚表注册行为。
 */

#include "stepper_dev.h"

#define LOG_TAG "stepper"

#include "log_svc.h"
#include "error_code.h"

#include <string.h>

/* ================================================================
 *  核心 API —— thin dispatch
 * ================================================================ */

int stepper_dev_init(stepper_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->init) return ERR_PARAM;

    return dev->ops->init(dev);
}

int stepper_dev_deinit(stepper_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->deinit) return ERR_PARAM;

    return dev->ops->deinit(dev);
}

int stepper_dev_enable(stepper_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->enable) return ERR_NOT_SUPPORT;

    return dev->ops->enable(dev);
}

int stepper_dev_disable(stepper_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->disable) return ERR_NOT_SUPPORT;

    return dev->ops->disable(dev);
}

int stepper_dev_step(stepper_t *dev, int32_t steps)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->step) return ERR_NOT_SUPPORT;

    return dev->ops->step(dev, steps);
}

int stepper_dev_angle(stepper_t *dev, float deg)
{
    if (!dev)                return ERR_PARAM;
    if (dev->steps_per_rev == 0) return ERR_PARAM;

    /* 角度 → 步数：steps = deg / 360 × 每圈步数（向下取整） */
    int32_t steps = (int32_t)(deg * (float)dev->steps_per_rev / 360.0f);
    return stepper_dev_step(dev, steps);
}

int stepper_dev_stop(stepper_t *dev)
{
    if (!dev)       return ERR_PARAM;
    if (!dev->ops)  return ERR_PARAM;
    if (!dev->ops->stop) return ERR_NOT_SUPPORT;

    return dev->ops->stop(dev);
}

int32_t stepper_dev_get_position(stepper_t *dev)
{
    if (!dev) return 0;
    return dev->position;
}

int stepper_dev_reset_position(stepper_t *dev)
{
    if (!dev) return ERR_PARAM;
    if (dev->state == STEPPER_STATE_RUNNING) return ERR_BUSY;

    dev->position = 0;
    return ERR_OK;
}

int stepper_dev_is_running(stepper_t *dev)
{
    if (!dev) return 0;
    return (dev->state == STEPPER_STATE_RUNNING) ? 1 : 0;
}

/* ================================================================
 *  设备注册表（增/删/查）
 * ================================================================ */

#define STEPPER_REGISTRY_MAX  8

static stepper_t *s_registry[STEPPER_REGISTRY_MAX];
static uint8_t    s_registry_cnt;

int stepper_dev_registry_add(stepper_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= STEPPER_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

int stepper_dev_registry_remove(const char *name)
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

uint8_t stepper_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

stepper_t *stepper_dev_registry_find(const char *name)
{
    if (!name) return NULL;

    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

stepper_t *stepper_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;

    return s_registry[index];
}
