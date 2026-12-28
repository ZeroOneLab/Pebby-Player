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
#include "app_ui_system.h"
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

/* 首页保留实时值，调时只在内存中预览，确认后一次提交。 */
static time_calendar_t s_clock_home = { .year = TIME_YEAR_MIN, .month = 1u, .day = 1u };
enum { CLOCK_EDIT_WAIT_RTC, CLOCK_EDIT_READY, CLOCK_EDIT_SAVE_FAILED };
static struct {
    time_calendar_t value;  /**< 当前有效的预览值 */
    time_calendar_t draft;  /**< 仅 changed 标记的字段有效，经过短月也保留原来选的日 */
    uint32_t last_step_ms;
    time_field_t field;
    uint8_t changed;
    uint8_t state;
    uint8_t from_home;
} s_clock_edit;

static uint8_t s_clock_dirty = 1u;
#if APP_POWER_EN && APP_USB_AUDIO_EN
static uint8_t s_clock_shown_uac;
#endif
static uint32_t s_last_update_ms;
#if APP_PLAYER_EN
static uint8_t s_clock_music_active;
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

/* 时钟位图：10 个 20×40 数字，每字形 100 字节、下 8 点对齐逐行扫描。
 * 定义在本文件而非头文件：头文件里的 static 数组会被每个包含它的 .c 各实例化一份。
 * 补字模出自配套工具 WeGui Tool。 */
static const uint8_t image_clock_time[10][100] = {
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
};

/* 仅取 lcd_res.c 中宋体 12×24 的数字，避免为秒钟链接整套 ASCII 字库。 */
static const uint8_t clock_small_digits[10][36] = {
    {0x00, 0x00, 0xC0, 0xE0, 0x30, 0x10, 0x10, 0x10, 0x60, 0xC0, 0x80, 0x00,
     0x00, 0xFE, 0xFF, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00,
     0x00, 0x00, 0x07, 0x0F, 0x18, 0x10, 0x10, 0x18, 0x0C, 0x07, 0x03, 0x00}, /* 0 */
    {0x00, 0x00, 0x00, 0x40, 0x40, 0xC0, 0xF0, 0x00, 0x00, 0x00, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x10, 0x10, 0x1F, 0x1F, 0x18, 0x10, 0x10, 0x00, 0x00}, /* 1 */
    {0x00, 0x00, 0xC0, 0x20, 0x10, 0x10, 0x10, 0x10, 0x30, 0xE0, 0xC0, 0x00,
     0x00, 0x01, 0x03, 0x03, 0x00, 0x80, 0x40, 0x30, 0x18, 0x0F, 0x03, 0x00,
     0x00, 0x18, 0x1C, 0x12, 0x11, 0x10, 0x10, 0x10, 0x10, 0x18, 0x1E, 0x00}, /* 2 */
    {0x00, 0x00, 0xE0, 0xA0, 0x10, 0x10, 0x10, 0x30, 0xE0, 0xC0, 0x00, 0x00,
     0x00, 0x00, 0x01, 0x01, 0x00, 0x10, 0x10, 0x18, 0x2F, 0xE7, 0x80, 0x00,
     0x00, 0x02, 0x0F, 0x0B, 0x10, 0x10, 0x10, 0x10, 0x08, 0x0F, 0x07, 0x00}, /* 3 */
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xE0, 0xF0, 0x00, 0x00, 0x00,
     0x00, 0xC0, 0xB0, 0x98, 0x86, 0x83, 0x80, 0xFF, 0xFF, 0x80, 0x80, 0x80,
     0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x10, 0x1F, 0x1F, 0x10, 0x10, 0x00}, /* 4 */
    {0x00, 0x00, 0xC0, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x00,
     0x00, 0x00, 0x1F, 0x08, 0x04, 0x04, 0x04, 0x04, 0x0C, 0xF8, 0xF0, 0x00,
     0x00, 0x02, 0x0F, 0x0B, 0x10, 0x10, 0x10, 0x10, 0x08, 0x0F, 0x03, 0x00}, /* 5 */
    {0x00, 0x00, 0x80, 0xE0, 0x20, 0x10, 0x10, 0x10, 0x70, 0x60, 0x00, 0x00,
     0x00, 0xFE, 0xFF, 0x18, 0x08, 0x04, 0x04, 0x04, 0x0C, 0xF8, 0xF0, 0x00,
     0x00, 0x01, 0x07, 0x0E, 0x18, 0x10, 0x10, 0x10, 0x18, 0x0F, 0x07, 0x00}, /* 6 */
    {0x00, 0x00, 0x70, 0x10, 0x10, 0x10, 0x10, 0x10, 0x90, 0x70, 0x30, 0x00,
     0x00, 0x00, 0x00, 0x00, 0x00, 0xE0, 0xF8, 0x0E, 0x03, 0x00, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x00, 0x0E, 0x1F, 0x1F, 0x00, 0x00, 0x00, 0x00, 0x00}, /* 7 */
    {0x00, 0x80, 0xE0, 0x20, 0x10, 0x10, 0x10, 0x10, 0x30, 0xE0, 0xC0, 0x00,
     0x00, 0x81, 0xE7, 0x3E, 0x1C, 0x18, 0x18, 0x38, 0x78, 0xE7, 0xC3, 0x00,
     0x00, 0x07, 0x0F, 0x08, 0x10, 0x10, 0x10, 0x10, 0x18, 0x0F, 0x07, 0x00}, /* 8 */
    {0x00, 0x80, 0xE0, 0x20, 0x10, 0x10, 0x10, 0x10, 0x60, 0xC0, 0x80, 0x00,
     0x00, 0x1F, 0x3F, 0x60, 0x40, 0x40, 0x40, 0x20, 0x30, 0xFF, 0xFF, 0x00,
     0x00, 0x00, 0x0C, 0x1C, 0x10, 0x10, 0x10, 0x08, 0x0E, 0x03, 0x00, 0x00}, /* 9 */
};

