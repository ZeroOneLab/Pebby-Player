/**
 * @file    app_ui_screen.c
 * @brief   屏幕空闲状态、熄屏预提示、按键与事件唤醒
 */

#include "app_ui_screen.h"
#include <stdarg.h>
#include <stdio.h>

#include "app_ui_clock.h"
#include "time_svc.h"

#include "app_config.h"
#include "app_main.h"
#include "app_usb.h"
#include "app_ui_system.h"
#include "app_ui_menu.h"
#include "app_settings_ui.h"
#include "error_code.h"
#if APP_POWER_EN
#include "app_power.h"
#endif
#if APP_SD0_DEV_EN
#include "app_ui_storage.h"
#include "fs_vol_svc.h"
#endif
#if APP_PLAYER_EN
#include "app_player.h"
#include "app_ui_player.h"
#endif
#include "lcd_driver.h"
#include "lcd_wegui_driver.h"
#include "lcd_wegui_ext_fb.h"
#include "app_ui.h"
#include "os_svc.h"
#include "wegui_4key_port.h"

#define LOG_TAG "app_ui_screen"
#include "log_svc.h"

#define SCREEN_NOTICE_MS       5000u /**< 自动熄屏前的提示窗口，毫秒 */
#define SCREEN_NOTICE_LATE_MS  100u   /**< 固定 5 秒文案允许的起点延迟，毫秒 */
#define SCREEN_EVENT_POLL_MS   100u
#define SCREEN_SD_DEBOUNCE_MS  300u
#define SCREEN_EVENT_TIP_MS    3000u
#define SCREEN_LOW_SAMPLES     3u
#define SCREEN_LOW_PERCENT     20u
#define SCREEN_LOW_RECOVER_PERCENT 25u
#define SCREEN_EVENT_LOW       0x01u
#define SCREEN_EVENT_EXTERNAL  0x02u
#define SCREEN_EVENT_SD        0x04u
#define SCREEN_EVENT_PLAYER    0x08u
#define SCREEN_EVENT_COUNTDOWN 0x10u
#define SCREEN_EVENT_USB_EJECT 0x20u
#define SCREEN_EVENT_ALARM     0x40u
#define SCREEN_EVENT_USB_ERROR 0x80u
#define SCREEN_WAKE_HOLD_MS     800u
#define SCREEN_GUARD_PREVIEW_MS 4000u
#define SCREEN_LIGHT_MS         60000u

uint8_t g_app_screen_wake_low = APP_UI_WAKE_LOW_DEFAULT;
uint8_t g_app_screen_wake_external = APP_UI_WAKE_EXTERNAL_DEFAULT;
uint8_t g_app_screen_wake_player = APP_UI_WAKE_PLAYER_DEFAULT;
uint8_t g_app_screen_wake_sd = APP_UI_WAKE_SD_DEFAULT;
uint8_t g_app_screen_manual_guard;
int16_t g_app_screen_sleep_minutes = APP_UI_SLEEP_MINUTES_DEFAULT;
uint8_t g_app_screen_timer_sleep;

typedef enum {
    SCREEN_ACTIVE = 0,
    SCREEN_DIMMED,
    SCREEN_NOTICE,
    SCREEN_OFF,
} screen_state_t;

static volatile screen_state_t s_state;
static uint8_t s_wake_pending;
static uint32_t s_last_input_ms;
/* 保留按住边沿，防止触发手动熄屏的同一次按住再次唤醒。 */
static uint8_t s_prev_any;
static uint8_t s_notice_late;
static uint8_t s_event_pending;
static char *s_event_text; /**< 常量文本或 UI 错误缓冲；原消息退出后才准备下一条 */
static uint32_t s_event_poll_ms;
static uint8_t s_event_poll_started;
static uint8_t s_manual_guard;

