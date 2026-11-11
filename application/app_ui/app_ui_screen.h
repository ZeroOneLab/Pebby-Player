/**
 * @file    app_ui_screen.h
 * @brief   屏幕亮度与显示开关策略：自动暗屏、自动/手动熄屏、按键唤醒
 *
 * 只在 UI 任务调用。时间基准为 OS 毫秒 tick，不依赖页面刷新或播放内容。
 */

#ifndef APP_UI_SCREEN_H
#define APP_UI_SCREEN_H

#include <stdint.h>

/**
 * @brief   初始化屏幕状态并注册按键输入门禁
 * @param   无
 * @retval  无
 * @note    需在 UI 设置加载完成、WeGUI 初始化之后调用。
 */
void app_ui_screen_init(void);

/**
 * @brief   立即进入与自动熄屏相同的状态，不修改亮度和定时设置
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；触发按键全部松开后，下次按键只唤醒。
 */
void app_ui_screen_off_now(void);

/**
 * @brief   按最近一次按键时间推进降亮/熄屏状态
 * @param   [in] now_ms: 当前 OS 毫秒 tick
 * @retval  无
 * @note    由 UI 主循环周期调用；熄屏状态只由按键门禁唤醒。
 */
void app_ui_screen_tick(uint32_t now_ms);

/**
 * @brief   查询屏幕是否仍在显示，暗屏也视为开启
 * @param   无
 * @retval  1 亮屏或暗屏
 * @retval  0 熄屏
 * @note    仅 UI 任务调用，不唤醒屏幕或重置空闲计时。
 */
uint8_t app_ui_screen_is_on(void);

#endif /* APP_UI_SCREEN_H */