static void clock_draw_large_pair(int16_t x, uint8_t value)
{
    lcd_draw_bitmap(x, 11, 20, 40, image_clock_time[value / 10u]);
    lcd_draw_bitmap(x + 20, 11, 20, 40, image_clock_time[value % 10u]);
}

static void clock_draw_large_colon(int16_t x)
{
    static const uint8_t dot[] = {0x06, 0x0F, 0x0F, 0x06};
    lcd_draw_bitmap(x, 22, 4, 4, dot);
    lcd_draw_bitmap(x, 37, 4, 4, dot);
}

static void clock_draw_small_pair(int16_t x, int16_t y, uint8_t value)
{
    lcd_draw_bitmap(x, y, 12, 24, clock_small_digits[value / 10u]);
    lcd_draw_bitmap(x + 12, y, 12, 24, clock_small_digits[value % 10u]);
}

/* 两套字模可见像素分别位于 7..33 和 4..20，基线统一到第 44 行。 */
static void clock_draw_time(const time_calendar_t *v)
{
    if (g_app_sys_small_seconds) {
        clock_draw_large_pair(4, v->hour);
        clock_draw_large_colon(46);
        clock_draw_large_pair(52, v->minute);
        lcd_fill_box(94, 31, 95, 32);
        lcd_fill_box(94, 40, 95, 41);
        clock_draw_small_pair(99, 24, v->second);
    } else {
        /* 等大数字调时，光标与两个冒号之间各留一列黑点。 */
        uint8_t edit = wegui.menu == &m_clock_time_settings;
        clock_draw_large_pair(-1, v->hour);
        clock_draw_large_colon(39);
        clock_draw_large_pair(edit ? 44 : 43, v->minute);
        clock_draw_large_colon(edit ? 84 : 83);
        clock_draw_large_pair(edit ? 89 : 87, v->second);
    }
}

static void clock_edit_preview(void)
{
    time_calendar_t next = s_clock_home;
    if (time_svc_merge_calendar(&next, &s_clock_edit.draft, s_clock_edit.changed) == ERR_OK) {
        s_clock_edit.value = next;
        if (s_clock_edit.state == CLOCK_EDIT_WAIT_RTC) s_clock_edit.state = CLOCK_EDIT_READY;
    }
}

static void clock_sync(void)
{
    s_last_update_ms = os_svc_get_tick_ms();
    if (time_svc_get_calendar(&s_clock_home) == ERR_OK && wegui.menu == &m_clock_time_settings)
        clock_edit_preview();
    s_clock_dirty = 1u;
}

void app_clock_begin(void)
{
    lcd_clear_gram();
    if (wegui.menu == &m_clock_time_settings) {
        memset(&s_clock_edit, 0, sizeof(s_clock_edit));
        s_clock_edit.field = TIME_FIELD_HOUR;
    }
    clock_sync();
}

void app_clock_quit(void)
{
#if APP_AUDIO_EN
    if (s_clock_volume_visible) clock_close_volume_tip();
#endif
    lcd_clear_gram();
}