char *app_ui_screen_message_text(const char *format, ...)
{
    static char text[64];
    va_list args;

    /* 复用缓冲时，新弹窗不继承旧事件的按键行为。 */
    if (s_event_text == text) s_event_text = NULL;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    return text;
}
static uint8_t s_guard_released;
static uint8_t s_guard_holding;
static uint32_t s_guard_hold_start;
static uint8_t s_light_active;
static uint32_t s_light_start;
static int16_t s_sleep_edit_initial;
#if APP_POWER_EN
static uint32_t s_power_sequence;
static uint8_t s_supply_known, s_external;
static uint8_t s_low_enabled, s_low_count, s_low_latched;
#endif
#if APP_SD0_DEV_EN
static uint8_t s_sd_known, s_sd_present, s_sd_candidate, s_sd_ready, s_sd_mount_pending;
static uint8_t s_sd_playback_interrupted;
static uint32_t s_sd_candidate_ms;
#endif
#if APP_PLAYER_EN
static uint32_t s_failure_sequence;
#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
static uint8_t s_timer_sleep_due;
#endif
#endif

/* 保存低电提醒开关。 */
void app_ui_screen_save_wake_low(void) { app_settings_ui_save(APP_SETTING_WAKE_LOW); }

/* 保存外部供电亮屏开关。 */
void app_ui_screen_save_wake_external(void) { app_settings_ui_save(APP_SETTING_WAKE_EXTERNAL); }

/* 保存播放失败亮屏开关。 */
void app_ui_screen_save_wake_player(void) { app_settings_ui_save(APP_SETTING_WAKE_PLAYER); }

/* 保存 SD 卡插拔亮屏开关。 */
void app_ui_screen_save_wake_sd(void) { app_settings_ui_save(APP_SETTING_WAKE_SD); }

void app_ui_screen_edit_sleep(void)
{
    s_sleep_edit_initial = g_app_screen_sleep_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
    wegui.tip.cancel_on_down = 1u;
}

void app_ui_screen_save_sleep(void)
{
    if (app_settings_ui_save(APP_SETTING_AUTO_SLEEP) != ERR_OK) {
        g_app_screen_sleep_minutes = s_sleep_edit_initial;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                              "保存失败" : "Save failed", SCREEN_EVENT_TIP_MS);
    } else if (g_app_screen_sleep_minutes && (!g_app_sys_off_minutes ||
               g_app_screen_sleep_minutes < g_app_sys_off_minutes)) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
            "熄屏后才能休眠" : "Sleep after off", 2000u);
    }
    s_last_input_ms = os_svc_get_tick_ms();
}

void app_ui_screen_save_timer_sleep(void)
{
    if (app_settings_ui_save(APP_SETTING_TIMER_SLEEP) != ERR_OK) {
        g_app_screen_timer_sleep ^= 1u;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                              "保存失败" : "Save failed", SCREEN_EVENT_TIP_MS);
    }
}

void app_ui_screen_save_manual_guard(void)
{
    if (app_settings_ui_save(APP_SETTING_MANUAL_GUARD) == ERR_OK) {
        if (g_app_screen_manual_guard)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                "手动熄屏后\n长按中键唤醒" : "After Screen Off\nHold center to wake", 2500);
    } else {
        g_app_screen_manual_guard ^= 1u;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
            "保存失败" : "Save failed", 2000);
    }
}

#if WEGUI_FONT_CHINESE_EN == 2
/* 暂时盖在原页之上，不退出阅读、播放或文件浏览，也不改菜单历史。 */
enum { FONT_NONE, FONT_MISSING, FONT_BROKEN, FONT_QR, FONT_STEPS };
static uint8_t s_font_overlay;
static uint32_t s_font_since;

