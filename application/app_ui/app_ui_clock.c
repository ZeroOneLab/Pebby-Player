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
#include "app_settings_ui.h"
#if APP_USB_AUDIO_EN
#include "app_usb.h"
#endif

#if APP_AUDIO_EN
#include "audio_svc.h"
#endif
#if APP_PLAYER_EN
#include "app_ui_player.h"
#endif

#if APP_POWER_EN
#include "app_power.h"
#endif

#include "error_code.h"
#include "os_svc.h"
#include "time_svc.h"

#include <stdio.h>
#include <string.h>

int16_t g_app_clock_year = 2000;
int16_t g_app_clock_month = 1;
int16_t g_app_clock_day = 1;
int16_t g_app_clock_hour = 0;
int16_t g_app_clock_minute = 0;
int16_t g_app_clock_second = 0;

static uint8_t  sHour, sMinute, sSecond;
static uint16_t sYear;
static uint8_t  sMonth, sDay, sWeekday;

static uint8_t s_clock_dirty = 1u;
#if APP_POWER_EN && APP_USB_AUDIO_EN
static uint8_t s_clock_shown_uac;
#endif
static uint32_t s_last_update_ms;
#if APP_PLAYER_EN
static uint8_t s_clock_music_playing;
#endif

#if APP_AUDIO_EN
#define CLOCK_VOLUME_TIP_MS 1000u

static uint32_t s_clock_volume_update_ms;
static uint8_t s_clock_volume_visible;
static uint8_t s_clock_volume_changed;
static uint8_t s_clock_volume;

static void clock_adjust_volume(int8_t step)
{
    uint8_t volume;

    (void)audio_svc_get_volume(&volume);
    int16_t target = (int16_t)volume + step;
    if (target >= 0 && target <= (int16_t)AUDIO_DEV_VOLUME_MAX) {
        (void)audio_svc_set_volume((uint8_t)target);
        volume = (uint8_t)target;
        s_clock_volume_changed = 1u;
    }
    s_clock_volume = volume;
    s_clock_volume_update_ms = os_svc_get_tick_ms();
    s_clock_volume_visible = 1u;
    s_clock_dirty = 1u;
}

/* 连按只更新内存，收起音量浮层时保存本轮调整。 */
static void clock_close_volume_tip(void)
{
    s_clock_volume_visible = 0u;
    s_clock_dirty = 1u;
    if (s_clock_volume_changed) {
        s_clock_volume_changed = 0u;
        app_ui_audio_volume_save();
    }
}
#endif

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
#if APP_AUDIO_EN
    if (s_clock_volume_visible) clock_close_volume_tip();
#endif
    lcd_clear_gram();
}

/** @brief 时钟主循环：RTC 每秒同步一次；显示刷新由 dirty 控制 */
void app_clock_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();

#if APP_AUDIO_EN
    if (s_clock_volume_visible && now - s_clock_volume_update_ms >= CLOCK_VOLUME_TIP_MS)
        clock_close_volume_tip();
