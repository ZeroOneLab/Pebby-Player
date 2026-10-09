/**
 * @file    sd_dev.c
 * @brief   SD 卡设备 dispatch —— 虚表转发 + 参数校验
 */

#include "sd_dev.h"

#define LOG_TAG "sd_dev"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include <string.h>

/* ================================================================
 *  sd_dev_init
 * ================================================================ */

int sd_dev_init(sd_dev_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->init)
        return ERR_PARAM;

    return dev->ops->init(dev);
}

/* ================================================================
 *  sd_dev_deinit
 * ================================================================ */

int sd_dev_deinit(sd_dev_t *dev)
{
    if (!dev || !dev->ops)
        return ERR_PARAM;

    if (!dev->ops->deinit)
        return ERR_NOT_SUPPORT;

    return dev->ops->deinit(dev);
}

/* ================================================================
 *  sd_dev_read_blocks
 * ================================================================ */

int sd_dev_read_blocks(sd_dev_t *dev, uint8_t *buf, uint32_t block_addr,
                       uint32_t block_count)
{
    if (!dev || !dev->ops || !dev->ops->read_blocks || !buf)
        return ERR_PARAM;

    if (block_count == 0) return ERR_OK;

    return dev->ops->read_blocks(dev, buf, block_addr, block_count);
}

/* ================================================================
 *  sd_dev_write_blocks
 * ================================================================ */

int sd_dev_write_blocks(sd_dev_t *dev, const uint8_t *buf, uint32_t block_addr,
                        uint32_t block_count)
{
    if (!dev || !dev->ops || !dev->ops->write_blocks || !buf)
        return ERR_PARAM;

    if (block_count == 0) return ERR_OK;

    return dev->ops->write_blocks(dev, buf, block_addr, block_count);
}

/* ================================================================
 *  sd_dev_is_available
 * ================================================================ */

int sd_dev_is_available(sd_dev_t *dev)
{
    if (!dev || !dev->ops)
        return ERR_NOT_READY;

    if (!dev->ops->is_available)
        return ERR_OK;   /* 不可插拔设备默认始终可用 */

    return dev->ops->is_available(dev);
}

/* ================================================================
 *  设备注册表
 * ================================================================ */

#define SD_DEV_REGISTRY_MAX  2

static sd_dev_t *s_registry[SD_DEV_REGISTRY_MAX];
static uint8_t   s_registry_cnt;

/* 注册 SD 设备 */
int sd_dev_registry_add(sd_dev_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= SD_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

/* 按名称查找 */
sd_dev_t* sd_dev_registry_get(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

/* 注销 SD 设备 */
int sd_dev_registry_remove(const char *name)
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
