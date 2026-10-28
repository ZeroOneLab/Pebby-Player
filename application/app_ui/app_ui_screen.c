/**
 * @file    app_ui_screen.c
 * @brief   屏幕亮度与显示开关策略
 *
 * 以物理按键活动作为空闲计时基准：
 *   ACTIVE -> DIMMED（暗屏时间到）
 *   ACTIVE/DIMMED -> OFF（熄屏时间到）
 * 任意按键恢复亮度；OFF 状态第一次按键只唤醒，由按键端口等待松开。
 */

#include "app_ui_screen.h"

#include "app_config.h"
#include "app_ui_system.h"
#include "lcd_driver.h"
#include "lcd_wegui_driver.h"
#include "os_svc.h"
#include "wegui_4key_port.h"

#define LOG_TAG "app_ui_screen"
#include "log_svc.h"

typedef enum {
    SCREEN_ACTIVE = 0,
    SCREEN_DIMMED,
    SCREEN_OFF,
} screen_state_t;

static screen_state_t s_state;
static uint32_t s_last_input_ms;
static uint8_t s_prev_any;

static uint8_t screen_current_brightness(void)
{
    int32_t value = wegui.setting.brightness;

    if (value < 0) value = 0;
    if (value > 255) value = 255;
    return (uint8_t)value;
}

static uint8_t screen_dim_target(void)
{
    int32_t value = g_app_sys_dim_brightness;

    if (value < 1) value = 1;
    if (value > 255) value = 255;
    return (uint8_t)value;
}

/* 恢复用户保存的亮度；从 OFF 返回时先写对比度再打开显示。 */
static void screen_restore(void)
{
    uint8_t was_off = s_state == SCREEN_OFF ? 1u : 0u;

    lcd_set_bright(screen_current_brightness());
    if (was_off) {
        lcd_display_on();
        LOG_I("display on, brightness=%u", (unsigned)screen_current_brightness());
    }
    s_state = SCREEN_ACTIVE;
}

/* 降亮只改硬件对比度，不写 wegui.setting.brightness。 */
static void screen_dim(void)
{
    uint8_t current = screen_current_brightness();
    uint8_t target = screen_dim_target();

    if (target > current) target = current;
    lcd_set_bright(target);
    s_state = SCREEN_DIMMED;
    LOG_I("dim, brightness=%u", (unsigned)target);
}

static void screen_off(void)
{
    lcd_display_off();
    s_state = SCREEN_OFF;
    LOG_I("display off");
}

/* 门禁返回 1 时按键端口消费本轮输入并等待全部松开。 */
static uint8_t screen_input_gate(uint8_t any_pressed)
{
    if (s_state == SCREEN_OFF) {
        if (!any_pressed) {
            s_prev_any = 0u;
            return 0u;
        }
        if (!s_prev_any) {
            s_last_input_ms = os_svc_get_tick_ms();
            screen_restore();
        }
        s_prev_any = 1u;
        return 1u;
    }

    if (any_pressed) {
        s_last_input_ms = os_svc_get_tick_ms();
        if (s_state == SCREEN_DIMMED) screen_restore();
    }
    s_prev_any = any_pressed ? 1u : 0u;
    return 0u;
}

void app_ui_screen_init(void)
{
    s_state = SCREEN_ACTIVE;
    s_last_input_ms = os_svc_get_tick_ms();
    s_prev_any = 0u;
    wegui_set_input_gate(screen_input_gate);
}

uint8_t app_ui_screen_is_on(void)
{
    return s_state != SCREEN_OFF ? 1u : 0u;
}

void app_ui_screen_tick(uint32_t now_ms)
{
    uint32_t elapsed;
    uint32_t dim_ms;
    uint32_t off_ms;
    int32_t dim_minutes = g_app_sys_dim_minutes;
    int32_t off_minutes = g_app_sys_off_minutes;

    if (s_state == SCREEN_OFF) return;

    if (dim_minutes < 0) dim_minutes = 0;
    if (off_minutes < 0) off_minutes = 0;
    if (dim_minutes > (int32_t)APP_UI_SCREEN_DIM_MAX_MINUTES)
        dim_minutes = (int32_t)APP_UI_SCREEN_DIM_MAX_MINUTES;
    if (off_minutes > (int32_t)APP_UI_SCREEN_OFF_MAX_MINUTES)
        off_minutes = (int32_t)APP_UI_SCREEN_OFF_MAX_MINUTES;

    if (dim_minutes == 0 && off_minutes == 0) {
        if (s_state != SCREEN_ACTIVE) screen_restore();
        return;
    }

    elapsed = now_ms - s_last_input_ms;
    dim_ms = (uint32_t)dim_minutes * 60000u;
    off_ms = (uint32_t)off_minutes * 60000u;

    /* 熄屏点优先；两者都设置但先后无效时不执行降亮。 */
    if (off_minutes > 0 && elapsed >= off_ms) {
        screen_off();
        return;
    }
    if (s_state == SCREEN_ACTIVE && dim_minutes > 0 &&
        (off_minutes == 0 || dim_ms < off_ms) && elapsed >= dim_ms) {
        screen_dim();
    }
}
