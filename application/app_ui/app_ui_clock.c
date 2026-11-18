#include "lcd_driver.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"
#include "lcd_wegui_tip.h"

#include "app_config.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_clock.h"
#include "app_ui_screen.h"

#if APP_POWER_EN
#include "app_power.h"
#endif

#include "error_code.h"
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

static uint8_t s_clock_dirty = 1u;
static uint32_t s_last_update_ms;

/* 快捷入口沿用原来的 RTC 滑条，左键回到时钟画面。 */
static menu_t s_clock_quick_settings = {
    .fatherMenu = &m_clock_show,
    .subMenu = &m_clock_time_settings_year,
    .titel = { .str_zh_CN = "时钟设置", .str_en_US = "Set Time" },
    .menuType = mList,
};

/* 时钟位图：11 个 20×40 字形（数字 0~9 + 冒号），每字形 100 字节、下 8 点对齐逐行扫描。
 * 定义在本文件而非头文件：头文件里的 static 数组会被每个包含它的 .c 各实例化一份。
 * 补字模出自配套工具 WeGui Tool。 */
static const uint8_t image_clock_time[11][100] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xF0, 0x7C, 0x0E, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x06, 0x7C, 0xF0, 0x80, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x03, 0x1F, 0x7C, 0xE0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x7C, 0x1F, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"0",0*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x02, 0x02, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF,
     0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x03, 0x02, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00}, /*"1",1*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x78, 0xFE, 0xFE, 0xE3, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x07, 0xFE, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80,
     0xC0, 0x60, 0x30, 0x18, 0x0F, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x60, 0x38, 0x0C, 0x06, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x03, 0x00, 0x00, 0x00, 0x00}, /*"2",2*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x3E, 0x3B, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x07, 0xFE, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x08, 0x08,
     0x08, 0x1C, 0x16, 0x33, 0xE1, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x70, 0xF8, 0xF8, 0xB0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x7F, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x03, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"3",3*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x30, 0x1C, 0x06, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x60, 0x30, 0x0C, 0x06, 0x01, 0x00, 0x00,
     0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x03, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0xFF, 0xFF, 0x02, 0x02, 0x02, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x02, 0x02, 0x02, 0x03, 0x03, 0x03, 0x02, 0x02, 0x02, 0x00, 0x00}, /*"4",4*/
    {0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0x7F, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F, 0x18, 0x0C, 0x04, 0x02, 0x02, 0x02,
     0x02, 0x02, 0x06, 0x0C, 0x38, 0xF0, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x38, 0xFC, 0xFC, 0x1C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xE0, 0x7F, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x03, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"5",5*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0x38, 0x04, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0F, 0x0F, 0x0E, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x30, 0x18, 0x04, 0x04, 0x02, 0x02,
     0x02, 0x02, 0x02, 0x06, 0x0C, 0x38, 0xF0, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x07, 0x3F, 0x78, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xE0, 0x7F, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"6",6*/
    {0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1C, 0x07, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x81, 0xE1, 0x79, 0x0D, 0x07, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0,
     0xF8, 0x7E, 0x07, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x03, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"7",7*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF8, 0xFE, 0x87, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x07, 0xFE, 0xF8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC3, 0x67, 0x37, 0x1E, 0x0E, 0x1C,
     0x1C, 0x38, 0x38, 0x74, 0xE6, 0xC3, 0x81, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3F, 0x7F, 0xC1, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC3, 0x7F, 0x3F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"8",8*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xF0, 0xFC, 0x0E, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x02, 0x0C, 0xF8, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x07, 0x1F, 0x38, 0x60, 0xC0, 0x80, 0x80, 0x80,
     0x80, 0x80, 0x40, 0x60, 0x30, 0x18, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0xE0, 0xE0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0x70, 0x3E, 0x0F, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x02, 0x02, 0x02, 0x02, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*"9",9*/
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x07,
     0x07, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0xC0, 0xC0, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x03, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, /*":",10*/
};

/* 设置失败后尝试回读；回读失败则保留最近的缓存，并明确提示。 */
static void app_clock_set_failed(void)
{
    uint16_t year;
    uint8_t month, day, weekday, hour, minute, second;
    int ret = time_svc_get_time(&hour, &minute, &second);

    if (ret == ERR_OK)
        ret = time_svc_get_date(&year, &month, &day, &weekday);
    if (ret == ERR_OK) {
        sYear = year;
        sMonth = month;
        sDay = day;
        sWeekday = weekday;
        sHour = hour;
        sMinute = minute;
        sSecond = second;
    }

    g_app_clock_year   = sYear;
    g_app_clock_month  = sMonth;
    g_app_clock_day    = sDay;
    g_app_clock_hour   = sHour;
    g_app_clock_minute = sMinute;
    g_app_clock_second = sSecond;
    s_clock_dirty = 1u;

    char *message = ret == ERR_OK ?
        (wegui.setting.language == zh_CN ? "时间设置失败" : "Time set failed") :
        (wegui.setting.language == zh_CN ? "设置失败\n回读失败" : "Set/read failed");
    wegui_push_message_tip(0, message, 1500u);
}

/** @brief 将年份写入 RTC */
void app_clock_set_year(void)
{
    uint16_t year = (uint16_t)g_app_clock_year;
    if (time_svc_set_date(year, sMonth, sDay) != ERR_OK)
        app_clock_set_failed();
    else
        sYear = year;
}

/** @brief 将月份写入 RTC */
void app_clock_set_month(void)
{
    uint8_t month = (uint8_t)g_app_clock_month;
    if (time_svc_set_date(sYear, month, sDay) != ERR_OK)
        app_clock_set_failed();
    else
        sMonth = month;
}

/** @brief 将日期写入 RTC */
void app_clock_set_day(void)
{
    uint8_t day = (uint8_t)g_app_clock_day;
    if (time_svc_set_date(sYear, sMonth, day) != ERR_OK)
        app_clock_set_failed();
    else
        sDay = day;
}

/** @brief 将小时写入 RTC */
void app_clock_set_hour(void)
{
    uint8_t hour = (uint8_t)g_app_clock_hour;
    if (time_svc_set_time(hour, sMinute, sSecond) != ERR_OK)
        app_clock_set_failed();
    else
        sHour = hour;
}

/** @brief 将分钟写入 RTC */
void app_clock_set_minute(void)
{
    uint8_t minute = (uint8_t)g_app_clock_minute;
    if (time_svc_set_time(sHour, minute, sSecond) != ERR_OK)
        app_clock_set_failed();
    else
        sMinute = minute;
}

/** @brief 将秒写入 RTC */
void app_clock_set_second(void)
{
    uint8_t second = (uint8_t)g_app_clock_second;
    if (time_svc_set_time(sHour, sMinute, second) != ERR_OK)
        app_clock_set_failed();
    else
        sSecond = second;
}

/** @brief 进入时钟界面：清屏并同步 RTC 时间 */
void app_clock_begin(void)
{
    lcd_clear_gram();
    time_svc_get_time(&sHour, &sMinute, &sSecond);
    time_svc_get_date(&sYear, &sMonth, &sDay, &sWeekday);
    s_last_update_ms = os_svc_get_tick_ms();
    s_clock_dirty = 1u;
}

/** @brief 退出时钟界面 */
void app_clock_quit(void)
{
    lcd_clear_gram();
}

/** @brief 时钟主循环：RTC 每秒同步一次；显示刷新由 dirty 控制 */
void app_clock_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();

    if (now - s_last_update_ms < 1000u) return;
    s_last_update_ms = now;

    time_svc_get_time(&sHour, &sMinute, &sSecond);
    time_svc_get_date(&sYear, &sMonth, &sDay, &sWeekday);

    g_app_clock_year   = sYear;
    g_app_clock_month  = sMonth;
    g_app_clock_day    = sDay;
    g_app_clock_hour   = sHour;
    g_app_clock_minute = sMinute;
    g_app_clock_second = sSecond;
    s_clock_dirty = 1u;
}

