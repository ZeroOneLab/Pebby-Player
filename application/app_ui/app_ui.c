/**
 * @file    app_ui.c
 * @brief   UI 任务
 */

#include "app_ui.h"

#include "app_config.h"
#include "app_usb.h"
#include "error_code.h"
#define LOG_TAG "app_ui"
#include "log_svc.h"
#include "os_svc.h"
#include "time_svc.h"

#include <stdio.h>
#include <string.h>

#include "lcd_driver.h"
#include "lcd_wegui_config.h"
#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"
#include "lcd_wegui_tip.h"

#include "app_ui_menu.h"
#include "app_ui_clock.h"
#include "app_ui_screen.h"
#include "app_ui_snake.h"
#include "app_ui_tetris.h"
#include "app_ui_sokoban.h"
#include "app_ui_2048.h"
#include "app_ui_breakout.h"
#include "app_ui_ebook.h"
#include "app_ui_system.h"
#include "app_ui_storage.h"
#if APP_PLAYER_EN
#include "app_ui_player.h"
#endif

#if APP_POWER_EN
#include "app_power.h"
#endif

#include "app_settings_ui.h"

#if APP_AUDIO_EN
#include "app_settings_audio.h"
#include "audio_svc.h"

int16_t g_app_ui_audio_volume = APP_AUDIO_VOLUME_DEFAULT;
int16_t g_app_ui_audio_stereo;
int16_t g_app_ui_audio_eq[AUDIO_EQ_BANDS];
uint8_t g_app_ui_audio_mono;
uint8_t g_app_ui_audio_swap;
enum { AUDIO_SAVE_STEREO = 1u, AUDIO_SAVE_CHANNEL_MODE = 2u };
static uint8_t s_audio_save_pending;
static int s_audio_effect_error_notice;

static void audio_settings_error(const char *operation, int rc)
{
    if (rc == ERR_OK) return;
    LOG_W("%s failed: %d", operation, rc);
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                           "设置失败" : "Settings failed", 2000u);
}

void app_ui_audio_volume_sync(void)
{
    uint8_t volume;

    (void)audio_svc_get_volume(&volume);
    g_app_ui_audio_volume = volume;
    if (wegui.tip.state != FREE && wegui.tip.type == slider &&
        wegui.tip.pvalue == &g_app_ui_audio_volume)
        wegui.tip.show_Value = volume;
}

void app_ui_audio_volume_change(void)
{
    (void)audio_svc_set_volume((uint8_t)g_app_ui_audio_volume);
}

void app_ui_audio_volume_save(void)
{
    audio_settings_error("save audio volume", app_settings_audio_save_volume());
}

void app_ui_audio_select_volume_mode(audio_volume_mode_t mode)
{
    audio_settings_error("select volume mode", app_settings_audio_select_volume_mode(mode));
}

static uint8_t audio_stereo_editing(void)
{
    return (wegui.tip.state == ENTERING || wegui.tip.state == DISPLAYING) &&
           wegui.tip.type == slider && wegui.tip.pvalue == &g_app_ui_audio_stereo;
}

void app_ui_audio_stereo_sync(void)
{
    uint8_t strength;

    (void)audio_svc_get_stereo_strength(&strength, NULL, NULL);
    g_app_ui_audio_stereo = strength;
    if (audio_stereo_editing()) wegui.tip.show_Value = strength;
}

static void audio_effects_update(void);

void app_ui_audio_stereo_save(void)
{
    const uint8_t strength = (uint8_t)g_app_ui_audio_stereo;

    if (s_audio_save_pending) audio_effects_update();
    int rc = s_audio_save_pending ? ERR_BUSY : audio_svc_set_stereo_strength(strength);

    if (rc == ERR_OK) {
        g_app_ui_audio_stereo = strength;
        s_audio_save_pending = AUDIO_SAVE_STEREO;
        s_audio_effect_error_notice = ERR_OK;
    } else {
        app_ui_audio_stereo_sync();
        audio_settings_error("submit stereo strength", rc);
    }
}

static void sync_channel_switches(uint8_t mode)
{
    g_app_ui_audio_mono = (mode & AUDIO_DEV_CHANNEL_MONO) != 0u;
    g_app_ui_audio_swap = (mode & AUDIO_DEV_CHANNEL_SWAP) != 0u;
}

