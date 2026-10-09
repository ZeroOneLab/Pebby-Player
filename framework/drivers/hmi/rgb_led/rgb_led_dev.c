/**
 * @file    rgb_led_dev.c
 * @brief   RGB 彩灯 dispatch —— 虚表转发 + 参数校验 + 全局注册表
 */

#include "rgb_led_dev.h"

#define LOG_TAG "rgb_led"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"
#include "os_svc.h"

#include <string.h>

#define RGB_LED_LOCK_TIMEOUT_MS  1000u   /**< update 获取互斥锁的超时（ms），须大于单帧发送耗时 */

/* ================================================================
 *  Dispatch
 * ================================================================ */

int rgb_led_set_pixel(rgb_led_t *led, uint16_t idx, uint32_t rgb)
{
    if (!led || !led->ops || !led->ops->set_pixel)
        return ERR_PARAM;

    return led->ops->set_pixel(led, idx, rgb);
}

int rgb_led_set_brightness(rgb_led_t *led, uint16_t idx, uint16_t per_mille)
{
    if (!led || !led->ops || !led->ops->set_brightness)
        return ERR_PARAM;

    if (per_mille > 1000)
        return ERR_PARAM;

    return led->ops->set_brightness(led, idx, per_mille);
}

int rgb_led_set_all_brightness(rgb_led_t *led, uint16_t per_mille)
{
    if (!led)
        return ERR_PARAM;

    if (per_mille > 1000)
        return ERR_PARAM;

    int ret = ERR_OK;
    for (uint16_t i = 0; i < led->led_num; i++) {
        int r = rgb_led_set_brightness(led, i, per_mille);
        if (r != ERR_OK)
            ret = r;
    }
    return ret;
}

int rgb_led_fill(rgb_led_t *led, uint32_t rgb)
{
    if (!led)
        return ERR_PARAM;

    int ret = ERR_OK;
    for (uint16_t i = 0; i < led->led_num; i++) {
        int r = rgb_led_set_pixel(led, i, rgb);
        if (r != ERR_OK)
            ret = r;
    }
    return ret;
}

int rgb_led_clear(rgb_led_t *led)
{
    return rgb_led_fill(led, 0x000000u);
}

/* 刷新显示：整段（等忙 → 渲染 → 下发）持锁，避免多任务交错破坏 DMA 渲染缓冲 */
int rgb_led_update(rgb_led_t *led)
{
    int ret;

    if (!led || !led->ops || !led->ops->update)
        return ERR_PARAM;

    /* 未建锁的实现降级为不串行化 */
    if (led->lock == NULL)
        return led->ops->update(led);

    if (os_svc_mutex_lock(led->lock, RGB_LED_LOCK_TIMEOUT_MS) != ERR_OK)
        return ERR_BUSY;

    ret = led->ops->update(led);

    os_svc_mutex_unlock(led->lock);
    return ret;
}

/* ================================================================
 *  全局注册表
 * ================================================================ */

#define RGB_LED_REGISTRY_MAX  8

static rgb_led_t *s_registry[RGB_LED_REGISTRY_MAX];
static uint8_t    s_registry_cnt;

int rgb_led_registry_add(rgb_led_t *led)
{
    if (!led)
        return ERR_PARAM;

    if (s_registry_cnt >= RGB_LED_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = led;
    return ERR_OK;
}

rgb_led_t* rgb_led_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int rgb_led_registry_remove(const char *name)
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

uint8_t rgb_led_registry_get_count(void)
{
    return s_registry_cnt;
}

rgb_led_t* rgb_led_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
