/**
 * @file    app_ui.c
 * @brief   UI 任务
 */

#include "app_config.h"

#include "app_ui.h"

#include "os_svc.h"

#include "lcd_driver.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_driver.h"

#include "app_ui_menu.h"
#include "app_ui_clock.h"
#if APP_PLAYER_EN
#include "app_ui_player.h"
#endif

#if APP_POWER_EN
#include "app_power.h"
#endif

#if APP_STORAGE_PARAM_EN
#include "app_settings_ui.h"
#endif

/* ================================================================
 *  顶部电源状态（播放页 / 时钟页共用）
 * ================================================================ */

#if APP_POWER_EN
#define APP_UI_BATTERY_SEGMENTS  10u  /**< 电池可用填充格数 */
#define APP_UI_PERCENT_MAX       100u /**< 百分比上限 */

static const uint8_t s_image_battery[] = {
    0x00,0xFF,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0x81,0xFF,0x1C,0x00,
};

static const uint8_t s_image_battery_unknown[] = {
    0x02,0x01,0x29,0x05,0x02,
};
#endif

void app_ui_draw_power(int16_t x, int16_t y, uint8_t percent)
{
#if APP_POWER_EN
    uint8_t width;

    lcd_set_driver_mode(write_1);
    if (percent == APP_POWER_PERCENT_EXTERNAL) {
        /* EXT 为 6×12 文本，向上对齐到页面文本基线 */
        lcd_draw_utf8_string((int16_t)(x - 2), (int16_t)(y - 2), "EXT");
        return;
    }

    lcd_draw_bitmap(x, y, 16, 8, s_image_battery);
    if (percent == APP_POWER_PERCENT_UNKNOWN) {
        lcd_draw_bitmap((int16_t)(x + 5), (int16_t)(y + 1), 5, 6,
                        s_image_battery_unknown);
        return;
    }

    width = (uint8_t)((percent * APP_UI_BATTERY_SEGMENTS +
                       APP_UI_PERCENT_MAX - 1u) / APP_UI_PERCENT_MAX);
    lcd_fill_box((int16_t)(x + 3), (int16_t)(y + 2),
                 (int16_t)(x + 2 + width), (int16_t)(y + 5));
#else
    (void)x;
    (void)y;
    (void)percent;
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
    wegui_set_program_key_callback(app_ui_program_key);

#if APP_STORAGE_PARAM_EN
    /* 加载 UI 组持久化参数（亮度 / 帧率 / 语言）：无记录则用默认值，并立即生效 */
    app_settings_ui_init();
#endif

    /* 开机首页：时钟显示（mProgram 自绘页面） */
    wegui_enter_menu(&m_clock_show);

    prev_ms = os_svc_get_tick_ms();

    while (1) {
        for (uint8_t i = 0; i < 10; i++)
            wegui_1ms_stick();

        wegui_loop_func();

        os_svc_task_delay_until(&prev_ms, 10);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化 UI：创建 UI 任务（LCD/WeGUI 初始化在任务内完成） */
void app_ui_init(void)
{
    os_svc_task_create("app_ui", ui_app_task, NULL, UI_TASK_STACK_WORDS, OS_PRIO_NORMAL);
}

/* 按当前页面分发五键事件。 */
static void app_ui_program_key(uint8_t key, Key_return_t ev)
{
    if (wegui.menu == &m_clock_show)
        app_clock_user_key(key, ev);
#if APP_PLAYER_EN
    else if (wegui.menu == &m_music_play)
        app_player_ui_key(key, ev);
#endif
}
