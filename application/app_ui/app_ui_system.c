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

#define LOG_TAG "app_ui_system"
#include "log_svc.h"

/* ================================================================
 *  显示缓冲与控件数据源
 * ================================================================ */

char g_app_sys_model[16]   = APP_PRODUCT_MODEL;
char g_app_sys_version[16] = APP_FIRMWARE_VERSION;

/* 语言勾选数据源（"中文"复选框直接绑定；勾选=中文，取消=English） */
uint8_t g_app_sys_lang = APP_UI_LANGUAGE_DEFAULT;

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

/* 语言勾选变化：中/英切换并保存（勾选=中文，取消=English） */
void app_sys_set_lang(void)
{
    wegui.setting.language = (g_app_sys_lang == APP_UI_LANGUAGE_ZH_CN) ? zh_CN : en_US;
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_LANGUAGE);
#endif
}

/* 恢复出厂：逐组恢复并报告部分失败，不能假定多组操作是事务。 */
void app_sys_factory_reset(void)
{
    int ret;

#if APP_UI_EN && APP_PLAYER_EN
    if (!app_player_ui_require_stopped()) return;
#endif
    ret = app_settings_ui_reset();
#if APP_PLAYER_EN
#if APP_STORAGE_PARAM_EN
    int player_ret = app_settings_player_reset();
#else
    int player_ret = app_player_set_volume(APP_PLAYER_VOLUME_DEFAULT);
    int mode_ret = app_player_set_mode((app_player_mode_t)APP_PLAYER_MODE_DEFAULT);
    if (player_ret == ERR_OK) player_ret = mode_ret;
#endif
    int timer_ret = app_player_set_stop_timer(0u, 0u);
    if (player_ret == ERR_OK) player_ret = timer_ret;
    if (ret == ERR_OK) ret = player_ret;
#endif
    if (ret != ERR_OK) {
        LOG_W("factory reset incomplete: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "恢复失败或未完成" : "Reset incomplete", 2000u);
    } else {
        LOG_I("factory reset completed");
    }
}

/* 重启：软件复位系统（不返回） */
void app_sys_reboot(void)
{
#if APP_UI_EN && APP_PLAYER_EN
    if (!app_player_ui_require_stopped()) return;
#endif
    bsp_system_reset();
}
