/**
 * @file    app_ui_system.c
 * @brief   系统设置页面 —— 显示设置 / 语言 / 关于设备 / 重启
 *
 * 设计模式：
 *   - 显示类设置项直接绑定框架 wegui.setting 字段（滑条 / 勾选框），改动即时生效；
 *     亮度在变化回调里写屏幕，语言在勾选回调里同步 wegui.setting.language
 *   - "关于设备"的型号 / 版本由编译期常量确定
 *   - 持久化（APP_STORAGE_PARAM_EN=0 时本页设置仅 RAM 生效，不复位即丢）
 */

#include "app_ui_system.h"

#include "app_config.h"

#include "app_settings_ui.h"
#if APP_USB_VCP_EN
#include "app_settings_usb.h"
#endif
#if APP_PLAYER_EN
#include "app_player.h"
#if APP_UI_EN
#include "app_ui_player.h"
#endif
#if APP_STORAGE_PARAM_EN
#include "app_settings_player.h"
#endif
#endif

#include "lcd_wegui_driver.h"

#include "bsp_system.h"
#include "error_code.h"
#include "lcd_wegui_tip.h"

#if APP_SENSOR_TEMP_EN
#include "sensor_dev.h"
#include "sensor_svc.h"
#endif

#include <stdio.h>

#define LOG_TAG "app_ui_system"
#include "log_svc.h"

#define APP_UI_TIME_TIP_MS  2000u
#define APP_UI_SYS_TEMP_REFRESH_MS 2000u   /**< 芯片温度显示刷新周期（ms） */

/* ================================================================
 *  显示缓冲与控件数据源
 * ================================================================ */

char g_app_sys_model[16]   = APP_PRODUCT_MODEL;
char g_app_sys_version[16] = APP_FIRMWARE_VERSION;
char g_app_sys_temp[8]     = "--";

/* 持久化值与两个互斥选项分开，重复选择当前语言不会取消勾选。 */
uint8_t g_app_sys_lang = APP_UI_LANGUAGE_DEFAULT;
uint8_t g_app_sys_lang_selected[2];

/* 熄屏设置数据源；时间单位分钟，暗屏亮度固定为 1。 */
int16_t g_app_sys_dim_minutes = 0;
int16_t g_app_sys_off_minutes = 0;

static int16_t s_dim_time_edit;
static int16_t s_off_time_edit;

/* ================================================================
 *  设置回调
 * ================================================================ */

/* 亮度滑条变化：写屏幕对比度（实时预览） */
void app_sys_set_brightness(void)
{
    lcd_set_bright((uint8_t)wegui.setting.brightness);
}

/* 亮度滑条确认退出：保存 */
void app_sys_save_brightness(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_BRIGHTNESS);
#endif
}

/* 两个时间点都非 0 时，熄屏必须晚于降亮；非法输入恢复进入前的值。 */
static void app_sys_time_error(void)
{
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                           "熄屏需晚于暗屏" : "Screen off must\nfollow dim", APP_UI_TIME_TIP_MS);
}

/* 时间滑条仅确认时更新运行参数，取消不修改。 */
void app_sys_dim_time_edit_begin(void)
{
    s_dim_time_edit = g_app_sys_dim_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
}

void app_sys_off_time_edit_begin(void)
{
    s_off_time_edit = g_app_sys_off_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
}

void app_sys_save_dim_time(void)
{
    if (g_app_sys_off_minutes > 0 &&
        g_app_sys_dim_minutes >= g_app_sys_off_minutes) {
        g_app_sys_dim_minutes = s_dim_time_edit;
        app_sys_time_error();
        return;
    }
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_DIM_MINUTES);
#endif
}

void app_sys_save_off_time(void)
{
    if (g_app_sys_dim_minutes > 0 && g_app_sys_off_minutes > 0 &&
        g_app_sys_off_minutes <= g_app_sys_dim_minutes) {
        g_app_sys_off_minutes = s_off_time_edit;
        app_sys_time_error();
        return;
    }
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_OFF_MINUTES);
#endif
}

/* 屏幕帧率滑条确认退出：保存（帧率由 wegui 每帧直接读取） */
void app_sys_save_screen_fps(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_SCREEN_FPS);
#endif
}

/* UI 帧率滑条确认退出：保存 */
void app_sys_save_ui_fps(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_UI_FPS);
#endif
}

/* 按已加载的语言同步界面和两个互斥选项。 */
void app_sys_language_begin(void)
{
    wegui.setting.language = (g_app_sys_lang == APP_UI_LANGUAGE_ZH_CN) ? zh_CN : en_US;
    g_app_sys_lang_selected[APP_UI_LANGUAGE_ZH_CN] = wegui.setting.language == zh_CN;
    g_app_sys_lang_selected[APP_UI_LANGUAGE_EN_US] = wegui.setting.language == en_US;
}