static void submit_channel_switch(uint8_t flag, uint8_t enabled)
{
    audio_dev_output_effects_t effects;

    if (s_audio_save_pending) audio_effects_update();
    (void)audio_svc_get_output_effects(&effects, NULL, NULL);
    const uint8_t mode = enabled ? (effects.channel_mode | flag) : (effects.channel_mode & (uint8_t)~flag);
    int rc = s_audio_save_pending ? ERR_BUSY : audio_svc_set_channel_mode(mode);
    if (rc == ERR_OK) {
        sync_channel_switches(mode);
        s_audio_save_pending = AUDIO_SAVE_CHANNEL_MODE;
        s_audio_effect_error_notice = ERR_OK;
    } else {
        sync_channel_switches(effects.channel_mode);
        audio_settings_error("submit channel mode", rc);
    }
}

void app_ui_audio_mono_change(void)
{
    submit_channel_switch(AUDIO_DEV_CHANNEL_MONO, g_app_ui_audio_mono);
}

void app_ui_audio_swap_change(void)
{
    submit_channel_switch(AUDIO_DEV_CHANNEL_SWAP, g_app_ui_audio_swap);
}

#if APP_PLAYER_EN || APP_USB_AUDIO_EN
static audio_eq_gains_t s_eq_previous; /* 只保留到关机，开机从 0 dB 开始。 */
static audio_eq_gains_t s_eq_edited;
static uint8_t s_eq_has_previous;
static uint8_t s_eq_open;
static uint8_t s_eq_edit_started;
static uint8_t s_eq_listening_before;

static void eq_preview(void)
{
    /* 已有历史时，本轮开始修改后以这轮编辑前的设置为 A。 */
    const audio_eq_gains_t before = s_eq_has_previous && s_eq_edit_started
                                   ? app_settings_audio_custom_eq() : s_eq_previous;
    const audio_eq_gains_t *gains = s_eq_listening_before ? &before : &s_eq_edited;

    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++)
        g_app_ui_audio_eq[i] = gains->db[i];
    (void)audio_eq_set_gains(gains);
    app_ui_eq_compare_side(s_eq_listening_before ? 'A' : 'B');
}

void app_ui_audio_eq_begin(void)
{
    if (s_eq_open) return;
    s_eq_edited = app_settings_audio_custom_eq();
    s_eq_open = 1u;
    s_eq_edit_started = 0u;
    s_eq_listening_before = 0u;
    eq_preview();
}

void app_ui_audio_eq_edit(void)
{
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++)
        s_eq_edited.db[i] = (int8_t)g_app_ui_audio_eq[i];
    s_eq_edit_started = 1u;
    s_eq_listening_before = 0u;
    eq_preview();
}

void app_ui_audio_eq_toggle_preset(app_eq_preset_t preset)
{
    const app_eq_preset_t selected = app_settings_audio_eq_preset();
    const app_eq_preset_t next = selected == preset ? APP_EQ_CUSTOM : preset;

    audio_settings_error("select equalizer preset", app_settings_audio_select_eq_preset(next));
}

void app_ui_audio_eq_compare(void)
{
    s_eq_listening_before = !s_eq_listening_before;
    eq_preview();
}

void app_ui_audio_eq_end(void)
{
    if (!s_eq_open) return;
    s_eq_open = 0u;

    const audio_eq_gains_t saved = app_settings_audio_custom_eq();
    const uint8_t changed = memcmp(&saved, &s_eq_edited, sizeof(saved)) != 0;

    if (changed || app_settings_audio_eq_preset() != APP_EQ_CUSTOM) {
        const int rc = app_settings_audio_save_custom_eq(s_eq_edited);
        if (rc == ERR_OK) {
            if (changed) {
                s_eq_previous = saved;
                s_eq_has_previous = 1u;
            }
            return;
        }
        audio_settings_error("save equalizer", rc);
    }
    (void)app_settings_audio_apply_eq();
}
#endif