/** @brief 时钟界面按键处理
 *  @param [in] key:       按键编号
 *  @param [in] key_value: 按键事件类型 */
void app_clock_user_key(uint8_t key, Key_return_t key_value)
{
    if (key == 4u && key_value == start_short_press) {
        /* 直接回到根菜单，丢弃从时钟子菜单进入时的光标历史。 */
        wegui.menuHistoryRing.Lenght = 0u;
        wegui_enter_menu(&m_main);
        wegui_mlist_set_cursor_id(1u);
    } else if ((key == 2u && key_value == start_short_press) ||
               (key == 5u && key_value == start_long_press)) {
        /* 保留已有历史，给常规返回路径预留一条快捷入口记录。 */
        menu_history_t history = {0};
        Push_menu_historyPar(history);
        wegui_enter_menu(&s_clock_quick_settings);
        wegui_mlist_set_cursor_id(1u);
    } else {
        return;
    }
    wegui_wait_key_release();
}

void app_clock_main_back(void)
{
    if (wegui_mlist_get_cursor_id()) {
        wegui_mlist_set_cursor_id(0u);
    } else {
        wegui.menuHistoryRing.Lenght = 0u;
        wegui_enter_menu(&m_clock_show);
    }
    wegui_wait_key_release();
}

#define STOPWATCH_MAX_MS (100u * 60000u - 10u)
#define COUNTDOWN_MAX_MINUTES 99u