static void screen_font_poll(uint32_t now)
{
    int rc;
    if (s_font_overlay) {
        if (s_font_overlay < FONT_QR && now - s_font_since >= 8000u) {
            s_font_overlay = FONT_NONE;
            wegui.redraw = 1u;
        }
        return;
    }
    if (!fb_is_active() && wegui.menu != &m_ebook_read
#if APP_PLAYER_EN
        && wegui.menu != &m_music_play
#endif
    ) return;
    rc = fb_font_take_notice();
    if (rc == ERR_OK) return;
    if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) s_font_overlay = FONT_MISSING;
    else if (rc == ERR_FS_CORRUPT) s_font_overlay = FONT_BROKEN;
    else {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
            "字库读取失败\n请检查SD卡" : "Font read failed\nCheck SD card", 2200u);
        return;
    }
    s_font_since = now;
    wegui.redraw = 1u;
}

static void screen_draw_font_guide(void)
{
    uint8_t zh = wegui.setting.language == zh_CN;
    if (s_font_overlay == FONT_QR) {
        app_sys_draw_font_page();
        return;
    }
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (s_font_overlay == FONT_STEPS) {
        app_ui_draw_text_row(0, zh ? "<返回" : "<Back", zh ? "安装字库" : "Install", NULL);
        lcd_draw_utf8_string(4, 14, app_sys_font_steps());
        return;
    }
    app_ui_draw_centered_text(0, s_font_overlay == FONT_BROKEN ?
        (zh ? "字库损坏" : "Invalid font file") : (zh ? "缺少字库" : "Font file missing"));
    app_ui_draw_centered_text(13, zh ? "部分中文无法显示" : "Some text is missing");
    app_ui_draw_centered_text(26, zh ? "设置 > 设备信息" : "Settings > Device");
    app_ui_draw_centered_text(39, zh ? "选择字库下载" : "Choose Get Fonts");
    app_ui_draw_text_row(52, zh ? "<稍后" : "<Later", NULL, zh ? "下载>" : "Download>");
}
#endif

/* 叠加预提示，保留原消息和滑条的内容、编辑值及回调。 */
static uint8_t screen_draw_notice(void)
{
    char *text;
    int16_t width, height, x, y;

#if WEGUI_FONT_CHINESE_EN == 2
    if (s_font_overlay && s_state <= SCREEN_DIMMED && wegui.tip.state == FREE) {
        screen_draw_font_guide();
        return 1u;
    }
#endif
    if (s_state != SCREEN_NOTICE) return 0u;
    if (wegui.setting.language == zh_CN)
        text = s_notice_late ? "即将熄屏\n按任意键取消\n熄屏后任意键点亮" :
                               "5秒后熄屏\n按任意键取消\n熄屏后任意键点亮";
    else
        text = s_notice_late ? "Screen off soon\nAny key cancels\nOff: any key wakes" :
                               "Screen off in 5s\nAny key cancels\nOff: any key wakes";

    width = (int16_t)(lcd_get_utf8_string_xlen(text) + 8);
    height = (int16_t)(lcd_driver.fonts_ASCII->high * 3u + 8u);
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

    if (s_light_active) return 255u;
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
        s_wake_pending = 1u;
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
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_overlay = FONT_NONE;
#endif
    /* 清除面板中的预提示，避免唤醒时短暂显示上一轮提示。 */
    if (s_state == SCREEN_NOTICE) {
        lcd_clear_gram();
        while (LCD_Refresh() != 0u) {}
    }
    lcd_display_off();
    s_state = SCREEN_OFF;
    s_wake_pending = 0u;
    wegui.redraw = 1u;
    LOG_I("display off");
}

/* 锁定期间只接受松键后单独按住中键，组合键要全部松开再试。 */
static void screen_guard_input(uint8_t pressed, uint32_t now_ms)
{
    if (pressed != WEGUI_INPUT_CENTER || !s_guard_released) {
        s_guard_holding = 0u;
        s_guard_released = pressed == 0u;
    } else if (!s_guard_holding) {
        s_guard_hold_start = now_ms;
        s_guard_holding = 1u;
    } else if (now_ms - s_guard_hold_start >= SCREEN_WAKE_HOLD_MS) {
        s_manual_guard = 0u;
        s_last_input_ms = now_ms;
        screen_restore();
    }
}

