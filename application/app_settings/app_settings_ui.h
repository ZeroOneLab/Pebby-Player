/**
 * @file    app_settings_ui.h
 * @brief   UI 参数组 —— 可持久化界面设置（语言 / 亮度 / 帧率）
 *
 * 本组参数绑定 UI 实际使用的变量（wegui.setting / 复选框数据源），
 * 由 UI 在自身初始化时机（lcd_wegui_init 之后）注册并加载。
 *
 * 存储键：sys.language / sys.brightness / sys.screen_fps / sys.ui_fps
 */

#ifndef APP_SETTINGS_UI_H
#define APP_SETTINGS_UI_H

#include <stdint.h>

/* ================================================================
 *  参数项 ID（组内表下标）
 * ================================================================ */

typedef enum {
    APP_SETTING_LANGUAGE = 0,   /**< 语言：0=English / 1=中文 */
    APP_SETTING_BRIGHTNESS,     /**< 屏幕亮度：0~255 */
    APP_SETTING_SCREEN_FPS,     /**< 屏幕帧率：30~120 */
    APP_SETTING_UI_FPS,         /**< UI 帧率：30~120 */
    APP_SETTING_COUNT,          /**< 参数项数量（哨兵，勿作为 ID 使用） */
} app_setting_id_t;

/* ================================================================
 *  UI 数据源（框架直接读写的控件变量）
 * ================================================================ */

extern uint8_t g_app_sys_lang;   /**< 语言勾选：0=English(en_US) / 1=中文(zh_CN) */

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   注册并加载 UI 参数组（应用默认值或存储值）
 * @param   无
 * @retval  无
 * @note    需在 lcd_wegui_init() 之后调用（语言 / 帧率直接写入 wegui.setting，
 *          亮度写入屏幕对比度）；存储未就绪时降级为默认值
 */
void app_settings_ui_init(void);

/**
 * @brief   保存单个 UI 参数（用户确认修改后调用）
 * @param   [in] id: 参数项 ID
 * @retval  ERR_OK     成功（含"值未变化，已跳过"）
 * @retval  其他       见 settings_svc_save
 */
int app_settings_ui_save(app_setting_id_t id);

/**
 * @brief   恢复 UI 组出厂值：清除本组存储记录并回默认值（立即生效）
 * @param   无
 * @retval  ERR_OK     成功
 * @retval  其他       见 settings_svc_reset_all
 */
int app_settings_ui_reset(void);

#endif /* APP_SETTINGS_UI_H */
