/**
 * @file    flash_dev.c
 * @brief   Flash 设备 dispatch —— 虚表转发 + 参数校验
 */

#include "flash_dev.h"

#define LOG_TAG "flash_dev"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include <string.h>

/* ================================================================
 *  flash_dev_init
 * ================================================================ */

int flash_dev_init(flash_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->init)
        return ERR_PARAM;

    return dev->ops->init(dev);
}

/* ================================================================
 *  flash_dev_deinit
 * ================================================================ */

int flash_dev_deinit(flash_dev_t *dev)
{
    if (!dev || !dev->ops)
        return ERR_PARAM;

    if (!dev->ops->deinit)
        return ERR_NOT_SUPPORT;

    return dev->ops->deinit(dev);
}

/* ================================================================
 *  flash_dev_erase
 * ================================================================ */

int flash_dev_erase(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    if (!dev || !dev->ops || !dev->ops->erase)
        return ERR_PARAM;

    if (size == 0) return ERR_OK;

    return dev->ops->erase(dev, addr, size);
}

/* ================================================================
 *  flash_dev_read
 * ================================================================ */

int flash_dev_read(flash_dev_t *dev, uint32_t addr, uint8_t *buf, uint32_t size)
{
    if (!dev || !dev->ops || !dev->ops->read || !buf)
        return ERR_PARAM;

    if (size == 0) return ERR_OK;

    return dev->ops->read(dev, addr, buf, size);
}

/* ================================================================
 *  flash_dev_write
 * ================================================================ */

int flash_dev_write(flash_dev_t *dev, uint32_t addr, const uint8_t *data, uint32_t size)
{
    if (!dev || !dev->ops || !dev->ops->write || !data)
        return ERR_PARAM;

    if (size == 0) return ERR_OK;

    return dev->ops->write(dev, addr, data, size);
}

/* ================================================================
 *  flash_dev_is_erased
 * ================================================================ */

int flash_dev_is_erased(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    if (!dev || !dev->ops || !dev->ops->is_erased)
        return ERR_PARAM;

    if (size == 0) return 1;

    return dev->ops->is_erased(dev, addr, size);
}

/* ================================================================
 *  设备注册表
 * ================================================================ */

#define FLASH_DEV_REGISTRY_MAX  2

static flash_dev_t *s_registry[FLASH_DEV_REGISTRY_MAX];
static uint8_t       s_registry_cnt;

/* 注册 Flash 设备 */
int flash_dev_registry_add(flash_dev_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= FLASH_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

/* 按名称查找 */
flash_dev_t* flash_dev_registry_get(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

/* 注销 Flash 设备 */
int flash_dev_registry_remove(const char *name)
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