/* 返回 1 时拦截本轮输入，由按键端口等待所有按键松开后再接收操作。 */
static uint8_t screen_input_gate(uint8_t pressed)
{
    uint32_t now_ms = os_svc_get_tick_ms();
    uint8_t any_pressed = pressed != 0u;

    if (s_manual_guard) {
        s_prev_any = any_pressed;
        screen_guard_input(pressed, now_ms);
        app_ui_screen_tick(now_ms);
        return 1u;
    }
    /* 调暗、熄屏预告和熄屏共用唤醒门禁。按键端口会清空检测状态并等到全部松手。 */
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
#if WEGUI_FONT_CHINESE_EN == 2
    if (s_font_overlay && any_pressed && wegui.tip.state == FREE) {
        /* 输入门禁在等待松手之前运行，按住右键也只能前进一步。 */
        if (!s_prev_any) {
            if (s_font_overlay == FONT_STEPS) s_font_overlay = FONT_QR;
            else if (pressed & WEGUI_INPUT_RIGHT)
                s_font_overlay = s_font_overlay == FONT_QR ? FONT_STEPS : FONT_QR;
            else s_font_overlay = FONT_NONE;
            wegui.redraw = 1u;
        }
        s_prev_any = 1u;
        return 1u;
    }
#endif
    /* 门禁先于端口的松键等待执行，唤醒后持续按住也不能顺带关闭事件提示。 */
    if (any_pressed && !s_prev_any && wegui.tip.state != FREE && wegui.tip.state != EXITING &&
        wegui.tip.type == message && wegui.tip.string == s_event_text) {
        s_prev_any = 1u;
        wegui.tip.state = EXITING;
        wegui.redraw = 1u;
        app_ui_screen_tick(now_ms);
        return 1u;
    }
    s_prev_any = any_pressed;
    /* 先记录本轮按键活动，再判断截止时间，避免临界点先熄再亮。 */
    app_ui_screen_tick(now_ms);
    return 0u;
}

/* 初始化空闲计时，并注册按键门禁和预提示绘制回调。 */
void app_ui_screen_init(void)
{
    s_state = SCREEN_ACTIVE;
    s_wake_pending = 0u;
    s_last_input_ms = os_svc_get_tick_ms();
    s_prev_any = 0u;
    s_notice_late = 0u;
    s_event_pending = 0u;
    s_event_poll_started = 0u;
    s_manual_guard = 0u;
    s_light_active = 0u;
#if APP_POWER_EN
    s_power_sequence = 0u;
    s_supply_known = s_external = s_low_count = s_low_latched = 0u;
    s_low_enabled = g_app_screen_wake_low;
#endif
#if APP_SD0_DEV_EN
    s_sd_known = s_sd_mount_pending = s_sd_playback_interrupted = 0u;
#endif
#if APP_PLAYER_EN
    s_failure_sequence = 0u;
#endif
    wegui.draw_overlay = screen_draw_notice;
    wegui_set_input_gate(screen_input_gate);
}

/* 亮屏、暗屏和预提示均视为显示开启。 */
uint8_t app_ui_screen_is_on(void)
{
    return s_state != SCREEN_OFF ? 1u : 0u;
}

/* 页面循环先于按键分发。首帧看屏幕状态，恢复亮度后沿用按键端口的松手等待。 */
uint8_t app_ui_screen_can_poll_keys(void)
{
    return s_state == SCREEN_ACTIVE && !s_manual_guard && !wegui_key_release_pending();
}

uint8_t app_ui_screen_take_wake(void)
{
    uint8_t wake = s_wake_pending;

    s_wake_pending = 0u;
    return wake;
}