enum { CLOCK_TIMER_IDLE, CLOCK_TIMER_RUNNING, CLOCK_TIMER_PAUSED, CLOCK_TIMER_DONE };

typedef struct {
    uint32_t started_ms;
    uint32_t value_ms; /**< 秒表已累计时间，或倒计时开始本段时的剩余时间。 */
    uint8_t state;
} clock_timer_t;

static clock_timer_t s_stopwatch;
static clock_timer_t s_countdown;
static const uint8_t s_countdown_presets[] = {1u, 5u, 10u, 25u};
static uint8_t s_countdown_preset;
static uint8_t s_countdown_minutes = 1u;
static uint8_t s_edit_minutes; /**< 为零表示未编辑。 */
static uint32_t s_tools_drawn_value;

static uint32_t stopwatch_elapsed(uint32_t now_ms)
{
    uint32_t value = s_stopwatch.value_ms;
    if (s_stopwatch.state != CLOCK_TIMER_RUNNING) return value;

    uint32_t elapsed = now_ms - s_stopwatch.started_ms;
    return elapsed >= STOPWATCH_MAX_MS - value ? STOPWATCH_MAX_MS : value + elapsed;
}

static uint32_t countdown_remaining(uint32_t now_ms)
{
    uint32_t elapsed = now_ms - s_countdown.started_ms;
    if (s_countdown.state != CLOCK_TIMER_RUNNING) return s_countdown.value_ms;
    return elapsed < s_countdown.value_ms ? s_countdown.value_ms - elapsed : 0u;
}

/* 按 OS tick 推进计时，页面退出或 OLED 熄灭后继续运行。 */
void app_clock_tools_tick(uint32_t now_ms)
{
    if (s_stopwatch.state == CLOCK_TIMER_RUNNING && stopwatch_elapsed(now_ms) == STOPWATCH_MAX_MS) {
        s_stopwatch.value_ms = STOPWATCH_MAX_MS;
        s_stopwatch.state = CLOCK_TIMER_DONE;
        wegui.redraw = 1u;
    }
    if (s_countdown.state == CLOCK_TIMER_RUNNING && !countdown_remaining(now_ms)) {
        s_countdown.value_ms = 0u;
        s_countdown.state = CLOCK_TIMER_DONE;
        wegui.redraw = 1u;
        app_ui_screen_notify_countdown(now_ms);
    }
}

static void stopwatch_key(uint8_t key, uint32_t now_ms)
{
    if (key == 4u) {
        s_stopwatch.value_ms = 0u;
        s_stopwatch.state = CLOCK_TIMER_IDLE;
    } else if (key == 5u && s_stopwatch.state == CLOCK_TIMER_RUNNING) {
        s_stopwatch.value_ms = stopwatch_elapsed(now_ms);
        s_stopwatch.state = CLOCK_TIMER_PAUSED;
    } else if (key == 5u && s_stopwatch.state != CLOCK_TIMER_DONE) {
        s_stopwatch.started_ms = now_ms;
        s_stopwatch.state = CLOCK_TIMER_RUNNING;
    }
}

static void countdown_start(uint32_t now_ms)
{
    s_countdown.value_ms = (uint32_t)s_countdown_minutes * 60000u;
    s_countdown.started_ms = now_ms;
    s_countdown.state = CLOCK_TIMER_RUNNING;
}

static void countdown_key(uint8_t key, uint32_t now_ms)
{
    if (s_edit_minutes) {
        if (key == 1u && s_edit_minutes < COUNTDOWN_MAX_MINUTES) s_edit_minutes++;
        else if (key == 3u && s_edit_minutes > 1u) s_edit_minutes--;
        else if (key == 2u) s_edit_minutes = 0u;
        else if (key == 5u) {
            s_countdown_minutes = s_edit_minutes;
            s_edit_minutes = 0u;
            countdown_start(now_ms);
        }
        return;
    }
    if (s_countdown.state == CLOCK_TIMER_IDLE) {
        if (key == 1u || key == 3u) {
            uint8_t count = (uint8_t)sizeof(s_countdown_presets);
            s_countdown_preset = (uint8_t)((s_countdown_preset + (key == 3u ? 1u : count - 1u)) % count);
            s_countdown_minutes = s_countdown_presets[s_countdown_preset];
        } else if (key == 4u) s_edit_minutes = s_countdown_minutes;
        else if (key == 5u) countdown_start(now_ms);
    } else if (key == 4u) {
        s_countdown.state = CLOCK_TIMER_IDLE;
    } else if (key == 5u && s_countdown.state == CLOCK_TIMER_RUNNING) {
        s_countdown.value_ms = countdown_remaining(now_ms);
        s_countdown.state = CLOCK_TIMER_PAUSED;
    } else if (key == 5u && s_countdown.state == CLOCK_TIMER_PAUSED) {
        s_countdown.started_ms = now_ms;
        s_countdown.state = CLOCK_TIMER_RUNNING;
    } else if (key == 5u) {
        countdown_start(now_ms);
    }
}

