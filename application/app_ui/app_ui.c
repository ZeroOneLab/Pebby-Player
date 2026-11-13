/**
 * @file    app_ui.c
 * @brief   UI 任务
 */

#include "app_ui.h"

#include "app_config.h"
#include "app_main.h"
#include "error_code.h"
#define LOG_TAG "app_ui"
#include "log_svc.h"
#include "os_svc.h"
#include "time_svc.h"

#include <stdio.h>

#include "lcd_driver.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_driver.h"

#include "app_ui_menu.h"
#include "app_ui_clock.h"
#include "app_ui_screen.h"
#include "app_ui_snake.h"
#include "app_ui_tetris.h"
#include "app_ui_sokoban.h"
#include "app_ui_2048.h"
#include "app_ui_ebook.h"
#include "app_ui_system.h"
#if APP_PLAYER_EN
#include "app_ui_player.h"
#endif

#if APP_POWER_EN
#include "app_power.h"
#endif

#include "app_settings_ui.h"

/* ================================================================
 *  顶部电源状态（菜单 / 播放页 / 时钟页共用）
 * ================================================================ */

#if APP_POWER_EN
#define APP_UI_BATTERY_SEGMENTS   9u  /**< 电池可用填充格数，左右各留一像素 */
#define APP_UI_PERCENT_MAX       100u /**< 百分比上限 */

static const uint8_t s_image_battery[] = {
    0x00,0xFF,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0xFF,0x1C,0x00,
};

static const uint8_t s_image_battery_unknown[] = {
    0x02,0x01,0x29,0x05,0x02,
};
#endif

/* 按有效快照绘制电源状态，空指针绘制未知。 */
void app_ui_draw_power(int16_t x, int16_t y, const app_power_status_t *status)
{
#if APP_POWER_EN
    uint8_t width;

    lcd_set_driver_mode(write_1);
    if (status && status->supply == APP_POWER_SUPPLY_EXTERNAL) {
        /* EXT 为 6×12 文本，向上对齐到页面文本基线 */
        lcd_draw_utf8_string((int16_t)(x - 2), (int16_t)(y - 2), "EXT");
        return;
    }

    lcd_draw_bitmap(x, y, 16, 8, s_image_battery);
    if (!status || status->supply != APP_POWER_SUPPLY_BATTERY ||
        status->percent > APP_UI_PERCENT_MAX) {
        lcd_draw_bitmap((int16_t)(x + 5), (int16_t)(y + 1), 5, 6,
                        s_image_battery_unknown);
        return;
    }

    width = (uint8_t)((status->percent * APP_UI_BATTERY_SEGMENTS +
                       APP_UI_PERCENT_MAX - 1u) / APP_UI_PERCENT_MAX);
    if (width)
        lcd_fill_box((int16_t)(x + 3), (int16_t)(y + 2),
                     (int16_t)(x + 2 + width), (int16_t)(y + 5));
#else
    (void)x;
    (void)y;
    (void)status;
#endif
}

/* 菜单状态区随标题滚动，清除长标题和反色光标后绘制时间、电量。 */
static void app_ui_draw_menu_status(int16_t y)
{
    char text[6];
    uint8_t hour, minute, second;
    int16_t bottom = (int16_t)(y + 11);

    if (y >= SCREEN_HIGH || bottom < 0) return;
    lcd_set_driver_mode(write_0);
    lcd_fill_box(76, y < 0 ? 0 : y, SCREEN_WIDTH - 1,
                 bottom >= SCREEN_HIGH ? SCREEN_HIGH - 1 : bottom);
    lcd_set_driver_mode(write_1);

    if (time_svc_get_time(&hour, &minute, &second) == ERR_OK)
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)hour, (unsigned)minute);
    else
        snprintf(text, sizeof(text), "--:--");
    lcd_draw_utf8_string(78, y, text);
#if APP_POWER_EN
    app_power_status_t power;
    int rc = app_power_get_status(&power);

    app_ui_draw_power(APP_UI_POWER_X, (int16_t)(y + APP_UI_POWER_Y),
                      rc == ERR_OK ? &power : NULL);
#endif
}

/* ================================================================
 *  UI 任务
 * ================================================================ */

#define UI_TASK_STACK_WORDS  384u /**< UI 任务栈（字） */