#endif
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
    } else if (key == 2u && key_value == start_short_press) {
        /* 保留已有历史，给常规返回路径预留一条快捷入口记录。 */
        menu_history_t history = {0};
        Push_menu_historyPar(history);
        wegui_enter_menu(&s_clock_quick_settings);
        wegui_mlist_set_cursor_id(1u);
#if APP_PLAYER_EN
    } else if (key == 5u && key_value == start_long_press) {
        app_player_ui_now_playing();
#endif
#if APP_AUDIO_EN
    } else if ((key == 1u || key == 3u) &&
               (key_value == start_short_press || key_value == start_long_press ||
                key_value == long_press_trig || key_value == long_long_press_trig)) {
        clock_adjust_volume(key == 1u ? 1 : -1);
        return;
#endif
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
int16_t g_app_clock_alarm = 7 * 60 * 2; /**< 午夜起分钟数 × 2，最低位为启用。 */
static uint16_t s_alarm_edit_time;
static uint8_t s_alarm_field;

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
    if (time_svc_take_alarm()) app_ui_screen_notify_alarm(now_ms);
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

uint32_t app_clock_countdown_sleep_budget(uint32_t now_ms, uint32_t max_ms)
{
    uint32_t remaining;

    if (s_countdown.state != CLOCK_TIMER_RUNNING) return max_ms;
    remaining = countdown_remaining(now_ms);
    return remaining < max_ms ? remaining : max_ms;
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

/* 30px 数字为标题、进度和按键各保留独立区域。 */
static void clock_draw_digits(int16_t x, uint32_t minutes, uint32_t seconds)
{
    static const uint8_t masks[] = {0x3Fu, 0x06u, 0x5Bu, 0x4Fu, 0x66u, 0x6Du, 0x7Du, 0x07u, 0x7Fu, 0x6Fu};
    static const uint8_t segments[7][4] = {
        {3, 0, 14, 2}, {15, 3, 17, 12}, {15, 17, 17, 26},
        {3, 27, 14, 29}, {0, 17, 2, 26}, {0, 3, 2, 12}, {3, 13, 14, 16},
    };
    uint8_t digits[] = {(uint8_t)(minutes / 10u), (uint8_t)(minutes % 10u),
                        (uint8_t)(seconds / 10u), (uint8_t)(seconds % 10u)};

    for (uint8_t i = 0u; i < 4u; i++) {
        if (i == 2u) {
            lcd_fill_box(x + 2, 23, x + 4, 25);
            lcd_fill_box(x + 2, 33, x + 4, 35);
            x += 10;
        }
        for (uint8_t segment = 0u; segment < 7u; segment++) {
            const uint8_t *box = segments[segment];
            if (masks[digits[i]] & (1u << segment))
                lcd_fill_box(x + box[0], 14 + box[1], x + box[2], 14 + box[3]);
        }
        x += 21;
    }
}

static void clock_draw_presets(void)
{
    char text[3];

    for (uint8_t i = 0u; i < sizeof(s_countdown_presets); i++) {
        int16_t x = (int16_t)(56 + 17 * i);

        if (s_countdown_minutes == s_countdown_presets[i]) {
            lcd_fill_box(x - 1, 0, x + 14, 11);
            lcd_set_driver_mode(write_0);
        }
        snprintf(text, sizeof(text), "%u", (unsigned)s_countdown_presets[i]);
        lcd_draw_utf8_string(x, 0, text);
        lcd_set_driver_mode(write_1);
    }
}

uint8_t app_clock_tools_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t stopwatch = wegui.menu == &m_clock_stopwatch;
    uint8_t chinese = wegui.setting.language == zh_CN;
    uint32_t now_ms = os_svc_get_tick_ms();
    uint32_t value, seconds;
    char fraction[4];
    char *title;
    char *status = NULL;
    char *action;
    char *right;
    uint8_t state = stopwatch ? s_stopwatch.state : s_countdown.state;

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;

    if (stopwatch) {
        value = stopwatch_elapsed(now_ms) / 10u;
        seconds = value / 100u;
        title = chinese ? "秒表" : "Stopwatch";
        right = chinese ? "清零>" : "Reset>";
    } else if (s_edit_minutes || s_countdown.state == CLOCK_TIMER_IDLE) {
        seconds = (uint32_t)(s_edit_minutes ? s_edit_minutes : s_countdown_minutes) * 60u;
        value = seconds;
        title = s_edit_minutes ? (chinese ? "自定义" : "Custom") : (chinese ? "倒计时" : "Countdown");
        status = s_edit_minutes ? (chinese ? "上下调分钟" : "Up/Down") :
                                  (chinese ? "到点亮屏" : "Lights up");
        right = s_edit_minutes ? NULL : (chinese ? "编辑>" : "Edit>");
    } else {
        seconds = (countdown_remaining(now_ms) + 999u) / 1000u;
        value = seconds;
        title = chinese ? "倒计时" : "Countdown";
        right = state == CLOCK_TIMER_DONE ? (chinese ? "清零>" : "Reset>") :
                                           (chinese ? "取消>" : "Cancel>");
    }
    if (state == CLOCK_TIMER_RUNNING) {
        status = chinese ? "计时中" : "Running";
        action = chinese ? "暂停" : "Pause";
    } else if (state == CLOCK_TIMER_PAUSED) {
        status = chinese ? "已暂停" : "Paused";
        action = chinese ? "继续" : "Resume";
    } else if (state == CLOCK_TIMER_DONE) {
        status = chinese ? "已结束" : "Done";
        action = stopwatch ? NULL : (chinese ? "重开" : "Restart");
    } else {
        action = chinese ? "开始" : "Start";
    }
    if (!wegui.redraw && wegui.tip.state == FREE && value == s_tools_drawn_value) return 0u;
    s_tools_drawn_value = value;

    lcd_clear_gram();
    app_ui_draw_text_row(0, title, NULL, status);
    if (!stopwatch && state == CLOCK_TIMER_IDLE && !s_edit_minutes) clock_draw_presets();
    lcd_draw_line(1, 12, SCREEN_WIDTH - 2, 12);
    clock_draw_digits(stopwatch ? 8 : 18, seconds / 60u, seconds % 60u);
    if (stopwatch) {
        snprintf(fraction, sizeof(fraction), ".%02u", (unsigned)(value % 100u));
        lcd_draw_utf8_string(102, 32, fraction);
    } else if (state != CLOCK_TIMER_IDLE) {
        uint32_t total = (uint32_t)s_countdown_minutes * 60u;
        uint32_t filled = (total - seconds) * 116u / total;

        lcd_draw_box(4, 46, 123, 50);
        if (filled) lcd_fill_box(6, 47, (int16_t)(5u + filled), 49);
    }
    app_ui_draw_text_row(52, s_edit_minutes && !stopwatch ? (chinese ? "<取消" : "<Cancel")
                        : (chinese ? "<返回" : "<Back"), action, right);
    return 1u;
}

void app_clock_alarm_apply(void)
{
    (void)time_svc_set_daily_alarm((uint16_t)g_app_clock_alarm / 2u,
                                  (uint8_t)(g_app_clock_alarm & 1));
}

static uint8_t clock_alarm_save(int16_t value)
{
    int16_t previous = g_app_clock_alarm;

    if (time_svc_set_daily_alarm((uint16_t)value / 2u, (uint8_t)(value & 1)) == ERR_OK) {
        g_app_clock_alarm = value;
        if (app_settings_ui_save(APP_SETTING_ALARM) == ERR_OK) return 1u;
        g_app_clock_alarm = previous;
    }
    app_clock_alarm_apply();
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "保存失败" : "Save failed", 2500u);
    return 0u;
}

