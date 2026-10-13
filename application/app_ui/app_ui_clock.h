#ifndef APP_UI_CLOCK_H
#define APP_UI_CLOCK_H

#include <stdint.h>

#include "wegui_4key_port.h"   

extern int16_t g_app_clock_year;
extern int16_t g_app_clock_month;
extern int16_t g_app_clock_day;
extern int16_t g_app_clock_hour;
extern int16_t g_app_clock_minute;
extern int16_t g_app_clock_second;

/* 时间设置滑条：确认退出时写入 RTC */
void app_clock_set_year(void);
void app_clock_set_month(void);
void app_clock_set_day(void);
void app_clock_set_hour(void);
void app_clock_set_minute(void);
void app_clock_set_second(void);

/* 时钟显示页（mProgram）生命周期 */
void app_clock_begin(void);
void app_clock_quit(void);
void app_clock_loop(void);
uint8_t app_clock_refresh(uint8_t ui_farmes, uint16_t time_count);

/* 自绘页面按键回调（由 app_ui.c 的 app_ui_program_key 分发） */
void app_clock_user_key(uint8_t key, Key_return_t key_value);

#endif /* APP_UI_CLOCK_H */