/* 两种输出任务只报告硬件结果，保存与提示仍由 UI 处理。 */
static void audio_effects_update(void)
{
    audio_dev_output_effects_t effects;
    uint8_t pending;
    int result;

    (void)audio_svc_get_output_effects(&effects, &pending, &result);
    if (pending) return;
    if (!audio_stereo_editing()) g_app_ui_audio_stereo = effects.stereo_strength;
    sync_channel_switches(effects.channel_mode);
    const uint8_t save = s_audio_save_pending;
    s_audio_save_pending = 0u;
    if (result == ERR_OK && save == AUDIO_SAVE_STEREO)
        audio_settings_error("save stereo strength", app_settings_audio_save_stereo());
    if (result == ERR_OK && save == AUDIO_SAVE_CHANNEL_MODE)
        audio_settings_error("save channel mode", app_settings_audio_save_channel_mode());
    if (result != ERR_OK && result != s_audio_effect_error_notice) {
        if (result == ERR_HW) {
            LOG_W("audio effect restore unconfirmed; hardware state unknown");
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "音效状态未知" : "Effect state\nunknown", 2000u);
        } else {
            audio_settings_error("apply audio effects", result);
        }
    }
    s_audio_effect_error_notice = result;
}
#endif

void app_ui_draw_options_hint(void)
{
    char *back = wegui.setting.language == zh_CN ? "<返回" : "<Back";
    char *confirm = wegui.setting.language == zh_CN ? "确定>" : "OK>";

    app_ui_draw_text_row(0, back, NULL, confirm);
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
}

uint8_t app_sys_factory_reset_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;

    lcd_clear_gram();
    app_ui_draw_text_row(0, chinese ? "<取消" : "<Cancel", NULL,
                         chinese ? "恢复并重启>" : "Reset>");
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
#if APP_TIME_EN
    app_ui_draw_centered_text(17, chinese ? "设置与时钟" : "Settings and clock");
#else
    app_ui_draw_centered_text(17, chinese ? "已保存的设置" : "Saved settings");
#endif
    app_ui_draw_centered_text(30, chinese ? "将恢复为默认值" : "return to defaults");
    app_ui_draw_centered_text(45, chinese ? "部分使用记录将清除" : "Some records erased");
    return 1u;
}

void app_ui_draw_text_row(int16_t y, char *left, char *center, char *right)
{
    lcd_set_driver_mode(write_1);
    if (left) lcd_draw_utf8_string(2, y, left);
    if (center) app_ui_draw_centered_text(y, center);
    if (right)
        lcd_draw_utf8_string((int16_t)(SCREEN_WIDTH - 2 - lcd_get_utf8_string_xlen(right)), y, right);
}

void app_ui_draw_option_row(uint8_t row, char *label, char *value, uint8_t selected)
{
    int16_t y = (int16_t)((row + 1u) * 13u);

    if (selected) {
        lcd_fill_box(1, y, SCREEN_WIDTH - 5, y + 11);
        lcd_set_driver_mode(write_0);
    }
    lcd_draw_utf8_string(4, y, label);
    if (value)
        lcd_draw_utf8_string((int16_t)(SCREEN_WIDTH - 7 - lcd_get_utf8_string_xlen(value)), y, value);
    lcd_set_driver_mode(write_1);
}

void app_ui_draw_action_panel(char *title, char *const *choices, uint8_t count, uint8_t focus)
{
    const int16_t left = 9, right = 118;
    uint8_t width = (uint8_t)((right - left - 3) / count);

    lcd_set_driver_mode(write_0);
    lcd_fill_box(left, 14, right, 60);
    lcd_set_driver_mode(write_1);
    lcd_draw_box(left, 14, right, 60);
    lcd_draw_line(left + 2, 30, right - 2, 30);
    app_ui_draw_centered_text(17, title);
    for (uint8_t i = 0u; i < count; i++) {
        int16_t x = (int16_t)(left + 2 + i * width);
        int16_t label_width = (int16_t)lcd_get_utf8_string_xlen(choices[i]);

        if (i == focus) {
            lcd_fill_box(x, 32, x + width - 1, 45);
            lcd_set_driver_mode(write_0);
        }
        lcd_draw_utf8_string(x + (width - label_width) / 2, 33, choices[i]);
        lcd_set_driver_mode(write_1);
    }
    app_ui_draw_centered_text(47, wegui.setting.language == zh_CN ? "左右选 中键确认" : "L/R: Pick  OK: Go");
}

void app_ui_draw_game_pause(uint8_t focus)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *choices[] = {chinese ? "继续" : "Go", chinese ? "重玩" : "New",
                       chinese ? "退出" : "Exit"};

    app_ui_draw_action_panel(chinese ? "已暂停" : "Paused", choices, 3u, focus);
}