void app_clock_alarm_begin(void)
{
    s_alarm_field = 0u;
    wegui.redraw = 1u;
}

void app_clock_alarm_key(uint8_t key, Key_return_t event)
{
    if (event != start_short_press &&
        (!s_alarm_field || (key != 1u && key != 3u) ||
         (event != long_press_trig && event != long_long_press_trig))) return;

    if (!s_alarm_field) {
        if (key == 2u) {
            (void)wegui_mlist_Back_menu();
            wegui_wait_key_release();
            return;
        }
        if (key == 4u) {
            s_alarm_edit_time = (uint16_t)g_app_clock_alarm / 2u;
            s_alarm_field = 1u;
        } else if (key == 5u) (void)clock_alarm_save((int16_t)(g_app_clock_alarm ^ 1));
    } else if (key == 2u) s_alarm_field = 0u;
    else if (key == 4u) s_alarm_field = (uint8_t)(3u - s_alarm_field);
    else if (key == 5u) {
        int16_t value = (int16_t)(s_alarm_edit_time * 2u + (unsigned)(g_app_clock_alarm & 1));
        if (clock_alarm_save(value)) s_alarm_field = 0u;
    } else if (key == 1u || key == 3u) {
        uint16_t hours = s_alarm_edit_time / 60u;
        uint16_t minutes = s_alarm_edit_time % 60u;

        if (s_alarm_field == 1u) hours = (uint16_t)((hours + (key == 1u ? 1u : 23u)) % 24u);
        else minutes = (uint16_t)((minutes + (key == 1u ? 1u : 59u)) % 60u);
        s_alarm_edit_time = (uint16_t)(hours * 60u + minutes);
    }
    wegui.redraw = 1u;
}