/* 预提示已接管按键，实时交互页面须停止推进。 */
uint8_t app_ui_screen_is_obscured(void)
{
    return s_state == SCREEN_NOTICE || s_state == SCREEN_OFF ? 1u : 0u;
}

/* 立即熄屏并保留按住记录，触发本次操作的按键必须先松开才能唤醒。 */
void app_ui_screen_off_now(void)
{
    s_manual_guard = g_app_screen_manual_guard;
    s_guard_released = 0u;
    s_guard_holding = 0u;
    if (s_state != SCREEN_OFF) screen_off();
}

/* 事件只重置一次空闲起点；与按键恢复共用显示状态，不合成按键事件。 */
static void screen_event_wake(uint32_t now_ms)
{
#if APP_PLAYER_EN && APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    s_timer_sleep_due = 0u;
#endif
    if (s_state != SCREEN_ACTIVE) wegui_wait_key_release();
    s_last_input_ms = now_ms;
    screen_restore();
}

/* 每段 Stop 小于 IWDG 喂狗间隔，回到正常调度后才进入下一段。 */
void app_ui_screen_idle(void)
{
#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    app_power_status_t status;
    uint32_t now = os_svc_get_tick_ms();
    uint32_t budget;
    uint8_t key_wake = 0u;
    /* 自动休眠接在熄屏之后；定时停止后的休眠允许主动关屏。 */
    uint8_t due = s_state == SCREEN_OFF && g_app_screen_sleep_minutes > 0 &&
        now - s_last_input_ms >= (uint32_t)g_app_screen_sleep_minutes * 60000u;
    int rc;
#if APP_PLAYER_EN
    uint8_t player_ready = app_player_startup_status() == APP_PLAYER_STARTUP_OK;

    if (app_player_take_timed_stop()) s_timer_sleep_due = g_app_screen_timer_sleep;
    if (s_prev_any || !g_app_screen_timer_sleep || s_event_pending) s_timer_sleep_due = 0u;
    due |= s_timer_sleep_due;
#endif
    if (!due || s_prev_any || s_manual_guard || s_light_active ||
        wegui.tip.state != FREE || s_event_pending) goto awake;
    if (app_power_get_status(&status) != ERR_OK || status.supply != APP_POWER_SUPPLY_BATTERY) {
#if APP_PLAYER_EN
        s_timer_sleep_due = 0u;
#endif
        goto awake;
    }
#if APP_USB_EN
    if (app_usb_is_active()) goto awake;
#endif
#if APP_USB_MSC_EN
    {
        uint8_t usb;
        if (app_usb_reader_get(&usb) != ERR_OK || usb) goto awake;
    }
#endif
    budget = app_clock_countdown_sleep_budget(now, 2000u);
    if (budget < 20u) return;
#if APP_PLAYER_EN
    if (player_ready && app_player_hold_idle() != ERR_OK) return;
#endif
#if APP_SD0_DEV_EN
    rc = fs_vol_svc_hold_idle();
    if (rc == ERR_OK) {
#endif
        if (s_state != SCREEN_OFF) screen_off();
        rc = app_system_idle_stop((uint16_t)budget, &key_wake);
#if APP_SD0_DEV_EN
        fs_vol_svc_release_idle();
    }
#endif
#if APP_PLAYER_EN
    if (player_ready) app_player_release_idle();
#endif
    if (key_wake) {
        screen_event_wake(os_svc_get_tick_ms());
        goto awake;
    }
    if (rc != ERR_OK && rc != ERR_BUSY && rc != ERR_TIMEOUT && rc != ERR_AGAIN) {
#if APP_PLAYER_EN
        s_timer_sleep_due = 0u;
#endif
        s_last_input_ms = os_svc_get_tick_ms();
        LOG_W("Stop unavailable: %d", rc);
        goto awake;
    }
    return;

awake:
    /* 恢复失败会在下一次正常界面轮询重试。 */
    (void)app_system_idle_resume();
#endif
}