static void app_ui_program_key(uint8_t key, Key_return_t ev);

static void ui_app_task(void *arg)
{
    uint32_t prev_ms;
    int rc;

    (void)arg;

    const wegui_keys_t keys = {
        .up = key_dev_registry_find(APP_KEY0_DEV_NAME),
        .left = key_dev_registry_find(APP_KEY1_DEV_NAME),
        .down = key_dev_registry_find(APP_KEY2_DEV_NAME),
        .right = key_dev_registry_find(APP_KEY3_DEV_NAME),
        .center = key_dev_registry_find(APP_KEY4_DEV_NAME),
    };

    wegui_bind_keys(&keys);
    lcd_driver_init();
    lcd_wegui_init();
    wegui.draw_menu_status = app_ui_draw_menu_status;
    wegui_set_program_key_callback(app_ui_program_key);

    /* 默认设置始终生效，持久化不可用不阻止进入首页。 */
    rc = app_settings_ui_init();
    if (rc != ERR_OK)
        LOG_W("UI settings unavailable: %d; continuing with defaults, persistence unavailable", rc);

    app_ui_screen_init();

    /* 开机首页：时钟显示（mProgram 自绘页面） */
    wegui_enter_menu(&m_clock_show);

    prev_ms = os_svc_get_tick_ms();

    while (1) {
        uint32_t now_ms;

        for (uint8_t i = 0; i < 10; i++)
            wegui_1ms_stick();

        now_ms = os_svc_get_tick_ms();
        app_sys_status_tick(now_ms);
        wegui_loop_func();
#if APP_USB_MSC_EN
        app_usb_reader_poll();
#endif
#if APP_PLAYER_EN
        app_player_ui_effects_update();
#endif
        app_ui_screen_events_poll(os_svc_get_tick_ms());

        os_svc_task_delay_until(&prev_ms, 10);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 游戏页面互斥共用静态区，uint64_t 保证状态所需的 8 字节对齐。 */
static uint64_t s_game_workspace[(APP_UI_GAME_BYTES + 7u) / 8u];
static uint8_t s_game_borrowed;

/* 独占借用游戏状态区。 */
void *app_ui_game_acquire(uint32_t bytes)
{
    if (s_game_borrowed || !bytes || bytes > APP_UI_GAME_BYTES)
        return NULL;
    s_game_borrowed = 1u;
    return s_game_workspace;
}

/* 归还状态区，不清除内容。 */
void app_ui_game_release(void *state)
{
    if (state && state == s_game_workspace) s_game_borrowed = 0u;
}

/* 初始化 UI：创建 UI 任务（LCD/WeGUI 初始化在任务内完成） */
int app_ui_init(void)
{
    if (!os_svc_task_create("app_ui", ui_app_task, NULL, UI_TASK_STACK_WORDS, OS_PRIO_NORMAL))
        return ERR_NO_MEM;
    return ERR_OK;
}

/* 按当前页面分发五键事件。 */
static void app_ui_program_key(uint8_t key, Key_return_t ev)
{
    if (wegui.menu == &m_clock_show)
        app_clock_user_key(key, ev);
    else if (wegui.menu == &m_ebook_read)
        app_ebook_ui_key(key, ev);
    else if (wegui.menu == &m_ebook_controls || wegui.menu == &m_ebook_format) {
        if (key == 5u && (ev == end_short_press || ev == start_long_press))
            wegui_enter_menu(&m_ebook);
    }
    else if (wegui.menu == &m_game_snake_play || wegui.menu == &m_game_snake_scores)
        app_snake_ui_key(key, ev);
    else if (wegui.menu == &m_game_tetris_play || wegui.menu == &m_game_tetris_scores)
        app_tetris_ui_key(key, ev);
    else if (wegui.menu == &m_game_sokoban_play || wegui.menu == &m_game_sokoban_levels ||
             wegui.menu == &m_game_sokoban_clear)
        app_sokoban_ui_key(key, ev);
    else if (wegui.menu == &m_game_2048_play || wegui.menu == &m_game_2048_scores)
        app_2048_ui_key(key, ev);
#if APP_PLAYER_EN
    else if (wegui.menu == &m_music_play || wegui.menu == &m_music_favorites ||
             wegui.menu == &m_music_playlist_tracks)
        app_player_ui_key(key, ev);
#endif
}