uint8_t app_clock_alarm_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    uint8_t enabled = (uint8_t)(g_app_clock_alarm & 1);
    uint16_t minute = s_alarm_field ? s_alarm_edit_time : (uint16_t)g_app_clock_alarm / 2u;

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on() || (!wegui.redraw && wegui.tip.state == FREE)) return 0u;
    lcd_clear_gram();
    app_ui_draw_text_row(0, chinese ? "亮屏闹钟" : "Visual alarm", NULL, s_alarm_field ?
                         (chinese ? "上下调整" : "Up/Down") :
                         enabled ? (chinese ? "已开启" : "On") : (chinese ? "已关闭" : "Off"));
    lcd_draw_line(1, 12, SCREEN_WIDTH - 2, 12);
    clock_draw_digits(18, minute / 60u, minute % 60u);
    if (s_alarm_field) {
        int16_t left = s_alarm_field == 1u ? 18 : 70;

        lcd_draw_line(left, 47, left + 38, 47);
        app_ui_draw_text_row(52, chinese ? "<取消" : "<Cancel", chinese ? "保存" : "Save",
                             s_alarm_field == 1u ? (chinese ? "分钟>" : "Min>") :
                                                   (chinese ? "小时>" : "Hour>"));
    } else {
        app_ui_draw_text_row(52, chinese ? "<返回" : "<Back",
                             enabled ? (chinese ? "关闭" : "Off") : (chinese ? "开启" : "On"),
                             chinese ? "编辑>" : "Edit>");
    }
    return 1u;
}