void app_ui_screen_notify_countdown(uint32_t now_ms)
{
    s_event_pending |= SCREEN_EVENT_COUNTDOWN;
    screen_event_wake(now_ms);
}

void app_ui_screen_notify_alarm(uint32_t now_ms)
{
    s_event_pending |= SCREEN_EVENT_ALARM;
    screen_event_wake(now_ms);
}

#if APP_USB_MSC_EN
void app_ui_screen_notify_usb_ejected(uint8_t resume_failed)
{
    /* 手动熄屏锁开启时保留提示，等用户解锁后显示。 */
    s_event_pending &= (uint8_t)~(SCREEN_EVENT_USB_EJECT | SCREEN_EVENT_USB_ERROR);
    s_event_pending |= resume_failed ? SCREEN_EVENT_USB_ERROR : SCREEN_EVENT_USB_EJECT;
    if (!s_manual_guard) screen_event_wake(os_svc_get_tick_ms());
}
#endif

#if APP_POWER_EN
static uint8_t screen_power_events(void)
{
    app_power_status_t power;
    uint8_t wake = 0u;
    if (s_low_enabled != g_app_screen_wake_low) {
        s_low_enabled = g_app_screen_wake_low;
        s_low_count = s_low_latched = 0u;
        s_event_pending &= (uint8_t)~SCREEN_EVENT_LOW;
    }
    if (app_power_get_status(&power) != ERR_OK) {
        s_low_count = 0u;
        s_event_pending &= (uint8_t)~SCREEN_EVENT_LOW;
        return 0u;
    }
    if (power.sample_sequence == s_power_sequence) return 0u;
    s_power_sequence = power.sample_sequence;
    if (power.supply == APP_POWER_SUPPLY_EXTERNAL) {
        if (s_supply_known && !s_external) {
            s_event_pending |= SCREEN_EVENT_EXTERNAL;
            wake = g_app_screen_wake_external;
        }
        s_external = 1u;
        s_low_count = s_low_latched = 0u;
        s_event_pending &= (uint8_t)~SCREEN_EVENT_LOW;
    } else {
        s_external = 0u;
        s_event_pending &= (uint8_t)~SCREEN_EVENT_EXTERNAL;
        if (!g_app_screen_wake_low ||
            (!power.low_voltage && power.estimated_percent > SCREEN_LOW_PERCENT)) {
            s_low_count = 0u;
            s_event_pending &= (uint8_t)~SCREEN_EVENT_LOW;
            if (power.estimated_percent != APP_POWER_PERCENT_UNAVAILABLE &&
                power.estimated_percent >= SCREEN_LOW_RECOVER_PERCENT) s_low_latched = 0u;
        } else if (!s_low_latched &&
                   (power.low_voltage || ++s_low_count >= SCREEN_LOW_SAMPLES)) {
            s_low_latched = 1u;
            s_event_pending |= SCREEN_EVENT_LOW;
            wake = 1u;
        }
    }
    s_supply_known = 1u;
    return wake;
}
#endif

app_ui_sd_status_t app_ui_screen_sd_status(void)
{
#if APP_SD0_DEV_EN
    if (!s_sd_known) return APP_UI_SD_UNAVAILABLE;
    if (s_sd_present) return s_sd_ready ? APP_UI_SD_READY : APP_UI_SD_UNAVAILABLE;
#endif
    return APP_UI_SD_ABSENT;
}

