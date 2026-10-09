#include "lcd_driver.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_driver.h"

#include "app_ui_menu.h"
#include "app_ui_clock.h"

#include "os_svc.h"
#include "time_svc.h"

#include <stdio.h>
#include <string.h>

int16_t g_app_clock_year = 2026;
int16_t g_app_clock_month = 1;
int16_t g_app_clock_day = 1;
int16_t g_app_clock_hour = 0;
int16_t g_app_clock_minute = 0;
int16_t g_app_clock_second = 0;

static uint8_t  sHour, sMinute, sSecond;
static uint16_t sYear;
static uint8_t  sMonth, sDay, sWeekday;

static char rtc_time_str[20] = {0};

static uint8_t s_user_index = 1; // 0:设置， 1：菜单

/** @brief 将年份写入 RTC */
void app_clock_set_year(void)
{
    sYear = g_app_clock_year;
    time_svc_set_date(sYear, sMonth, sDay);
}

/** @brief 将月份写入 RTC */
void app_clock_set_month(void)
{
    sMonth = g_app_clock_month;
    time_svc_set_date(sYear, sMonth, sDay);
}

/** @brief 将日期写入 RTC */
void app_clock_set_day(void)
{
    sDay = g_app_clock_day;
    time_svc_set_date(sYear, sMonth, sDay);
}

/** @brief 将小时写入 RTC */
void app_clock_set_hour(void)
{
    sHour = g_app_clock_hour;
    time_svc_set_time(sHour, sMinute, sSecond);
}

/** @brief 将分钟写入 RTC */
void app_clock_set_minute(void)
{
    sMinute = g_app_clock_minute;
    time_svc_set_time(sHour, sMinute, sSecond);
}

/** @brief 将秒写入 RTC */
void app_clock_set_second(void)
{
    sSecond = g_app_clock_second;
    time_svc_set_time(sHour, sMinute, sSecond);
}

/** @brief 进入时钟界面：清屏并同步 RTC 时间 */
void app_clock_begin(void)
{
    lcd_clear_gram();
    time_svc_get_time(&sHour, &sMinute, &sSecond);
    time_svc_get_date(&sYear, &sMonth, &sDay, &sWeekday);
}

/** @brief 退出时钟界面 */
void app_clock_quit(void)
{
    lcd_clear_gram();
}

/** @brief 时钟主循环：每帧同步 RTC 时间到全局变量 */
void app_clock_loop(void)
{
    time_svc_get_time(&sHour, &sMinute, &sSecond);
    time_svc_get_date(&sYear, &sMonth, &sDay, &sWeekday);

    g_app_clock_year   = sYear;
    g_app_clock_month  = sMonth;
    g_app_clock_day    = sDay;
    g_app_clock_hour   = sHour;
    g_app_clock_minute = sMinute;
    g_app_clock_second = sSecond;
}

/** @brief 时钟界面按键处理
 *  @param [in] key:       按键编号
 *  @param [in] key_value: 按键事件类型 */
void app_clock_user_key(uint8_t key, Key_return_t key_value)
{
    if (key == 2 && key_value == start_short_press && s_user_index == 0)
    {
        wegui_enter_menu(&m_clock_time_settings);
    }
    else if (key == 2 && key_value == start_short_press)
    {
        s_user_index = 0; // 切换到设置项
    }

    if (key == 4 && key_value == start_short_press && s_user_index == 1)
    {
        wegui_enter_menu(&m_main);
    }
    else if (key == 4 && key_value == start_short_press)
    {
        s_user_index = 1; // 切换到菜单项
    }
}

/** @brief 时钟界面刷新绘制
 *  @param  [in] ui_farmes:  帧计数
 *  @param  [in] time_count: 时间计数
 *  @retval 1 表示持续刷新 */
uint8_t app_clock_refresh(uint8_t ui_farmes, uint16_t time_count)
{
    lcd_clear_gram();

    lcd_set_driver_mode(write_1);

    lcd_draw_bitmap(40 - 8, 10, 20, 40, image_clock_time[10]); // 显示冒号
    lcd_draw_bitmap(84 - 8, 10, 20, 40, image_clock_time[10]);

    lcd_draw_bitmap(0, 12, 20, 40, image_clock_time[(uint8_t)(sHour / 10)]); // 时
    lcd_draw_bitmap(20, 12, 20, 40, image_clock_time[(uint8_t)(sHour % 10)]);
    lcd_draw_bitmap(44, 12, 20, 40, image_clock_time[(uint8_t)(sMinute / 10)]); // 分
    lcd_draw_bitmap(64, 12, 20, 40, image_clock_time[(uint8_t)(sMinute % 10)]);
    lcd_draw_bitmap(88, 12, 20, 40, image_clock_time[(uint8_t)(sSecond / 10)]); // 秒
    lcd_draw_bitmap(108, 12, 20, 40, image_clock_time[(uint8_t)(sSecond % 10)]);

    snprintf(rtc_time_str, sizeof(rtc_time_str), "%04u-%02u-%02u",
             (unsigned)sYear, (unsigned)sMonth, (unsigned)sDay);
    lcd_draw_utf8_string(0, 0, rtc_time_str);

    switch (sWeekday)
    {
    case 1:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期一");
        break;
    case 2:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期二");
        break;
    case 3:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期三");
        break;
    case 4:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期四");
        break;
    case 5:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期五");
        break;
    case 6:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期六");
        break;
    case 7:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期日");
        break;
    default:
        lcd_draw_utf8_string(64 - 18, 64 - 12, "星期？");
        break;
    }

    // 绘制"设置"按钮，当s_user_index==0时反色
    if (s_user_index == 1)
    {
        lcd_draw_utf8_string(0, 64 - 12, "设置");
        lcd_set_driver_mode(write_1);
        lcd_fill_box(128 - 12 * 2 - 4, 64 - 12, 128 - 4, 64); // 反色背景矩形
        lcd_set_driver_mode(write_0);
        lcd_draw_utf8_string(128 - 12 * 2 - 4, 64 - 12, "菜单");
    }

    else if (s_user_index == 0)
    {
        lcd_draw_utf8_string(128 - 12 * 2 - 4, 64 - 12, "菜单");
        lcd_set_driver_mode(write_1);
        lcd_fill_box(0, 64 - 12, 0 + 12 * 2 + 4, 64); // 反色背景矩形
        lcd_set_driver_mode(write_0);
        lcd_draw_utf8_string(0, 64 - 12, "设置");
    }

    return 1;
}