void app_clock_tools_key(uint8_t key, Key_return_t event)
{
    uint8_t stopwatch = wegui.menu == &m_clock_stopwatch;
    uint32_t now_ms = os_svc_get_tick_ms();

    if (event != start_short_press &&
        (stopwatch || !s_edit_minutes || (key != 1u && key != 3u) ||
         (event != long_press_trig && event != long_long_press_trig))) return;

    if (!stopwatch && s_countdown.state == CLOCK_TIMER_RUNNING && !countdown_remaining(now_ms)) {
        app_clock_tools_tick(now_ms);
        return;
    }
    if (key == 2u && (stopwatch || !s_edit_minutes)) {
        (void)wegui_mlist_Back_menu();
        wegui_wait_key_release();
        return;
    }
    if (stopwatch) stopwatch_key(key, now_ms);
    else countdown_key(key, now_ms);
    wegui.redraw = 1u;
}

void app_clock_tools_begin(void)
{
    wegui.redraw = 1u;
}

/* 共用时钟数字位图，时间上下各保留一行操作提示。 */
uint8_t app_clock_tools_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t stopwatch = wegui.menu == &m_clock_stopwatch;
    uint8_t chinese = wegui.setting.language == zh_CN;
    uint32_t now_ms = os_svc_get_tick_ms();
    uint32_t value, seconds;
    char digits[6];
    char *title;
    char *hint;

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;

    if (stopwatch) {
        value = stopwatch_elapsed(now_ms) / 10u;
        seconds = value / 100u;
        title = chinese ? "秒表" : "Stopwatch";
        if (s_stopwatch.state == CLOCK_TIMER_RUNNING)
            hint = chinese ? "中暂停 右清零" : "Center pause >Reset";
        else if (s_stopwatch.state == CLOCK_TIMER_PAUSED)
            hint = chinese ? "中继续 右清零" : "Center resume >Reset";
        else if (s_stopwatch.state == CLOCK_TIMER_DONE)
            hint = chinese ? "右清零 左返回" : "<Back      Reset>";
        else
            hint = chinese ? "中开始 左返回" : "<Back  Center start";
    } else if (s_edit_minutes || s_countdown.state == CLOCK_TIMER_IDLE) {
        seconds = (uint32_t)(s_edit_minutes ? s_edit_minutes : s_countdown_minutes) * 60u;
        value = seconds;
        title = s_edit_minutes ? (chinese ? "上下调分钟" : "Up/Down: minutes") :
                               (chinese ? "上下预设 右自定义" : "Up/Down  Custom>");
        hint = chinese ? "中开始 左返回" : "<Back  Center start";
    } else {
        seconds = (countdown_remaining(now_ms) + 999u) / 1000u;
        value = seconds;
        title = chinese ? "倒计时" : "Countdown";
        if (s_countdown.state == CLOCK_TIMER_RUNNING)
            hint = chinese ? "中暂停 右取消" : "Center pause >Reset";
        else if (s_countdown.state == CLOCK_TIMER_PAUSED)
            hint = chinese ? "中继续 右取消" : "Center resume >Reset";
        else {
            title = chinese ? "倒计时结束" : "Timer done";
            hint = chinese ? "中重开 右返回" : "Center again >Reset";
        }
    }
    if (!wegui.redraw && wegui.tip.state == FREE && value == s_tools_drawn_value) return 0u;
    s_tools_drawn_value = value;

    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    app_ui_draw_centered_text(0, title);
    snprintf(digits, sizeof(digits), "%02u:%02u", (unsigned)(seconds / 60u), (unsigned)(seconds % 60u));
    for (uint8_t i = 0u; i < 5u; i++) {
        uint8_t glyph = i == 2u ? 10u : (uint8_t)(digits[i] - '0');
        lcd_draw_bitmap((int16_t)((stopwatch ? 5u : 14u) + 20u * i), 12, 20, 40, image_clock_time[glyph]);
    }
    if (stopwatch) {
        snprintf(digits, sizeof(digits), ".%02u", (unsigned)(value % 100u));
        lcd_draw_utf8_string(105, 39, digits);
    }
    app_ui_draw_centered_text(52, hint);
    return 1u;
}