#if APP_SD0_DEV_EN
static uint8_t screen_sd_events(uint32_t now_ms)
{
    uint8_t present, ready, mount_pending;
    uint8_t wake = 0u;

    /* 查询实际在位，卷暂停/恢复或重挂载不会被当作物理插拔。 */
    if (fs_vol_svc_get_state_ex(APP_SD0_DRIVE, &present, &ready, &mount_pending) != ERR_OK)
        return 0u;
    if (!s_sd_known) {
        s_sd_present = s_sd_candidate = present;
        s_sd_known = 1u;
    }
    if (present != s_sd_candidate) {
        s_sd_candidate = present;
        s_sd_candidate_ms = now_ms;
        if (present) s_sd_playback_interrupted = 0u;
    }
    if (present != s_sd_present) {
        if (now_ms - s_sd_candidate_ms < SCREEN_SD_DEBOUNCE_MS) return 0u;
        s_sd_present = present;
        s_event_pending |= SCREEN_EVENT_SD;
        wake = 1u;
    }
    /* 插卡通知等到挂载成功或自动重试结束。 */
    if (s_sd_mount_pending && (s_event_pending & SCREEN_EVENT_SD)) wake = 1u;
    s_sd_ready = ready;
    s_sd_mount_pending = mount_pending;
    return wake && !mount_pending && g_app_screen_wake_sd;
}
#endif

#if APP_PLAYER_EN
static uint8_t screen_player_events(void)
{
    app_player_failure_t failure;
    int rc = app_player_get_failure(&failure);

    if (rc == ERR_BUSY) return 0u;
    if (rc != ERR_OK) {
        s_event_pending &= (uint8_t)~SCREEN_EVENT_PLAYER;
        return 0u;
    }
    if (failure.sequence == s_failure_sequence) return 0u;
    s_failure_sequence = failure.sequence;
    s_event_pending |= SCREEN_EVENT_PLAYER;
#if APP_SD0_DEV_EN
    if (failure.card_removed) {
        s_sd_playback_interrupted = 1u;
        return g_app_screen_wake_player || g_app_screen_wake_sd;
    }
#endif
    return g_app_screen_wake_player;
}
#endif

