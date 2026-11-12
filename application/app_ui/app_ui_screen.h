/**
 * @file    app_ui_screen.h
 * @brief   屏幕空闲策略、熄屏预提示和按键唤醒接口
 *
 * 只在 UI 任务调用。时间基准为 OS 毫秒 tick，不依赖页面刷新或播放内容。
 */

#ifndef APP_UI_SCREEN_H
#define APP_UI_SCREEN_H

#include <stdint.h>

/**
 * @brief   初始化空闲计时，注册按键门禁和预提示绘制回调
 * @param   无
 * @retval  无
 * @note    在 UI 设置加载完成、WeGui 初始化之后调用；后续计时由按键门禁推进。
 */
void app_ui_screen_init(void);

/**
 * @brief   立即熄屏，保留用户亮度和空闲时间设置
 * @param   无
 * @retval  无
 * @note    跳过预提示；触发按键全部松开后，下次按键只唤醒，不传给当前页面。
 */
void app_ui_screen_off_now(void);

/**
 * @brief   按最近一次按键时间推进降亮、预提示和熄屏状态
 * @param   [in] now_ms: 当前 OS tick，单位毫秒
 * @retval  无
 * @note    不采集按键；输入门禁须先更新本轮按键活动再调用，避免临界点误熄屏。
 *          预提示不重置空闲起点；熄屏后仅由按键门禁唤醒。
 */
void app_ui_screen_tick(uint32_t now_ms);

/**
 * @brief   查询显示是否开启
 * @param   无
 * @return  亮屏、暗屏或预提示时返回 1，熄屏时返回 0。
 * @note    只查询状态，不唤醒屏幕或重置空闲计时。
 */
uint8_t app_ui_screen_is_on(void);

/** @brief 查询屏幕是否被熄屏预提示遮挡或已经关闭，供交互页面暂停计时。 */
uint8_t app_ui_screen_is_obscured(void);

#endif /* APP_UI_SCREEN_H */