void app_ui_draw_centered_text(int16_t y, char *text)
{
    int16_t width = (int16_t)lcd_get_utf8_string_xlen(text);
    lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - width) / 2), y, text);
}

void app_ui_draw_list_scrollbar(uint32_t top, uint32_t count, uint8_t visible_rows)
{
    const uint16_t track = SCREEN_HIGH - 13u;
    uint16_t thumb, y;

    if (count <= visible_rows) return;
    thumb = (uint16_t)((track * visible_rows) / count);
    if (thumb < 4u) thumb = 4u;
    y = (uint16_t)(13u + ((uint64_t)top * (track - thumb)) / (count - visible_rows));
    lcd_draw_line(SCREEN_WIDTH - 1, 13, SCREEN_WIDTH - 1, SCREEN_HIGH - 1);
    lcd_fill_box(SCREEN_WIDTH - 3, y, SCREEN_WIDTH - 1, (int16_t)(y + thumb - 1u));
}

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

static const uint8_t s_image_battery_bolt[] = {
    0x00,0x08,0x0A,0x0E,0x06,0x07,0x05,0x01,
};
#endif

void app_ui_draw_battery(int16_t x, int16_t y, const app_power_status_t *status)
{
#if APP_POWER_EN
    uint8_t width;

    lcd_set_driver_mode(write_1);
    lcd_draw_bitmap(x, y, 16, 8, s_image_battery);
    if (app_ui_power_shows_external(status)) {
        lcd_draw_bitmap((int16_t)(x + 3), (int16_t)(y + 2), 8, 4,
                        s_image_battery_bolt);
        return;
    }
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

/* 菜单状态区随标题滚动，清除长标题和反色光标时保留右侧滚动条。 */
static void app_ui_draw_menu_status(int16_t y)
{
    const int16_t right_margin = 4; /* 滚动条最宽 3 像素，另留 1 像素。 */
    char text[6];
    uint8_t hour, minute, second;
    int16_t bottom = (int16_t)(y + 11);

    if (y >= SCREEN_HIGH || bottom < 0) return;
    lcd_set_driver_mode(write_0);
    lcd_fill_box(76 - right_margin, y < 0 ? 0 : y, SCREEN_WIDTH - 1 - right_margin,
                 bottom >= SCREEN_HIGH ? SCREEN_HIGH - 1 : bottom);
    lcd_set_driver_mode(write_1);

    if (time_svc_get_time(&hour, &minute, &second) == ERR_OK)
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)hour, (unsigned)minute);
    else
        snprintf(text, sizeof(text), "--:--");
    lcd_draw_utf8_string(78 - right_margin, y, text);
#if APP_POWER_EN
    app_power_status_t power;
    int rc = app_power_get_status(&power);

    app_ui_draw_battery(APP_UI_POWER_X - right_margin, (int16_t)(y + APP_UI_POWER_Y),
                        rc == ERR_OK ? &power : NULL);
#endif
}

/* ================================================================
 *  UI 任务
 * ================================================================ */

#define UI_TASK_STACK_WORDS  384u /**< UI 任务栈（字） */

static void app_ui_program_key(uint8_t key, Key_return_t ev);