/* 轮询只保存少量待显示标志，既有消息/滑条/确认页继续持有自己的内容。 */
void app_ui_screen_events_poll(uint32_t now_ms)
{
    uint8_t wake = 0u;
    char *text = NULL;
    uint8_t event = 0u;
    uint8_t chinese = wegui.setting.language == zh_CN;

#if APP_POWER_EN
    wake |= screen_power_events();
#endif
    if (!s_event_poll_started ||
        (uint32_t)(now_ms - s_event_poll_ms) >= SCREEN_EVENT_POLL_MS) {
        s_event_poll_started = 1u;
        s_event_poll_ms = now_ms;
#if APP_SD0_DEV_EN
        wake |= screen_sd_events(now_ms);
#endif
#if APP_PLAYER_EN
        wake |= screen_player_events();
#endif
    }
#if APP_SD0_DEV_EN
    /* 播放中断提示已包含拔卡原因。 */
    if (s_sd_playback_interrupted && !s_sd_candidate)
        s_event_pending &= (uint8_t)~SCREEN_EVENT_SD;
#endif
    if (wake) screen_event_wake(now_ms);
    if (s_state != SCREEN_ACTIVE || (s_prev_any && !s_manual_guard) ||
        wegui.tip.state != FREE || !wegui.menu)
        return;
    if (wegui.menu == &m_sys_factory_reset || wegui.menu == &m_sys_reboot ||
        wegui.menu == &m_game_sokoban_clear) return;
    if (s_event_pending & SCREEN_EVENT_ALARM) {
        text = chinese ? "闹钟到点" : "Alarm";
        event = SCREEN_EVENT_ALARM;
    } else if (s_event_pending & SCREEN_EVENT_COUNTDOWN) {
        text = chinese ? "倒计时结束" : "Timer done";
        event = SCREEN_EVENT_COUNTDOWN;
    }
#if APP_PLAYER_EN
    if (!text && (s_event_pending & SCREEN_EVENT_PLAYER)) {
        app_player_failure_t failure;

        if (app_player_get_failure(&failure) != ERR_OK) return;
        text = app_player_ui_error_text(&failure);
        event = SCREEN_EVENT_PLAYER;
    }
#endif
#if APP_USB_MSC_EN
    if (!text && !s_manual_guard && (s_event_pending & (SCREEN_EVENT_USB_EJECT | SCREEN_EVENT_USB_ERROR))) {
        text = (s_event_pending & SCREEN_EVENT_USB_ERROR) ?
            (chinese ? "已弹出\nSD卡未恢复\n请重新插卡" : "Ejected\nSD unavailable\nReinsert card") :
            (chinese ? "U盘已弹出" : "USB drive ejected");
        event = SCREEN_EVENT_USB_EJECT | SCREEN_EVENT_USB_ERROR;
    }
#endif
#if APP_SD0_DEV_EN
    if (!text && (s_event_pending & SCREEN_EVENT_SD) &&
        s_sd_candidate == s_sd_present && !s_sd_mount_pending) {
        uint8_t wait_for_player = 0u;
#if APP_PLAYER_EN
        if (!s_sd_present) {
            app_player_failure_t failure;
            int rc = app_player_get_failure(&failure);

            wait_for_player = app_player_is_busy() || rc == ERR_BUSY ||
                              (rc == ERR_OK && failure.card_removed &&
                               failure.sequence != s_failure_sequence);
        }
#endif
        if (!wait_for_player) {
            text = s_sd_present ? (s_sd_ready ? (chinese ? "SD卡已就绪" : "SD ready") :
                   app_storage_sd_unavailable_text(1u)) :
                   (chinese ? "SD卡已移除" : "SD removed");
            event = SCREEN_EVENT_SD;
        }
    }
#endif
    if (!text && (s_event_pending & SCREEN_EVENT_EXTERNAL)) {
        text = chinese ? "外部供电" : "External power";
        event = SCREEN_EVENT_EXTERNAL;
    }
    if (!text && (s_event_pending & SCREEN_EVENT_LOW)) {
        text = chinese ? "电量低\n请及时充电" : "Low battery\nPlease charge";
        event = SCREEN_EVENT_LOW;
    }
    if (!text) {
#if WEGUI_FONT_CHINESE_EN == 2
        screen_font_poll(now_ms);
#endif
        return;
    }
    s_event_text = text;
    s_event_pending &= (uint8_t)~event;
    wegui_push_message_tip(0, s_event_text, SCREEN_EVENT_TIP_MS);
}

/* 在本轮按键活动更新后，按 OS 空闲时间推进暗屏、预提示和熄屏。 */
void app_ui_screen_tick(uint32_t now_ms)
{
    uint32_t elapsed;
    uint32_t dim_ms;
    uint32_t off_ms;
    int32_t dim_minutes = g_app_sys_dim_minutes;
    int32_t off_minutes = g_app_sys_off_minutes;

    if (s_state == SCREEN_OFF || s_light_active) return;
    if (s_manual_guard) {
        if (now_ms - s_last_input_ms >= SCREEN_GUARD_PREVIEW_MS) screen_off();
        return;
    }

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

void app_ui_screen_light_begin(void)
{
    s_light_active = 1u;
    s_light_start = os_svc_get_tick_ms();
    screen_restore();
}

void app_ui_screen_light_quit(void)
{
    s_light_active = 0u;
    s_last_input_ms = os_svc_get_tick_ms();
    screen_restore();
}

void app_ui_screen_light_loop(void)
{
    if (os_svc_get_tick_ms() - s_light_start >= SCREEN_LIGHT_MS)
        (void)wegui_mlist_Back_menu();
}

uint8_t app_ui_screen_light_refresh(uint8_t frames, uint16_t time_count)
{
    (void)frames;
    (void)time_count;
    if (!wegui.redraw && wegui.tip.state == FREE) return 0u;

    lcd_set_driver_mode(write_1);
    lcd_fill_box(0, 0, SCREEN_WIDTH - 1, SCREEN_HIGH - 1);
    return 1u;
}
