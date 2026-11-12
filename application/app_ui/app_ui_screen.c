/**
 * @file    app_ui_screen.c
 * @brief   屏幕空闲状态、熄屏预提示和按键唤醒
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

#define SCREEN_NOTICE_MS       5000u /**< 自动熄屏前的提示窗口，毫秒 */
#define SCREEN_NOTICE_LATE_MS  100u   /**< 固定 5 秒文案允许的起点延迟，毫秒 */

typedef enum {
    SCREEN_ACTIVE = 0,
    SCREEN_DIMMED,
    SCREEN_NOTICE,
    SCREEN_OFF,
} screen_state_t;

static screen_state_t s_state;
static uint32_t s_last_input_ms;
/* 保留按住边沿，防止触发手动熄屏的同一次按住再次唤醒。 */
static uint8_t s_prev_any;
static uint8_t s_notice_late;

/* 叠加预提示，保留原消息和滑条的内容、编辑值及回调。 */
static uint8_t screen_draw_notice(void)
{
    char *text;
    int16_t width, height, x, y;

    if (s_state != SCREEN_NOTICE) return 0u;
    if (wegui.setting.language == zh_CN)
        text = s_notice_late ? "即将熄屏\n按任意键取消" : "5秒后熄屏\n按任意键取消";
    else
        text = s_notice_late ? "Screen off soon\nAny key cancels" :
                               "Screen off in 5s\nAny key cancels";

    width = (int16_t)(lcd_get_utf8_string_xlen(text) + 8);
    height = (int16_t)(lcd_driver.fonts_ASCII->high * 2u + 8u);
    x = (int16_t)((SCREEN_WIDTH - width) / 2);
    y = (int16_t)((SCREEN_HIGH - height) / 2);
    lcd_set_driver_mode(write_0);
    lcd_fill_rbox(x, y, (int16_t)(x + width), (int16_t)(y + height), 3);
    lcd_set_driver_mode(write_1);
    lcd_draw_rbox(x, y, (int16_t)(x + width), (int16_t)(y + height), 3);
    lcd_draw_utf8_string((int16_t)(x + 4), (int16_t)(y + 4), text);
    return 1u;
}

static uint8_t screen_current_brightness(void)
{
    int32_t value = wegui.setting.brightness;

    if (value < 1) value = 1;
    if (value > 255) value = 255;
    return (uint8_t)value;
}

/* 恢复用户亮度并请求背景重绘；熄屏唤醒时先写对比度再开显示。 */
static void screen_restore(void)
{
    uint8_t was_off = s_state == SCREEN_OFF ? 1u : 0u;

    lcd_set_bright(screen_current_brightness());
    if (was_off) {
        lcd_display_on();
        LOG_I("display on, brightness=%u", (unsigned)screen_current_brightness());
    }
    s_state = SCREEN_ACTIVE;
    wegui.redraw = 1u;
}

/* 降亮只改硬件对比度，不写 wegui.setting.brightness。 */
static void screen_dim(void)
{
    uint8_t current = screen_current_brightness();
    uint8_t target = APP_UI_SCREEN_DIM_BRIGHTNESS;

    if (target > current) target = current;
    lcd_set_bright(target);
    s_state = SCREEN_DIMMED;
    LOG_I("dim, brightness=%u", (unsigned)target);
}

static void screen_off(void)
{
    /* 清除面板中的预提示，避免唤醒时短暂显示上一轮提示。 */
    if (s_state == SCREEN_NOTICE) {
        lcd_clear_gram();
        while (LCD_Refresh() != 0u) {}
    }
    lcd_display_off();
    s_state = SCREEN_OFF;
    wegui.redraw = 1u;
    LOG_I("display off");
}

/* 返回 1 时拦截本轮输入，由按键端口等待所有按键松开后再接收操作。 */
static uint8_t screen_input_gate(uint8_t any_pressed)
{
    uint32_t now_ms = os_svc_get_tick_ms();

    if (s_state != SCREEN_ACTIVE) {
        if (!any_pressed) {
            s_prev_any = 0u;
            app_ui_screen_tick(now_ms);
            return 0u;
        }
        if (!s_prev_any) {
            s_last_input_ms = now_ms;
            screen_restore();
        }
        s_prev_any = 1u;
        return 1u;
    }

    if (any_pressed) s_last_input_ms = now_ms;
    s_prev_any = any_pressed ? 1u : 0u;
    /* 先记录本轮按键活动，再判断截止时间，避免临界点先熄再亮。 */
    app_ui_screen_tick(now_ms);
    return 0u;
}

/* 初始化空闲计时，并注册按键门禁和预提示绘制回调。 */
void app_ui_screen_init(void)
{
    s_state = SCREEN_ACTIVE;
    s_last_input_ms = os_svc_get_tick_ms();
    s_prev_any = 0u;
    s_notice_late = 0u;
    wegui.draw_overlay = screen_draw_notice;
    wegui_set_input_gate(screen_input_gate);
}

/* 亮屏、暗屏和预提示均视为显示开启。 */
uint8_t app_ui_screen_is_on(void)
{
    return s_state != SCREEN_OFF ? 1u : 0u;
}

/* 预提示已接管按键，实时交互页面须停止推进。 */
uint8_t app_ui_screen_is_obscured(void)
{
    return s_state == SCREEN_NOTICE || s_state == SCREEN_OFF ? 1u : 0u;
}

/* 立即熄屏并保留按住记录，触发本次操作的按键必须先松开才能唤醒。 */
void app_ui_screen_off_now(void)
{
    if (s_state != SCREEN_OFF) screen_off();
}

/* 在本轮按键活动更新后，按 OS 空闲时间推进暗屏、预提示和熄屏。 */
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

    /* 熄屏设置改变使预提示失效时，撤下提示并恢复正常显示。 */
    if (s_state == SCREEN_NOTICE &&
        (off_minutes == 0 || elapsed < off_ms - SCREEN_NOTICE_MS))
        screen_restore();

    /* 熄屏点优先；两者都设置但先后无效时不执行降亮。 */
    if (off_minutes > 0 && elapsed >= off_ms) {
        screen_off();
        return;
    }
    if (off_minutes > 0 && elapsed >= off_ms - SCREEN_NOTICE_MS) {
        if (s_state != SCREEN_NOTICE) {
            /* 错过提示起点时改用“即将熄屏”，不延长原熄屏截止时间。 */
            s_notice_late = elapsed - (off_ms - SCREEN_NOTICE_MS) > SCREEN_NOTICE_LATE_MS;
            /* 预提示期间恢复用户亮度，便于在暗屏后看清提示。 */
            lcd_set_bright(screen_current_brightness());
            s_state = SCREEN_NOTICE;
            wegui.redraw = 1u;
        }
        return;
    }
    if (s_state == SCREEN_ACTIVE && dim_minutes > 0 &&
        (off_minutes == 0 || dim_ms < off_ms) && elapsed >= dim_ms) {
        screen_dim();
    }
}