/* 顶栏分配固定位置，电池百分比留出 100% 的宽度。 */
static void clock_draw_status(void)
{
    snprintf(rtc_time_str, sizeof(rtc_time_str), "%04u-%02u-%02u",
             (unsigned)sYear, (unsigned)sMonth, (unsigned)sDay);
    lcd_draw_utf8_string(0, 0, rtc_time_str);

#if APP_SD0_DEV_EN
    static const uint8_t sd_icons[][11] = {
        [APP_UI_SD_ABSENT] = {
            0x00, 0xFF, 0xC1, 0xA1, 0x91, 0x89, 0x85, 0x83, 0x82, 0xFC, 0x00,
        },
        [APP_UI_SD_READY] = {
            0x00, 0xFF, 0x81, 0x8D, 0x81, 0x8D, 0x81, 0x8D, 0x82, 0xFC, 0x00,
        },
        [APP_UI_SD_UNAVAILABLE] = {
            0x00, 0xFF, 0x81, 0x81, 0x81, 0xDD, 0x81, 0x81, 0x82, 0xFC, 0x00,
        },
    };

    lcd_draw_bitmap(66, APP_UI_POWER_Y, sizeof(sd_icons[0]), 8,
                    sd_icons[app_ui_screen_sd_status()]);
#endif

#if APP_POWER_EN
    app_power_status_t power;
    int power_rc = app_power_get_status(&power);
    char percent[5] = "--%";

    if (power_rc == ERR_OK && power.supply == APP_POWER_SUPPLY_EXTERNAL) {
        app_ui_draw_power(APP_UI_POWER_X, APP_UI_POWER_Y, &power);
        return;
    }

    app_ui_draw_power(87, APP_UI_POWER_Y, power_rc == ERR_OK ? &power : NULL);
    if (power_rc == ERR_OK && power.supply == APP_POWER_SUPPLY_BATTERY && power.percent <= 100u)
        snprintf(percent, sizeof(percent), "%u%%", (unsigned)power.percent);
    lcd_draw_utf8_string(104, 0, percent);
#endif
}

uint8_t app_clock_refresh(uint8_t ui_farmes, uint16_t time_count)
{
    const int16_t x_offset = -1;
    const int16_t digit_y = 11;
    const int16_t colon_y = 7; /* 按字形可见像素与大数字垂直居中。 */

    if (!s_clock_dirty && wegui.tip.state == FREE && !wegui.redraw) return 0;
    /* 弹窗结束后再刷一帧，立即清除退出动画留在顶部的像素。 */
    s_clock_dirty = wegui.tip.state != FREE;

    lcd_clear_gram();

    lcd_set_driver_mode(write_1);

    lcd_draw_bitmap(32 + x_offset, colon_y, 20, 40, image_clock_time[10]);
    lcd_draw_bitmap(76 + x_offset, colon_y, 20, 40, image_clock_time[10]);

    lcd_draw_bitmap(x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sHour / 10)]);
    lcd_draw_bitmap(20 + x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sHour % 10)]);
    lcd_draw_bitmap(44 + x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sMinute / 10)]);
    lcd_draw_bitmap(64 + x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sMinute % 10)]);
    lcd_draw_bitmap(88 + x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sSecond / 10)]);
    lcd_draw_bitmap(108 + x_offset, digit_y, 20, 40, image_clock_time[(uint8_t)(sSecond % 10)]);

    clock_draw_status();

    {
        static const char *const weekdays[] = {
            "星期?", "星期一", "星期二", "星期三",
            "星期四", "星期五", "星期六", "星期日"
        };
        static const char *const weekdays_en[] = {
            "---", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"
        };
        uint8_t index = sWeekday < sizeof(weekdays) / sizeof(weekdays[0]) ? sWeekday : 0u;
        char *weekday = (char *)(wegui.setting.language == zh_CN ? weekdays[index] : weekdays_en[index]);
        lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - lcd_get_utf8_string_xlen(weekday)) / 2),
                             SCREEN_HIGH - 12, weekday);
    }

    {
        uint8_t chinese = wegui.setting.language == zh_CN;
        char *left = chinese ? "<设置" : "<Set";
        char *right = chinese ? "菜单>" : "Menu>";
        int16_t right_x = (int16_t)(SCREEN_WIDTH - 4 - lcd_get_utf8_string_xlen(right));

        lcd_draw_utf8_string(2, SCREEN_HIGH - 12, left);
        lcd_draw_utf8_string(right_x, SCREEN_HIGH - 12, right);
    }

    return 1;
}