/* 与串口 ps 使用同一运行时钟，按最近 500 ms 的差分显示 UI 任务占用。 */
static void app_ui_update_load(uint32_t now_ms)
{
    static uint32_t last_ms;
    static uint64_t last_task_time, last_total_time;
    uint64_t task_time, total_time;

    if (!wegui.setting.debug_windows_en) {
        last_total_time = 0u;
        wegui.sysInfo.ui_load_valid = 0u;
        return;
    }
    if (last_total_time && now_ms - last_ms < 500u) return;

    if (os_svc_get_current_task_run_time(&task_time, &total_time) != ERR_OK) {
        wegui.sysInfo.ui_load_valid = 0u;
        return;
    }
    if (last_total_time && total_time > last_total_time && task_time >= last_task_time) {
        uint64_t elapsed = total_time - last_total_time;
        uint64_t used = task_time - last_task_time;
        uint8_t load = used >= elapsed ? 100u : (uint8_t)((used * 100u + elapsed / 2u) / elapsed);

        if (!wegui.sysInfo.ui_load_valid || wegui.sysInfo.ui_load != load)
            wegui.redraw = 1u;
        wegui.sysInfo.ui_load = load;
        wegui.sysInfo.ui_load_valid = 1u;
    }
    last_ms = now_ms;
    last_task_time = task_time;
    last_total_time = total_time;
}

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
    uint32_t period = 10u;

    while (1) {
        uint32_t now_ms;

        for (uint32_t i = 0u; i < period; i++)
            wegui_1ms_stick();

        now_ms = os_svc_get_tick_ms();
        app_sys_status_tick(now_ms);
        app_ui_update_load(now_ms);
        app_clock_tools_tick(now_ms);
#if APP_AUDIO_EN
        app_ui_audio_volume_sync();
#endif
        wegui_loop_func();
#if APP_USB_MSC_EN
        if (app_usb_reader_poll()) {
            g_app_storage_usb_on = 0u;
            app_ui_screen_notify_usb_ejected();
        }
#endif
#if APP_PLAYER_EN
        app_player_ui_results_update();
#endif
#if APP_AUDIO_EN
        audio_effects_update();
#endif
        app_ui_screen_events_poll(os_svc_get_tick_ms());

#if APP_PLAYER_EN || APP_USB_AUDIO_EN
        if (s_eq_open && !app_ui_custom_eq_menu_contains(wegui.menu))
            app_ui_audio_eq_end();
#endif
        app_ui_screen_idle();
        /* 亮屏后重新安排按键扫描，避免连续补跑熄屏期间的周期。 */
        if (app_ui_screen_take_wake()) prev_ms = os_svc_get_tick_ms();
        period = app_ui_screen_is_on() ? 10u : 20u;
        os_svc_task_delay_until(&prev_ms, period);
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

#define GAME_RECORD_VISIBLE_ROWS 4u

typedef struct {
    menu_t *scores_menu;
    menu_t *clear_menu;
    int (*read)(uint32_t *values);
    int (*clear)(void);
    uint8_t count;
} game_record_menu_t;

static const game_record_menu_t s_game_record_menus[] = {
    { &m_game_snake_scores, &m_game_snake_clear,
      app_snake_ui_read_scores, app_snake_ui_reset_scores, APP_UI_GAME_TOP_COUNT },
    { &m_game_tetris_scores, &m_game_tetris_clear,
      app_tetris_ui_read_scores, app_tetris_ui_reset_scores, APP_UI_GAME_TOP_COUNT },
    { &m_game_sokoban_scores, &m_game_sokoban_clear,
      app_sokoban_ui_read_records, app_sokoban_ui_reset_progress, APP_SOKOBAN_LEVELS },
    { &m_game_2048_scores, &m_game_2048_clear,
      app_2048_ui_read_scores, app_2048_ui_reset_scores, APP_UI_GAME_TOP_COUNT },
    { &m_game_breakout_scores, &m_game_breakout_clear,
      app_breakout_ui_read_records, app_breakout_ui_reset_records, APP_BREAKOUT_LEVELS },
};

static const game_record_menu_t *s_active_game_records;
static uint32_t *s_game_records;
static int s_game_records_error;
static uint8_t s_game_records_top;
static uint8_t s_game_records_dirty;

static const game_record_menu_t *game_records_menu(menu_t *menu)
{
    if (!menu) return NULL;
    for (size_t i = 0u; i < sizeof(s_game_record_menus) / sizeof(s_game_record_menus[0]); i++) {
        const game_record_menu_t *entry = &s_game_record_menus[i];
        if (entry->scores_menu == menu || entry->clear_menu == menu) return entry;
    }
    return NULL;
}

void app_ui_game_records_begin(void)
{
    const game_record_menu_t *entry = game_records_menu(wegui.menu);

    if (!entry || !entry->read) return;
    s_active_game_records = entry;
    s_game_records_top = 0u;
    s_game_records_dirty = 1u;
    s_game_records_error = ERR_NO_MEM;
    s_game_records = app_ui_game_acquire(entry->count * sizeof(*s_game_records));
    if (s_game_records) {
        for (uint8_t i = 0u; i < entry->count; i++) s_game_records[i] = 0u;
        s_game_records_error = entry->read(s_game_records);
    }
}

void app_ui_game_records_quit(void)
{
    app_ui_game_release(s_game_records);
    s_game_records = NULL;
    s_active_game_records = NULL;
}

uint8_t app_ui_game_records_refresh(uint8_t frames, uint16_t time_count)
{
    const game_record_menu_t *entry = s_active_game_records;
    uint8_t chinese = wegui.setting.language == zh_CN;
    uint8_t levels = wegui.menu == &m_game_sokoban_scores ||
                     wegui.menu == &m_game_breakout_scores;
    char label[16], value[12];
    int16_t value_center = SCREEN_WIDTH / 2;

    (void)frames;
    (void)time_count;
    if (!entry || !app_ui_screen_is_on()) return 0u;
    if (!s_game_records_dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    s_game_records_dirty = wegui.tip.state != FREE;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    lcd_draw_utf8_string(1, 0, chinese ? "<返回" : "<Back");
    app_ui_draw_centered_text(0, chinese ? entry->scores_menu->titel.str_zh_CN :
                                          entry->scores_menu->titel.str_en_US);
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
    if (s_game_records_error != ERR_OK) {
        char *message = s_game_records_error == ERR_NO_MEM ?
                        (chinese ? "内存不足" : "Not enough memory") :
                        (chinese ? "记录不可用" : "Records unavailable");
        app_ui_draw_centered_text(25, message);
        return 1u;
    }

    if (levels) {
        /* 固定成绩列，给最长的关卡名和步数留出间距。 */
        int16_t min_center = (int16_t)(8 + lcd_get_utf8_string_xlen(chinese ? "第20关" : "Level 20") +
                                      lcd_get_utf8_string_xlen("4294967295") / 2);
        if (min_center > value_center) value_center = min_center;
    }
    for (uint8_t row = 0u; row < GAME_RECORD_VISIBLE_ROWS; row++) {
        uint8_t index = (uint8_t)(s_game_records_top + row);
        int16_t y = (int16_t)(13u * (row + 1u));
        if (index >= entry->count) break;
        snprintf(label, sizeof(label), levels ? (chinese ? "第%02u关" : "Level %02u") : "%u.",
                 (unsigned)(index + 1u));
        lcd_draw_utf8_string(2, y, label);
        if (s_game_records[index])
            snprintf(value, sizeof(value), "%lu", (unsigned long)s_game_records[index]);
        else snprintf(value, sizeof(value), "--");
        lcd_draw_utf8_string((int16_t)(value_center - lcd_get_utf8_string_xlen(value) / 2), y, value);
    }
    app_ui_draw_list_scrollbar(s_game_records_top, entry->count, GAME_RECORD_VISIBLE_ROWS);
    return 1u;
}

static void game_records_key(uint8_t key, Key_return_t event)
{
    if (key == 2u && event == start_short_press) {
        wegui_mlist_Back_menu();
        wegui_wait_key_release();
        return;
    }
    if (s_game_records_error != ERR_OK ||
        (event != start_short_press && event != long_press_trig && event != long_long_press_trig)) return;
    if (key == 1u && s_game_records_top) s_game_records_top--;
    else if (key == 3u && s_game_records_top + GAME_RECORD_VISIBLE_ROWS < s_active_game_records->count)
        s_game_records_top++;
    else return;
    s_game_records_dirty = 1u;
}

void app_ui_game_clear_records(void)
{
    const game_record_menu_t *entry = game_records_menu(wegui.menu);
    uint8_t chinese = wegui.setting.language == zh_CN;
    int rc;

    if (!entry || entry->clear_menu != wegui.menu) return;
    rc = entry->clear();
    if (rc == ERR_OK) {
        wegui_mlist_Back_menu();
        wegui_push_message_tip(8, chinese ? "记录已清除" : "Records cleared", 2000u);
    } else {
        LOG_W("clear game record failed: %d", rc);
        wegui_push_message_tip(8, chinese ? "清除失败" : "Clear failed", 2000u);
    }
    wegui_wait_key_release();
}

/* 初始化 UI：创建 UI 任务（LCD/WeGUI 初始化在任务内完成） */
int app_ui_init(void)
{
    if (!os_svc_task_create("app_ui", ui_app_task, NULL, UI_TASK_STACK_WORDS, OS_PRIO_NORMAL))
        return ERR_NO_MEM;
    return ERR_OK;
}

/* 所有说明页共用翻页状态。 */
static uint8_t s_help_page;
static uint8_t s_help_had_tip;

void app_ui_help_begin(void)
{
    s_help_page = 0u;
    s_help_had_tip = 0u;
    wegui.redraw = 1u;
}

uint8_t app_ui_help_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t count;
    const wegui_string_t *pages;
    uint8_t tip = wegui.tip.state != FREE || app_ui_screen_is_obscured();
    char navigation[12];

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on() || (!wegui.redraw && !tip && !s_help_had_tip)) return 0u;
    pages = app_ui_help_pages(wegui.menu, &count);
    if (!pages) return 0u;
    s_help_had_tip = tip;
    if (count > 1u)
        snprintf(navigation, sizeof(navigation), "%u/%u", (unsigned)s_help_page + 1u, (unsigned)count);

    lcd_clear_gram();
    app_ui_draw_text_row(0, wegui.setting.language == zh_CN ? "<返回" : "<Back",
                         wegui_get_string(wegui.menu->titel, wegui.setting.language),
                         count > 1u ? navigation : NULL);
    if (count > 1u) {
        int16_t x = (int16_t)(SCREEN_WIDTH - 16 - lcd_get_utf8_string_xlen(navigation));

        lcd_draw_line(x, 7, x + 2, 5);
        lcd_draw_line(x + 2, 5, x + 4, 7);
        lcd_draw_line(x + 6, 5, x + 8, 7);
        lcd_draw_line(x + 8, 7, x + 10, 5);
    }
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
    lcd_draw_utf8_string(4, 14, wegui_get_string(pages[s_help_page], wegui.setting.language));
    return 1u;
}