/* 编辑中的数字只由按键改动，其余字段保持走时。 */
void app_clock_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();

#if APP_AUDIO_EN
    if (s_clock_volume_visible && now - s_clock_volume_update_ms >= CLOCK_VOLUME_TIP_MS)
        clock_close_volume_tip();
#endif
    if (now - s_last_update_ms >= 1000u) clock_sync();
}

static uint16_t clock_step(uint16_t value, uint16_t min, uint16_t max, uint8_t up)
{
    if (up) return value == max ? min : value + 1u;
    return value == min ? max : value - 1u;
}

static void clock_edit_step(uint8_t up)
{
    const time_calendar_t *v = &s_clock_edit.value;
    time_calendar_t *draft = &s_clock_edit.draft;

    switch (s_clock_edit.field) {
    case TIME_FIELD_YEAR:
        draft->year = clock_step(v->year, TIME_YEAR_MIN, TIME_YEAR_MAX, up);
        break;
    case TIME_FIELD_MONTH:
        draft->month = (uint8_t)clock_step(v->month, 1u, 12u, up);
        break;
    case TIME_FIELD_DAY:
        draft->day = (uint8_t)clock_step(v->day, 1u, time_svc_month_days(v->year, v->month), up);
        break;
    case TIME_FIELD_HOUR:
        draft->hour = (uint8_t)clock_step(v->hour, 0u, 23u, up);
        break;
    case TIME_FIELD_MINUTE:
        draft->minute = (uint8_t)clock_step(v->minute, 0u, 59u, up);
        break;
    case TIME_FIELD_SECOND:
        draft->second = (uint8_t)clock_step(v->second, 0u, 59u, up);
        break;
    default:
        return;
    }
    s_clock_edit.changed |= TIME_FIELD_BIT(s_clock_edit.field);
    s_clock_edit.state = CLOCK_EDIT_READY;
    clock_edit_preview();
    s_clock_dirty = 1u;
}

static time_field_t clock_next_field(void)
{
    return (time_field_t)((s_clock_edit.field + 1u) % TIME_FIELD_COUNT);
}

static void clock_edit_key(uint8_t key, Key_return_t event)
{
    if (key == 1u || key == 3u) {
        if (s_clock_edit.state == CLOCK_EDIT_WAIT_RTC) return;
        if (event != start_short_press && event != start_long_press &&
            event != long_press_trig && event != long_long_press_trig) return;
        /* 超长按也保持可控的速度，避免每秒扫过一整圈分钟。 */
        uint32_t now = os_svc_get_tick_ms();
        if (event == long_long_press_trig && now - s_clock_edit.last_step_ms < 80u) return;
        s_clock_edit.last_step_ms = now;
        clock_edit_step(key == 1u);
        return;
    }
    if (event != start_short_press) return;
    if (key == 4u && s_clock_edit.state != CLOCK_EDIT_WAIT_RTC) {
        s_clock_edit.field = clock_next_field();
        s_clock_dirty = 1u;
        wegui_wait_key_release();
        return;
    }
    if (key != 2u && key != 5u) return;
    wegui_wait_key_release();
    if (key == 5u) {
        if (s_clock_edit.state == CLOCK_EDIT_WAIT_RTC) {
            clock_sync();
            return;
        }
        if (time_svc_update_calendar(&s_clock_edit.value, s_clock_edit.changed) != ERR_OK) {
            /* 直接在钟面提示，下一次中键即可重试，不让弹窗拦截按键。 */
            s_clock_edit.state = CLOCK_EDIT_SAVE_FAILED;
            s_clock_dirty = 1u;
            return;
        }
    }
    if (s_clock_edit.from_home) wegui_enter_menu(&m_clock_show);
    else (void)wegui_mlist_Back_menu();
}

/** @brief 时钟界面按键处理
 *  @param [in] key:       按键编号
 *  @param [in] key_value: 按键事件类型 */
