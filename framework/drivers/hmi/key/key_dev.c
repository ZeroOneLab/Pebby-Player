/**
 * @file    key.c
 * @brief   按键驱动抽象层实现 —— 基类 + 事件分发
 */

#include "key_dev.h"

#define LOG_TAG "key"

#include "log_svc.h"
#include "error_code.h"

#include <string.h>

/* ================================================================
 *  内部辅助
 * ================================================================ */

static void key_emit_event(key_base_t *key, key_event_t event)
{
    key->event = event;
    if (key->callback)
        key->callback(key, event, key->callback_arg);
}

/* ================================================================
 *  公共 API
 * ================================================================ */

int key_set_config(key_base_t *key, const key_config_t *config)
{
    if (!key || !config)
        return ERR_PARAM;

    key->config = *config;
    return ERR_OK;
}

int key_set_callback(key_base_t *key, key_callback_t cb, void *arg)
{
    if (!key)
        return ERR_PARAM;

    key->callback     = cb;
    key->callback_arg = arg;
    return ERR_OK;
}

key_event_t key_get_event(key_base_t *key)
{
    if (!key)
        return KEY_EVENT_NONE;

    key_event_t e = key->event;
    key->event = KEY_EVENT_NONE;
    return e;
}

int key_is_pressed(key_base_t *key)
{
    if (!key)
        return 0;

    return key->level;
}

int key_is_hold(key_base_t *key)
{
    if (!key)
        return 0;

    return key->state == KEY_STATE_HOLD;
}

void key_scan(key_base_t *key, uint32_t tick_ms)
{
    if (!key || !key->ops || !key->ops->read_level)
        return;

    int raw_level = key->ops->read_level(key);
    int pressed   = raw_level > 0;

    key->level = (uint8_t)(pressed ? 1 : 0);

    switch (key->state) {

    /* ---- 空闲：检测到按下 → 进入消抖 ---- */
    case KEY_STATE_IDLE:
        if (pressed) {
            key->state    = KEY_STATE_DEBOUNCE;
            key->ref_tick = tick_ms;
        }
        break;

    /* ---- 消抖：抖动滤除 / 确认按下 ---- */
    case KEY_STATE_DEBOUNCE:
        if (!pressed) {
            key->state = KEY_STATE_IDLE;        /* 抖动，丢弃 */
            break;
        }
        if (tick_ms - key->ref_tick >= key->config.debounce_ms) {
            key->state       = KEY_STATE_PRESS;
            key->press_tick  = tick_ms;
            key->click_count++;
            key_emit_event(key, KEY_EVENT_PRESS);
        }
        break;

    /* ---- 按下：等待释放 / 长按超时 ---- */
    case KEY_STATE_PRESS:
        if (!pressed) {                         /* 释放 */
            key_emit_event(key, KEY_EVENT_RELEASE);
            if (key->click_count >= 2) {
                key->state       = KEY_STATE_IDLE;
                key->click_count = 0;
                key_emit_event(key, KEY_EVENT_DOUBLE_CLICK);
            } else {
                key->state    = KEY_STATE_RELEASE_WAIT;
                key->ref_tick = tick_ms;
            }
            break;
        }
        if (tick_ms - key->press_tick >= key->config.long_press_ms) {
            key->state     = KEY_STATE_HOLD;
            key->hold_tick = tick_ms;
            key_emit_event(key, KEY_EVENT_LONG_PRESS);
        }
        break;

    /* ---- 长按保持：连发 / 释放 ---- */
    case KEY_STATE_HOLD:
        if (!pressed) {
            key->state       = KEY_STATE_IDLE;
            key->click_count = 0;
            key_emit_event(key, KEY_EVENT_RELEASE);
            break;
        }
        if (tick_ms - key->hold_tick >= key->config.repeat_interval_ms) {
            key->hold_tick = tick_ms;
            key_emit_event(key, KEY_EVENT_REPEAT);
        }
        break;

    /* ---- 释放等待：双击判定 ---- */
    case KEY_STATE_RELEASE_WAIT:
        if (pressed) {                          /* 第二次按下 */
            key->state       = KEY_STATE_PRESS;
            key->press_tick  = tick_ms;
            key->click_count = 2;
            key_emit_event(key, KEY_EVENT_PRESS);
            break;
        }
        if (tick_ms - key->ref_tick >= key->config.double_click_ms) {
            key->state       = KEY_STATE_IDLE;
            key->click_count = 0;
            key_emit_event(key, KEY_EVENT_CLICK);
        }
        break;

    default:
        key->state = KEY_STATE_IDLE;
        break;
    }
}

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

#define KEY_REGISTRY_MAX  8u   /**< 注册表容量 */

static key_base_t *s_registry[KEY_REGISTRY_MAX];   /**< 注册表：设备指针数组 */

int key_dev_registry_add(key_base_t *key)
{
    if (!key || !key->name) return ERR_PARAM;

    for (uint8_t i = 0; i < KEY_REGISTRY_MAX; i++) {
        if (s_registry[i] == NULL) {
            s_registry[i] = key;
            return ERR_OK;
        }
    }
    return ERR_FULL;
}

int key_dev_registry_remove(const char *name)
{
    if (!name) return ERR_PARAM;

    for (uint8_t i = 0; i < KEY_REGISTRY_MAX; i++) {
        if (s_registry[i] && strcmp(s_registry[i]->name, name) == 0) {
            s_registry[i] = NULL;
            return ERR_OK;
        }
    }
    return ERR_NOT_FOUND;
}

uint8_t key_dev_registry_get_count(void)
{
    uint8_t count = 0;

    for (uint8_t i = 0; i < KEY_REGISTRY_MAX; i++) {
        if (s_registry[i]) count++;
    }
    return count;
}

key_base_t *key_dev_registry_find(const char *name)
{
    if (!name) return NULL;

    for (uint8_t i = 0; i < KEY_REGISTRY_MAX; i++) {
        if (s_registry[i] && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}