static void help_key(uint8_t key, Key_return_t event)
{
    uint8_t count;

    if (event != start_short_press) return;
    if (key == 2u) {
        (void)wegui_mlist_Back_menu();
        wegui_wait_key_release();
        return;
    }
    if (key != 1u && key != 3u) return;
    if (!app_ui_help_pages(wegui.menu, &count)) return;
    if (key == 1u && s_help_page > 0u) s_help_page--;
    else if (key == 3u && s_help_page + 1u < count) s_help_page++;
    else return;
    wegui.redraw = 1u;
}

/* 按当前页面分发五键事件。 */
static void app_ui_program_key(uint8_t key, Key_return_t ev)
{
    if (wegui.menu->menuType == mPorgram &&
        wegui.menu->menuPar.mPorgram_Par.refresh_fun == app_ui_help_refresh)
        help_key(key, ev);
    else if (wegui.menu->menuType == mPorgram &&
             wegui.menu->menuPar.mPorgram_Par.refresh_fun == app_sys_project_refresh &&
             key == 2u && ev == start_short_press) {
        (void)wegui_mlist_Back_menu();
        wegui_wait_key_release();
    } else if (wegui.menu == &m_clock_show)
        app_clock_user_key(key, ev);
    else if (wegui.menu == &m_clock_stopwatch || wegui.menu == &m_clock_countdown)
        app_clock_tools_key(key, ev);
    else if (wegui.menu == &m_clock_alarm)
        app_clock_alarm_key(key, ev);
    else if (wegui.menu == &m_sys_factory_reset && ev == start_short_press) {
        if (key == 2u) (void)wegui_mlist_Back_menu();
        else if (key == 4u) app_sys_factory_reset();
        else return;
        wegui_wait_key_release();
    } else if (wegui.menu == &m_sys_screen_light && ev == start_short_press) {
        (void)wegui_mlist_Back_menu();
        wegui_wait_key_release();
    } else if (wegui.menu == &m_ebook_read)
        app_ebook_ui_key(key, ev);
    else if (s_active_game_records && wegui.menu == s_active_game_records->scores_menu)
        game_records_key(key, ev);
    else if (wegui.menu == &m_game_snake_play)
        app_snake_ui_key(key, ev);
    else if (wegui.menu == &m_game_tetris_play)
        app_tetris_ui_key(key, ev);
    else if (wegui.menu == &m_game_sokoban_play || wegui.menu == &m_game_sokoban_levels)
        app_sokoban_ui_key(key, ev);
    else if (wegui.menu == &m_game_2048_play)
        app_2048_ui_key(key, ev);
    else if (wegui.menu == &m_game_breakout_play || wegui.menu == &m_game_breakout_levels)
        app_breakout_ui_key(key, ev);
#if APP_PLAYER_EN
    else if (wegui.menu == &m_music_play || wegui.menu == &m_music_favorites ||
             wegui.menu == &m_music_playlist_tracks || wegui.menu == &m_music_playlist_remove_confirm)
        app_player_ui_key(key, ev);
#endif
}