static void app_sys_select_language(uint8_t language)
{
    uint8_t changed = g_app_sys_lang != language;

    g_app_sys_lang = language;
    app_sys_language_begin();
#if APP_STORAGE_PARAM_EN
    if (changed) app_settings_ui_save(APP_SETTING_LANGUAGE);
#else
    (void)changed;
#endif
}

/* 中文选项始终表示选择中文，不允许把当前项取消。 */
void app_sys_select_language_zh(void)
{
    app_sys_select_language(APP_UI_LANGUAGE_ZH_CN);
}

/* 英文选项始终表示选择英文，不允许把当前项取消。 */
void app_sys_select_language_en(void)
{
    app_sys_select_language(APP_UI_LANGUAGE_EN_US);
}

/* 循环开关由列表按键直接读取，不重新进入页面或重置光标。 */
void app_sys_save_menu_loop(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_MENU_LOOP);
#endif
}

/* 开启性能窗口时简述显示内容，关闭时直接收起。 */
void app_sys_performance_change(void)
{
    if (wegui.setting.debug_windows_en) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "帧率/界面占用" : "FPS / UI CPU", APP_UI_TIME_TIP_MS);
    }
}

/* 恢复出厂：逐组恢复并报告部分失败，不能假定多组操作是事务。 */
void app_sys_factory_reset(void)
{
    int ret;

#if APP_UI_EN && APP_PLAYER_EN
    if (!app_player_ui_require_stopped()) return;
#endif
    ret = app_settings_ui_reset();
#if APP_USB_VCP_EN
    int usb_ret = app_settings_usb_reset();
    if (ret == ERR_OK) ret = usb_ret;
#endif
#if APP_PLAYER_EN
#if APP_STORAGE_PARAM_EN
    int player_ret = app_settings_player_reset();
#else
    int player_ret = app_player_set_volume(APP_PLAYER_VOLUME_DEFAULT);
    int mode_ret = app_player_set_mode((app_player_mode_t)APP_PLAYER_MODE_DEFAULT);
    int effect_ret = app_player_set_stereo_strength(0u);
    if (player_ret == ERR_OK) player_ret = mode_ret;
    if (player_ret == ERR_OK) player_ret = effect_ret;
#endif
    int timer_ret = app_player_set_stop_timer(0u, 0u);
    int listening_ret = app_player_reset_listening_time();
    if (player_ret == ERR_OK) player_ret = timer_ret;
    if (player_ret == ERR_OK) player_ret = listening_ret;
    if (ret == ERR_OK) ret = player_ret;
#endif
    if (ret != ERR_OK) {
        LOG_W("factory reset incomplete: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "恢复失败或未完成" : "Reset incomplete", 2000u);
    } else {
        LOG_I("factory reset completed");
        bsp_system_reset();
    }
}

/* 重启前保存累计时长；保存失败不复位，允许用户重试。 */
void app_sys_reboot(void)
{
#if APP_UI_EN && APP_PLAYER_EN
    if (!app_player_ui_require_stopped()) return;
#endif
#if APP_PLAYER_EN
    int rc = app_player_save_listening_time();
    if (rc != ERR_OK) {
        LOG_W("save listening time before reboot failed: %d", rc);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "保存失败" : "Save failed", 2000u);
        return;
    }
#endif
    bsp_system_reset();
}

/* 芯片温度显示：传感器每 10s 采一次，这里限频读取缓存并格式化。 */
void app_sys_status_tick(uint32_t now_ms)
{
#if APP_SENSOR_TEMP_EN
    static uint32_t last_ms;
    static uint8_t started;
    static sensor_dev_base_t *sensor;
    float temp;

    if (started && (uint32_t)(now_ms - last_ms) < APP_UI_SYS_TEMP_REFRESH_MS) return;
    started = 1u;
    last_ms = now_ms;

    /* 设备名由应用装配决定，这里按名字查找，不跨模块持有驱动实例。 */
    if (!sensor) sensor = sensor_dev_registry_find(APP_SENSOR_TEMP_DEV_NAME);
    if (!sensor) return;
    if (sensor_svc_get_channel(sensor, SENSOR_DEV_CHAN_TEMP, &temp) != ERR_OK) return;

    int whole = (int)(temp >= 0.0f ? temp + 0.5f : temp - 0.5f);
    snprintf(g_app_sys_temp, sizeof(g_app_sys_temp), "%dC", whole);
#else
    (void)now_ms;
#endif
}