void app_clock_user_key(uint8_t key, Key_return_t key_value)
{
    if (wegui.menu == &m_clock_time_settings) {
        clock_edit_key(key, key_value);
        return;
    }
    if (key == 4u && key_value == start_short_press) {
        /* 直接回到根菜单，丢弃从时钟子菜单进入时的光标历史。 */
        wegui.menuHistoryRing.Lenght = 0u;
        wegui_enter_menu(&m_main);
        wegui_mlist_set_cursor_id(1u);
    } else if (key == 2u && key_value == start_short_press) {
        /* 首页直达，不占用菜单光标历史。 */
        wegui_enter_menu(&m_clock_time_settings);
        s_clock_edit.from_home = 1u;
#if APP_PLAYER_EN
    } else if (key == 5u && key_value == end_short_press) {
        /* 短按固定进音乐菜单，不受后台播放、暂停或切歌影响。 */
        wegui.menuHistoryRing.Lenght = 0u;
        wegui_enter_menu(&m_music);
        wegui_mlist_set_cursor_id(1u);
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
    wegui.menuHistoryRing.Lenght = 0u;
    wegui_enter_menu(&m_clock_show);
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
static const uint8_t s_countdown_presets[] = {1u, 5u, 10u, 20u, 30u, 45u, 60u};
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
    if (key == 4u && s_stopwatch.state != CLOCK_TIMER_RUNNING) {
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
        right = state == CLOCK_TIMER_RUNNING ? NULL : (chinese ? "清零>" : "Reset>");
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
        if (clock_alarm_save(value)) {
            s_alarm_field = 0u;
            if (!(value & 1))
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                    "时间已保存\n闹钟未开启\n中键开启" : "Time saved\nAlarm off\nOK to enable", 1800u);
        }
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

static void clock_draw_date(const time_calendar_t *v)
{
    char date[16];
    int16_t x = 2;

    snprintf(date, sizeof(date), "%04u-%02u-%02u",
             (unsigned)v->year, (unsigned)v->month, (unsigned)v->day);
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
}

/* 两行圆角各收进 3、1 像素，所有数字选区的上下边缘保持一致。 */
static void clock_highlight(int16_t left, int16_t top, int16_t right, int16_t bottom)
{
    lcd_set_driver_mode(write_inverse);
    lcd_fill_box(left, top + 2, right, bottom - 2);
    lcd_draw_line(left + 1, top + 1, right - 1, top + 1);
    lcd_draw_line(left + 1, bottom - 1, right - 1, bottom - 1);
    lcd_draw_line(left + 3, top, right - 3, top);
    lcd_draw_line(left + 3, bottom, right - 3, bottom);
    lcd_set_driver_mode(write_1);
}

static void clock_draw_editor(void)
{
    static char *const next_zh[] = {"年份>", "月份>", "日期>", "小时>", "分钟>", "秒钟>"};
    static char *const next_en[] = {"Year>", "Month>", "Day>", "Hour>", "Min>", "Sec>"};
    uint8_t chinese = wegui.setting.language == zh_CN;
    const time_calendar_t *v = &s_clock_edit.value;
    time_field_t field = s_clock_edit.field;
    time_field_t next = clock_next_field();
    uint8_t failed = s_clock_edit.state == CLOCK_EDIT_SAVE_FAILED;

    if (s_clock_edit.state == CLOCK_EDIT_WAIT_RTC) {
        app_ui_draw_centered_text(22, chinese ? "读取时间失败" : "Clock read failed");
        app_ui_draw_text_row(52, chinese ? "<返回" : "<Back", chinese ? "重试" : "Retry", NULL);
        return;
    }

    if (field <= TIME_FIELD_DAY) {
        char time[12];
        snprintf(time, sizeof(time), "%02u:%02u:%02u",
                 (unsigned)v->hour, (unsigned)v->minute, (unsigned)v->second);
        lcd_draw_utf8_string(2, 0, time);
        clock_draw_small_pair(4, 19, (uint8_t)(v->year / 100u));
        clock_draw_small_pair(28, 19, (uint8_t)(v->year % 100u));
        lcd_fill_box(55, 31, 60, 32);
        clock_draw_small_pair(64, 19, v->month);
        lcd_fill_box(91, 31, 96, 32);
        clock_draw_small_pair(100, 19, v->day);
    } else {
        clock_draw_date(v);
        clock_draw_time(v);
    }
    if (failed)
        lcd_draw_utf8_string(chinese ? 74 : 72, 0, chinese ? "保存失败" : "Not saved");
    else
        lcd_draw_utf8_string(chinese ? 74 : 84, 0, chinese ? "上下调整" : "Up/Down");

    /* 光标只包住数字，分隔符不反白。关闭小秒钟时另用等大的三个选区。 */
    static const uint8_t boxes[][4] = {
        {2, 20, 52, 42}, {62, 20, 88, 42}, {98, 20, 124, 42},
        {2, 15, 44, 47}, {51, 15, 92, 47}, {97, 25, 123, 47},
        {0, 15, 37, 47}, {44, 15, 82, 47}, {89, 15, 127, 47},
    };
    const uint8_t *box = boxes[field + (field >= TIME_FIELD_HOUR && !g_app_sys_small_seconds ? 3u : 0u)];
    clock_highlight(box[0], box[1], box[2], box[3]);
    app_ui_draw_text_row(52, chinese ? "<取消" : "<Cancel",
                         failed ? (chinese ? "重试" : "Retry") : (chinese ? "保存" : "Save"),
                         chinese ? next_zh[next] : next_en[next]);
}

static void clock_draw_shortcuts(void)
{
    static const uint8_t dial[] = {
        0xF8, 0x04, 0x02, 0x01, 0x01, 0x3D, 0x21, 0x41, 0x02, 0x04, 0xF8,
        0x00, 0x01, 0x02, 0x04, 0x04, 0x04, 0x04, 0x04, 0x02, 0x01, 0x00,
    };
    if (!g_app_sys_home_key_icons) {
        uint8_t chinese = wegui.setting.language == zh_CN;
        app_ui_draw_text_row(SCREEN_HIGH - 12, chinese ? "<调时" : "<Time", NULL,
                             chinese ? "菜单>" : "Menu>");
        return;
    }
    lcd_draw_ascii(2, 52, '<');
    lcd_draw_bitmap(11, 52, 11, 11, dial);
    for (int16_t y = 53; y <= 61; y += 4) {
        lcd_draw_line(106, y, 107, y);
        lcd_draw_line(110, y, 116, y);
    }
    lcd_draw_ascii(120, 52, '>');
}

/* 顶栏用两位电量百分比，为日期和图标留出均匀间距。 */
static void clock_draw_status(void)
{
    clock_draw_date(&s_clock_home);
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
    if (s_clock_music_active == 2u) {
        lcd_fill_box(78, APP_UI_POWER_Y, 79, APP_UI_POWER_Y + 7);
        lcd_fill_box(82, APP_UI_POWER_Y, 83, APP_UI_POWER_Y + 7);
    } else {
        app_ui_draw_music_note(75, APP_UI_POWER_Y - 1);
        if (!s_clock_music_active)
            lcd_draw_line(82, APP_UI_POWER_Y - 1, 78, APP_UI_POWER_Y + 9);
    }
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
#if APP_PLAYER_EN
    if (wegui.menu == &m_clock_show) {
        audio_state_t state;
        uint8_t music_active = app_player_is_busy() ? 1u : 0u;
        if (music_active && audio_svc_get_state(&state) == ERR_OK && state == AUDIO_STATE_PAUSED)
            music_active = 2u;

        if (s_clock_music_active != music_active) {
            s_clock_music_active = music_active;
            s_clock_dirty = 1u;
        }
    }
#endif
    if (!s_clock_dirty && wegui.tip.state == FREE && !wegui.redraw) return 0;
    /* 弹窗结束后再刷一帧，立即清除退出动画留在顶部的像素。 */
    s_clock_dirty = wegui.tip.state != FREE;

    lcd_clear_gram();

    lcd_set_driver_mode(write_1);
    if (wegui.menu == &m_clock_time_settings) {
        clock_draw_editor();
        return 1u;
    }
    clock_draw_time(&s_clock_home);
    clock_draw_status();
    clock_draw_shortcuts();
    uint8_t chinese = wegui.setting.language == zh_CN;

    /* 音量浮层画在时钟页内，连续按键仍由时钟页处理。 */
#if APP_AUDIO_EN
    if (s_clock_volume_visible && wegui.tip.state == FREE) {
        char volume_text[20];
        const int16_t box_width = 60;
        const int16_t box_left = (SCREEN_WIDTH - box_width) / 2;
        /* “菜单”从第 94 列开始，文字模式收窄右边框，左右各留两列空白。 */
        const int16_t box_right = box_left + box_width - 1 - (g_app_sys_home_key_icons ? 0 : 2);

        snprintf(volume_text, sizeof(volume_text), chinese ?
                 "音量%2u/%u" : "Vol %2u/%u", (unsigned)s_clock_volume, (unsigned)AUDIO_DEV_VOLUME_MAX);
        int16_t text_x = box_left + (box_width - (int16_t)lcd_get_utf8_string_xlen(volume_text)) / 2;
        lcd_fill_box(box_left, SCREEN_HIGH - 14, box_right, SCREEN_HIGH - 1);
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
        uint8_t index = s_clock_home.weekday <= 7u ? s_clock_home.weekday : 0u;
        app_ui_draw_centered_text(SCREEN_HIGH - 12,
                                  (char *)(chinese ? weekdays[index] : weekdays_en[index]));
    }

    return 1;
}
