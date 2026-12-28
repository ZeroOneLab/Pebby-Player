/**
 * @file    app_settings_ui.h
 * @brief   UI 参数组的可持久化界面、事件亮屏与游戏方向设置
 *
 * 本组参数绑定 UI 实际使用的变量（wegui.setting / 复选框数据源），
 * 由 UI 在自身初始化时机（lcd_wegui_init 之后）注册并加载。
 *
 * 存储键：sys.language / sys.brightness / sys.screen_fps / sys.ui_fps /
 *         sys.dim_min / sys.off_min / sys.menu_loop / game.tetris.dir /
 *         sys.wake_low / sys.wake_ext / sys.wake_play / sys.wake_sd / sys.manual_guard
 */

#ifndef APP_SETTINGS_UI_H
#define APP_SETTINGS_UI_H

#include <stdint.h>

/* ================================================================
 *  参数项 ID（组内表下标）
 * ================================================================ */

typedef enum {
    APP_SETTING_LANGUAGE = 0,      /**< 语言：0=English / 1=中文 */
    APP_SETTING_BRIGHTNESS,        /**< 屏幕亮度：1~255 */
    APP_SETTING_SCREEN_FPS,        /**< 屏幕帧率：30~120 */
    APP_SETTING_UI_FPS,            /**< UI 帧率：30~120 */
    APP_SETTING_DIM_MINUTES,       /**< 暗屏时间：0~60 分钟，0=不降亮 */
    APP_SETTING_OFF_MINUTES,       /**< 熄屏时间：0~60 分钟，0=不熄屏 */
    APP_SETTING_MENU_LOOP,         /**< 菜单循环：0=边界停止，1=首尾循环 */
    APP_SETTING_TETRIS_DIRECTION,  /**< 方块竖握方向：0=屏幕在左，1=屏幕在右 */
    APP_SETTING_WAKE_LOW,          /**< 固定 20% 低电提醒开关 */
    APP_SETTING_WAKE_EXTERNAL,     /**< 外部供电接入亮屏 */
    APP_SETTING_WAKE_PLAYER,       /**< 最终播放失败亮屏 */
    APP_SETTING_WAKE_SD,           /**< SD 卡插拔亮屏 */
    APP_SETTING_MANUAL_GUARD,      /**< 手动熄屏后长按中键唤醒 */
    APP_SETTING_ALARM,              /**< 每日闹钟时间与启用状态 */
    APP_SETTING_AUTO_SLEEP,         /**< 电池空闲进入 Stop 的分钟数 */
    APP_SETTING_TIMER_SLEEP,        /**< 定时停止后进入 Stop */
    APP_SETTING_UART_DEBUG,        /**< USART1 日志和 Shell，出厂关闭 */
    APP_SETTING_SMALL_SECONDS,     /**< 主页秒钟使用小字号 */
    APP_SETTING_MENU_NUMBERS,      /**< 菜单与文件列表显示序号 */
    APP_SETTING_MENU_ICONS,        /**< 主菜单显示图标 */
    APP_SETTING_HOME_KEY_ICONS,    /**< 时钟主页左右键提示使用图标 */
    APP_SETTING_COUNT,             /**< 参数项数量（哨兵，勿作为 ID 使用） */
} app_setting_id_t;


/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   注册并加载 UI 参数组（应用默认值或存储值）
 * @param   无
 * @retval  ERR_OK 默认值或存储值已生效
 * @retval  ERR_NOT_READY 默认值已生效，但启用的持久化存储未就绪
 * @retval  其他 参数表无效
 * @note    需在 lcd_wegui_init() 之后调用（语言 / 帧率直接写入 wegui.setting，
 *          亮度写入屏幕对比度）；存储未就绪时降级为默认值
 */
int app_settings_ui_init(void);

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
