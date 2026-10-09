/**
 * @file    app_ui_system.c
 * @brief   系统设置页面 —— 显示设置 / 语言 / 关于设备 / 重启
 */

#include "app_ui_system.h"

#include "app_config.h"

#include "app_settings_ui.h"

#include "lcd_wegui_driver.h"

#include "bsp_system.h"

/* ================================================================
 *  显示缓冲
 * ================================================================ */

char g_app_sys_model[16]   = APP_PRODUCT_MODEL;
char g_app_sys_version[16] = APP_FIRMWARE_VERSION;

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
    app_settings_ui_save(APP_SETTING_BRIGHTNESS);
}

/* 屏幕帧率滑条确认退出：保存（帧率由 wegui 每帧直接读取） */
void app_sys_save_screen_fps(void)
{
    app_settings_ui_save(APP_SETTING_SCREEN_FPS);
}

/* UI 帧率滑条确认退出：保存 */
void app_sys_save_ui_fps(void)
{
    app_settings_ui_save(APP_SETTING_UI_FPS);
}

/* 语言勾选变化：中/英切换并保存（勾选=中文，取消=English） */
void app_sys_set_lang(void)
{
    wegui.setting.language = (g_app_sys_lang != 0) ? zh_CN : en_US;
    app_settings_ui_save(APP_SETTING_LANGUAGE);
}

/* 恢复出厂：清除 UI 组持久化参数，立即回默认值并生效 */
void app_sys_factory_reset(void)
{
    app_settings_ui_reset();
}

/* 重启：软件复位系统（不返回） */
void app_sys_reboot(void)
{
    bsp_system_reset();
}