/* 顶栏用两位电量百分比，为日期和图标留出均匀间距。 */
static void clock_draw_status(void)
{
    char date[16];
    int16_t x = 2;

    snprintf(date, sizeof(date), "%04u-%02u-%02u",
             (unsigned)sYear, (unsigned)sMonth, (unsigned)sDay);
    /* 日期分隔符占 5 列，两侧各留 1 列给数字。 */
    for (const char *ch = date; *ch; ch++) {
        if (*ch == '-') {
            lcd_draw_line(x + 1, 5, x + 3, 5);
            x += 5;
        } else {
            lcd_draw_ascii(x, 0, *ch);
            x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
        }
    }

#if APP_SD0_DEV_EN
    /* 缺卡斜杠与音符同斜率，上下各露出 1 行。 */
    static const uint8_t sd_icons[][22] = {
        [APP_UI_SD_ABSENT] = {
            0x00, 0xFE, 0x02, 0x02, 0xC2, 0x32, 0x0E, 0x03, 0x04, 0xF8, 0x00,
            0x00, 0x01, 0x01, 0x03, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
        },
        [APP_UI_SD_READY] = {
            0x00, 0xFE, 0x02, 0x1A, 0x02, 0x1A, 0x02, 0x1A, 0x04, 0xF8, 0x00,
            0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
        },
        [APP_UI_SD_UNAVAILABLE] = {
            0x00, 0xFE, 0x02, 0x02, 0x02, 0xBA, 0x02, 0x02, 0x04, 0xF8, 0x00,
            0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00,
        },
    };

    lcd_draw_bitmap(62, APP_UI_POWER_Y - 1, 11, 10,
                    sd_icons[app_ui_screen_sd_status()]);
#endif

#if APP_PLAYER_EN
    /* 斜杠叠加在完整音符上，从两个符干之间穿过，上下各露出 1 行。 */
    static const uint8_t music_icons[][20] = {
        {0x80, 0xC0, 0xFC, 0x04, 0xC4, 0x36, 0x0E, 0xC7, 0xE6, 0x7E,
         0x01, 0x01, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
        {0x80, 0xC0, 0xFC, 0x04, 0x04, 0x06, 0x06, 0xC6, 0xE6, 0x7E,
         0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    };

    lcd_draw_bitmap(76, APP_UI_POWER_Y - 1, 10, 10,
                    music_icons[s_clock_music_playing]);
#endif

#if APP_POWER_EN
    int16_t percent_x = 108;
    app_power_status_t power;
    int power_rc = app_power_get_status(&power);
    char percent[sizeof("100%")] = "--%";

    app_ui_draw_battery(89, APP_UI_POWER_Y, power_rc == ERR_OK ? &power : NULL);
    if (power_rc == ERR_OK && app_ui_power_shows_external(&power)) {
#if APP_USB_AUDIO_EN
        if (!power.rechecking) {
            uint8_t enabled;

            /* 总线可能先于供电采样掉线，声卡模式仍开启时保留已显示的 UAC。 */
            if (app_usb_audio_is_ready()) s_clock_shown_uac = 1u;
            else if (s_clock_shown_uac && app_usb_audio_get(&enabled) == ERR_OK && !enabled)
                s_clock_shown_uac = 0u;
        }
        lcd_draw_utf8_string(percent_x, 0, s_clock_shown_uac ? "UAC" : "USB");
#else
        lcd_draw_utf8_string(percent_x, 0, "USB");
#endif
        return;
    }
#if APP_USB_AUDIO_EN
    s_clock_shown_uac = 0u;
#endif
    if (power_rc == ERR_OK && power.supply == APP_POWER_SUPPLY_BATTERY && power.percent <= 100u) {
        snprintf(percent, sizeof(percent), "%u%%", (unsigned)power.percent);
        if (power.percent == 100u) percent_x = SCREEN_WIDTH - (int16_t)lcd_get_utf8_string_xlen(percent);
    }
    lcd_draw_utf8_string(percent_x, 0, percent);
#endif
}

uint8_t app_clock_refresh(uint8_t ui_farmes, uint16_t time_count)
{
    const int16_t x_offset = -1;
    const int16_t digit_y = 11;
    const int16_t colon_y = 7; /* 按字形可见像素与大数字垂直居中。 */

#if APP_PLAYER_EN
    audio_state_t state;
    (void)audio_svc_get_state(&state);
    uint8_t music_playing = state == AUDIO_STATE_PLAYING;

    if (s_clock_music_playing != music_playing) {
        s_clock_music_playing = music_playing;
        s_clock_dirty = 1u;
    }
#endif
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

    const int16_t footer_margin = 2;
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *left = chinese ? "<设置" : "<Set";
    char *right = chinese ? "菜单>" : "Menu>";
    int16_t right_x = SCREEN_WIDTH - footer_margin - (int16_t)lcd_get_utf8_string_xlen(right);

    /* 音量浮层画在时钟页内，连续按键仍由时钟页处理。 */
#if APP_AUDIO_EN
    if (s_clock_volume_visible && wegui.tip.state == FREE) {
        char volume_text[20];
        const int16_t box_width = 60;
        int16_t left_end = footer_margin + (int16_t)lcd_get_utf8_string_xlen(left);
        int16_t box_left = left_end + (right_x - left_end - box_width) / 2;

        snprintf(volume_text, sizeof(volume_text), chinese ?
                 "音量%2u/%u" : "Vol %2u/%u", (unsigned)s_clock_volume, (unsigned)AUDIO_DEV_VOLUME_MAX);
        int16_t text_x = box_left + (box_width - (int16_t)lcd_get_utf8_string_xlen(volume_text)) / 2;
        lcd_fill_box(box_left, SCREEN_HIGH - 14, box_left + box_width - 1, SCREEN_HIGH - 1);
        lcd_set_driver_mode(write_0);
        lcd_draw_utf8_string(text_x, SCREEN_HIGH - 13, volume_text);
        lcd_set_driver_mode(write_1);
    } else
#endif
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

    lcd_draw_utf8_string(footer_margin, SCREEN_HIGH - 12, left);
    lcd_draw_utf8_string(right_x, SCREEN_HIGH - 12, right);

    return 1;
}
