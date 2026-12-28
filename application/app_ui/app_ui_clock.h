#ifndef APP_UI_CLOCK_H
#define APP_UI_CLOCK_H

#include <stdint.h>

#include "wegui_4key_port.h"

/* 时钟首页和钟面调时共用的自绘页面回调 */
void app_clock_begin(void);
void app_clock_quit(void);
void app_clock_loop(void);

/**
 * @brief   绘制时钟页面并响应背景重绘请求
 * @param   [in] ui_farmes: 累计绘制帧数，本页未使用
 * @param   [in] time_count: 累计绘制间隔，单位毫秒，本页未使用
 * @return  有内容重绘时返回 1，无需重绘时返回 0。
 * @note    仅 UI 任务调用；使用页面缓存，不推进 RTC 同步或按键业务。
 */
uint8_t app_clock_refresh(uint8_t ui_farmes, uint16_t time_count);

/* 自绘页面按键回调（由 app_ui.c 的 app_ui_program_key 分发） */
void app_clock_user_key(uint8_t key, Key_return_t key_value);

/* 从主菜单返回时清空菜单历史，直接回到时钟首页。 */
void app_clock_main_back(void);

/* 秒表与倒计时由 UI 任务推进，允许离开页面继续计时。 */
void app_clock_tools_begin(void);
void app_clock_tools_tick(uint32_t now_ms);
void app_clock_tools_key(uint8_t key, Key_return_t event);
uint8_t app_clock_tools_refresh(uint8_t frames, uint16_t time_count);
uint32_t app_clock_countdown_sleep_budget(uint32_t now_ms, uint32_t max_ms);

extern int16_t g_app_clock_alarm;
void app_clock_alarm_apply(void);
void app_clock_alarm_begin(void);
void app_clock_alarm_key(uint8_t key, Key_return_t event);
uint8_t app_clock_alarm_refresh(uint8_t frames, uint16_t time_count);

#endif /* APP_UI_CLOCK_H */
