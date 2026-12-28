/**
 * @file    app_ui_system.c
 * @brief   系统设置、项目资料与设备信息显示
 */

#include "app_ui_system.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "app_ui_project_links.h"
#include "app_ui_snake.h"
#include "app_ui_tetris.h"
#include "app_ui_sokoban.h"
#include "app_ui_2048.h"
#include "app_ui_breakout.h"

#include "app_config.h"
#include "app_usb.h"

#include "app_settings_ui.h"
#if APP_AUDIO_EN
#include "app_settings_audio.h"
#endif
#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
#include "app_settings_usb.h"
#endif
#if APP_PLAYER_EN
#include "app_player.h"
#if APP_UI_EN
#include "app_ui_player.h"
#endif
#if APP_STORAGE_PARAM_EN
#include "app_settings_player.h"
#endif
#endif

#include "lcd_wegui_driver.h"
#include "lcd_driver.h"

#include "bsp_system.h"
#include "shell_svc.h"
#include "error_code.h"
#include "lcd_wegui_tip.h"
#if APP_TIME_EN
#include "time_svc.h"
#endif

#if APP_SENSOR_TEMP_EN
#include "sensor_dev.h"
#include "sensor_svc.h"
#endif
#if APP_POWER_EN
#include "app_power.h"
#endif

#include <stdio.h>

#define LOG_TAG "app_ui_system"
#include "log_svc.h"

#define APP_UI_TIME_TIP_MS  2000u
#define APP_UI_SYS_STATUS_REFRESH_MS 2000u /**< 温度与电源快照的显示刷新周期（ms） */

/* ================================================================
 *  显示缓冲与控件数据源
 * ================================================================ */

uint8_t g_app_sys_uart_debug;
char g_app_sys_model[16]   = APP_PRODUCT_MODEL;
char g_app_sys_version[16] = APP_FIRMWARE_VERSION;
char g_app_sys_temp[8]     = "--";
char g_app_sys_battery[sizeof("外部供电")] = "--";
char g_app_sys_voltage[8]  = "--";

#define PROJECT_PAGE(parent, next, zh, en) { \
    .fatherMenu = &(parent), .nextMenu = (next), \
    .titel = { .str_zh_CN = (zh), .str_en_US = (en) }, \
    .discribe = { .str_zh_CN = (zh), .str_en_US = (en) }, \
    .menuType = mPorgram, .menuPar.mPorgram_Par.refresh_fun = app_sys_project_refresh, \
}

static menu_t s_project_pages[] = {
    [PROJECT_FONTS]    = PROJECT_PAGE(m_sys_device, &m_sys_model, "字库下载", "Get Fonts"),
    [PROJECT_FIRMWARE] = PROJECT_PAGE(m_sys_device, &s_project_pages[PROJECT_FONTS], "固件升级", "Firmware"),
    [PROJECT_GITHUB]   = PROJECT_PAGE(m_project_resources, &s_project_pages[PROJECT_BILIBILI], "GitHub仓库", "GitHub"),
    [PROJECT_BILIBILI] = PROJECT_PAGE(m_project_resources, &s_project_pages[PROJECT_OSHWHUB], "B站演示", "Bilibili"),
    [PROJECT_OSHWHUB]  = PROJECT_PAGE(m_project_resources, &s_project_pages[PROJECT_CONTACT], "立创开源", "OSHWHub"),
    [PROJECT_CONTACT]  = PROJECT_PAGE(m_project_resources, NULL, "联系作者", "Contact"),
};
#undef PROJECT_PAGE

menu_t m_sys_version = {
    .fatherMenu = &m_sys_device,
    .nextMenu = &s_project_pages[PROJECT_FIRMWARE],
    .titel = { .str_zh_CN = "版本", .str_en_US = "Version" },
    .discribe = { .str_zh_CN = "版本", .str_en_US = "Version" },
    .menuType = wMessage,
    .menuPar.wMessage_Par = {
        .Value_string = g_app_sys_version,
        .Tip_string = { .str_zh_CN = g_app_sys_version, .str_en_US = g_app_sys_version },
    },
};

menu_t m_project_resources = {
    .fatherMenu = &m_sys_device,
    .subMenu = &s_project_pages[PROJECT_GITHUB],
    .titel = { .str_zh_CN = "项目资料", .str_en_US = "Resources" },
    .discribe = { .str_zh_CN = "项目资料", .str_en_US = "Resources" },
    .menuType = mList,
};

#define PROJECT_SIDE_MARGIN  3
#define PROJECT_COLUMN_GAP   3
#define PROJECT_BODY_Y       13
#define PROJECT_URL_X        (PROJECT_SIDE_MARGIN + PROJECT_LINK_QR_SIZE + PROJECT_COLUMN_GAP)
#define PROJECT_URL_FONT_W   6
#define PROJECT_URL_FONT_H   12
#define PROJECT_URL_ROWS     4

static uint16_t project_url_glyph_column(const uint8_t *glyph, int16_t column)
{
    return glyph[column] | ((uint16_t)glyph[column + PROJECT_URL_FONT_W] << 8);
}

/* 同行或相邻行的笔画之间至少留一列，字模本身保持原样。 */
static int16_t project_url_glyph_advance(const uint8_t *previous, const uint8_t *glyph)
{
    int16_t advance = 4;

    for (int16_t right = 0; right < PROJECT_URL_FONT_W; right++) {
        uint16_t ink = project_url_glyph_column(glyph, right);

        if (!ink) continue;
        ink |= (uint16_t)((ink << 1) | (ink >> 1));
        for (int16_t left = advance + right - 1; left < PROJECT_URL_FONT_W; left++) {
            if (project_url_glyph_column(previous, left) & ink)
                advance = left - right + 2;
        }
    }
    return advance;
}

static void project_draw_url(const char *url)
{
    const fonts_ascii_t *font = &mcu_fonts_ascii_songti_6X12;
    const uint8_t *previous = NULL;
    int16_t x = PROJECT_URL_X;
    int16_t y = (PROJECT_BODY_Y + SCREEN_HIGH - PROJECT_URL_ROWS * PROJECT_URL_FONT_H) / 2;

    for (; *url; url++) {
        if (*url == '\n') {
            x = PROJECT_URL_X;
            y += PROJECT_URL_FONT_H;
            previous = NULL;
            continue;
        }
        const uint8_t *glyph = font->store_par.IN_MCU_par.font +
                               font->store_par.IN_MCU_par.byte_size * (*url - ' ');

        if (previous) {
            x += project_url_glyph_advance(previous, glyph);
        } else {
            for (int16_t column = 0; column < PROJECT_URL_FONT_W &&
                 !project_url_glyph_column(glyph, column); column++)
                x--;
        }
        lcd_draw_bitmap(x, y, PROJECT_URL_FONT_W, PROJECT_URL_FONT_H, glyph);
        previous = glyph;
    }
}

char *app_sys_font_steps(void)
{
    return wegui.setting.language == zh_CN ?
        "解压到SD卡根目录\nPEBBY_SYSTEM/FONT/\nFONT12.BIN\n重新插入SD卡" :
        "Unzip to SD root\nPEBBY_SYSTEM/FONT/\nFONT12.BIN\nReinsert SD card";
}

void app_sys_project_instructions(void)
{
    if (wegui.menu == &s_project_pages[PROJECT_FONTS])
        wegui_push_message_tip(0, app_sys_font_steps(), 8000u);
    if (wegui.menu == &s_project_pages[PROJECT_FIRMWARE])
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "下载UPDATE.BIN\n放入SD卡根目录\n重启升级" :
                               "Save UPDATE.BIN\nto the SD root\nReboot to update", 4500u);
}

static void project_draw_page(project_page_t page)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *title = wegui_get_string(s_project_pages[page].titel, wegui.setting.language);

    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    lcd_draw_utf8_string(PROJECT_SIDE_MARGIN, 0, "<");
    if (page == PROJECT_FIRMWARE || page == PROJECT_FONTS)
        lcd_draw_utf8_string(92, 0, chinese ? "说明>" : "Help>");
    if (page == PROJECT_FONTS)
        title = chinese ? "提取码 1234" : "Code 1234";
    lcd_draw_utf8_string(PROJECT_SIDE_MARGIN + 9, 0, title);
    lcd_draw_line(PROJECT_SIDE_MARGIN, PROJECT_BODY_Y - 1,
                  SCREEN_WIDTH - PROJECT_SIDE_MARGIN - 1, PROJECT_BODY_Y - 1);

    if (page == PROJECT_CONTACT) {
        lcd_draw_utf8_string(PROJECT_SIDE_MARGIN, 14, chinese ?
            "作者QQ 2869902214\nQQ群 1063350748\n加群或联系作者\n获取字库文件" :
            "Author QQ 2869902214\nQQ group 1063350748\nJoin or contact the\nauthor for fonts.");
    } else {
        const project_link_t *link = &s_project_links[page];
        int16_t qr_x = PROJECT_SIDE_MARGIN + (PROJECT_LINK_QR_SIZE - link->qr_size) / 2;
        int16_t qr_y = (PROJECT_BODY_Y + SCREEN_HIGH - link->qr_size) / 2;

        lcd_draw_bitmap(qr_x, qr_y, link->qr_size, link->qr_size, link->qr);
        project_draw_url(link->url);
    }
}

void app_sys_draw_font_page(void)
{
    project_draw_page(PROJECT_FONTS);
}

uint8_t app_sys_project_refresh(uint8_t frames, uint16_t time_count)
{
    (void)frames;
    (void)time_count;
    project_draw_page((project_page_t)(wegui.menu - s_project_pages));
    return 1u;
}

void app_sys_show_chip_id(void)
{
    static char tip[48];
    const char *id = bsp_system_get_chip_id();

    snprintf(tip, sizeof(tip), "%s\n%.8s\n%.8s\n%.8s",
             wegui.setting.language == zh_CN ? "芯片唯一ID" : "Chip UID",
             id, id + 8, id + 16);
    wegui_push_message_tip(4, tip, 8000u);
}

static char s_battery_tip[sizeof("Battery unavailable")]; /**< 消息弹窗引用的文本 */
static char s_voltage_tip[32]; /**< 电压消息使用独立缓冲，避免周期刷新覆盖其内容 */

/* 持久化值与两个互斥选项分开，重复选择当前语言不会取消勾选。 */
uint8_t g_app_sys_lang = APP_UI_LANGUAGE_DEFAULT;
uint8_t g_app_sys_lang_selected[2];

uint8_t g_app_sys_small_seconds = APP_UI_SMALL_SECONDS_DEFAULT;
uint8_t g_app_sys_home_key_icons = APP_UI_HOME_KEY_ICONS_DEFAULT;
uint8_t g_app_sys_menu_icons = APP_UI_MENU_ICONS_DEFAULT;

/* 熄屏设置数据源；时间单位分钟，暗屏亮度固定为 1。 */
int16_t g_app_sys_dim_minutes = APP_UI_DIM_MINUTES_DEFAULT;
int16_t g_app_sys_off_minutes = APP_UI_OFF_MINUTES_DEFAULT;

static int16_t s_dim_time_edit;
static int16_t s_off_time_edit;

/* ================================================================
 *  设置回调
 * ================================================================ */

/* 只将编辑刻度改成百分比。1% 和 100% 对应硬件两端，旧参数仍为 1..255。
 * 打开后没有调整时，保留原始值，不让百分比的取整改变实际亮度。 */
int16_t g_app_brightness_percent;
static int16_t s_saved_brightness;

void app_sys_display_begin(void)
{
    s_saved_brightness = wegui.setting.brightness;
    g_app_brightness_percent = (int16_t)(1 + ((s_saved_brightness - 1) * 99 + 127) / 254);
}

void app_sys_set_brightness(void)
{
    wegui.setting.brightness = (int16_t)(1 + ((g_app_brightness_percent - 1) * 254 + 49) / 99);
    lcd_set_bright((uint8_t)wegui.setting.brightness);
}

void app_sys_save_brightness(void)
{
#if APP_STORAGE_PARAM_EN
    if (wegui.setting.brightness == s_saved_brightness) return;
    if (app_settings_ui_save(APP_SETTING_BRIGHTNESS) != ERR_OK) {
        wegui.setting.brightness = s_saved_brightness;
        lcd_set_bright((uint8_t)s_saved_brightness);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "保存失败" : "Save failed", 1800u);
    }
#endif
    app_sys_display_begin();
}

/* 两个时间点都非 0 时，熄屏必须晚于降亮；非法输入恢复进入前的值。 */
static void app_sys_time_error(void)
{
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
        "熄屏需晚于调暗" : "Screen off must\nfollow dim", APP_UI_TIME_TIP_MS);
}

/* 时间滑条仅确认时更新运行参数，取消不修改。 */
void app_sys_dim_time_edit_begin(void)
{
    s_dim_time_edit = g_app_sys_dim_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
    wegui.tip.cancel_on_down = 1u;
}

void app_sys_off_time_edit_begin(void)
{
    s_off_time_edit = g_app_sys_off_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
    wegui.tip.cancel_on_down = 1u;
}

void app_sys_save_dim_time(void)
{
    if (g_app_sys_off_minutes > 0 &&
        g_app_sys_dim_minutes >= g_app_sys_off_minutes) {
        g_app_sys_dim_minutes = s_dim_time_edit;
        app_sys_time_error();
        return;
    }
#if APP_STORAGE_PARAM_EN
    if (app_settings_ui_save(APP_SETTING_DIM_MINUTES) != ERR_OK) {
        g_app_sys_dim_minutes = s_dim_time_edit;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "保存失败" : "Save failed", 1800u);
    }
#endif
}

void app_sys_save_off_time(void)
{
    if (g_app_sys_dim_minutes > 0 && g_app_sys_off_minutes > 0 &&
        g_app_sys_off_minutes <= g_app_sys_dim_minutes) {
        g_app_sys_off_minutes = s_off_time_edit;
        app_sys_time_error();
        return;
    }
#if APP_STORAGE_PARAM_EN
    if (app_settings_ui_save(APP_SETTING_OFF_MINUTES) != ERR_OK) {
        g_app_sys_off_minutes = s_off_time_edit;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "保存失败" : "Save failed", 1800u);
        return;
    }
#endif
#if APP_POWER_EN && APP_IDLE_LOW_POWER_EN
    if (!g_app_sys_off_minutes && g_app_screen_sleep_minutes)
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
            "自动熄屏已关\n熄屏后才能休眠" : "Auto off disabled\nSleep needs off", 2200u);
#endif
}

/* 屏幕帧率滑条确认退出：保存（帧率由 wegui 每帧直接读取） */
void app_sys_save_screen_fps(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_SCREEN_FPS);
#endif
}

/* UI 帧率滑条确认退出：保存 */
void app_sys_save_ui_fps(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_UI_FPS);
#endif
}

/* 按已加载的语言同步界面和两个互斥选项。 */
void app_sys_language_begin(void)
{
    wegui.setting.language = (g_app_sys_lang == APP_UI_LANGUAGE_ZH_CN) ? zh_CN : en_US;
    g_app_sys_lang_selected[APP_UI_LANGUAGE_ZH_CN] = wegui.setting.language == zh_CN;
    g_app_sys_lang_selected[APP_UI_LANGUAGE_EN_US] = wegui.setting.language == en_US;
}

static void app_sys_select_language(uint8_t language)
{
    uint8_t changed = g_app_sys_lang != language;

    g_app_sys_lang = language;
    app_sys_language_begin();
#if APP_STORAGE_PARAM_EN
    if (changed) app_settings_ui_save(APP_SETTING_LANGUAGE);
#else
    (void)changed;
#endif
}

/* 中文选项始终表示选择中文，不允许把当前项取消。 */
void app_sys_select_language_zh(void)
{
    app_sys_select_language(APP_UI_LANGUAGE_ZH_CN);
}

/* 英文选项始终表示选择英文，不允许把当前项取消。 */
void app_sys_select_language_en(void)
{
    app_sys_select_language(APP_UI_LANGUAGE_EN_US);
}

/* 循环开关由列表按键直接读取，不重新进入页面或重置光标。 */
void app_sys_save_menu_loop(void)
{
#if APP_STORAGE_PARAM_EN
    app_settings_ui_save(APP_SETTING_MENU_LOOP);
#endif
}

/* WeGUI 在进入回调前已翻转复选框。写入失败时还原这一项。 */
static void save_style_toggle(app_setting_id_t id, uint8_t *value)
{
#if APP_STORAGE_PARAM_EN
    if (app_settings_ui_save(id) != ERR_OK) {
        *value = !*value;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "保存失败" : "Save failed", 1800u);
    }
#else
    (void)id;
    (void)value;
#endif
}

void app_sys_save_small_seconds(void)
{
    save_style_toggle(APP_SETTING_SMALL_SECONDS, &g_app_sys_small_seconds);
}

void app_sys_save_home_key_icons(void)
{
    save_style_toggle(APP_SETTING_HOME_KEY_ICONS, &g_app_sys_home_key_icons);
}

void app_sys_save_menu_numbers(void)
{
    save_style_toggle(APP_SETTING_MENU_NUMBERS, &wegui.setting.menu_numbers_en);
}

void app_sys_save_menu_icons(void)
{
    save_style_toggle(APP_SETTING_MENU_ICONS, &g_app_sys_menu_icons);
}

int app_sys_uart_debug_apply(void)
{
    int ret = shell_svc_set_uart(g_app_sys_uart_debug);
    g_app_sys_uart_debug = shell_svc_uart_enabled();
    return ret;
}

void app_sys_uart_debug_change(void)
{
#if APP_STORAGE_PARAM_EN
    uint8_t previous = shell_svc_uart_enabled();
#endif
    int ret = app_sys_uart_debug_apply();
#if APP_STORAGE_PARAM_EN
    /* 先应用再保存，写入失败时回滚硬件状态并同步复选框。 */
    if (ret == ERR_OK) {
        ret = app_settings_ui_save(APP_SETTING_UART_DEBUG);
        if (ret != ERR_OK) {
            g_app_sys_uart_debug = previous;
            (void)app_sys_uart_debug_apply();
        }
    }
#endif
    if (ret != ERR_OK) {
        LOG_W("UART debug setting failed: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "设置失败" : "Setting failed", APP_UI_TIME_TIP_MS);
    }
}

/* 开启性能窗口时简述显示内容，关闭时直接收起。 */
void app_sys_performance_change(void)
{
    if (wegui.setting.debug_windows_en) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "帧率/界面占用" : "FPS / UI CPU", APP_UI_TIME_TIP_MS);
    }
}

/* 包括正在交接介质的短暂阶段，避免在电脑仍可能写卡时重启。 */
static uint8_t sys_can_reset(void)
{
#if APP_USB_MSC_EN
    uint8_t reader;
    int rc = app_usb_reader_get(&reader);
    if (rc == ERR_BUSY || (rc == ERR_OK && reader)) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
            "请先在电脑弹出\n并关闭读卡器" : "Eject SD on PC\nClose card reader", 2200u);
        return 0u;
    }
#endif
    return 1u;
}

/* 恢复出厂：逐组恢复并报告部分失败，不能假定多组操作是事务。 */
void app_sys_factory_reset(void)
{
    int ret;

    if (!sys_can_reset()) return;
#if APP_UI_EN && APP_PLAYER_EN
    if (!app_player_ui_require_stopped()) return;
#endif
    ret = app_settings_ui_reset();
    int snake_ret = app_snake_ui_reset_scores();
    if (ret == ERR_OK) ret = snake_ret;
    int tetris_ret = app_tetris_ui_reset_scores();
    if (ret == ERR_OK) ret = tetris_ret;
    int sokoban_ret = app_sokoban_ui_reset_progress();
    if (ret == ERR_OK) ret = sokoban_ret;
    int game_2048_ret = app_2048_ui_reset_scores();
    if (ret == ERR_OK) ret = game_2048_ret;
    int breakout_ret = app_breakout_ui_reset_records();
    if (ret == ERR_OK) ret = breakout_ret;
#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
    int usb_ret = app_settings_usb_reset();
    if (ret == ERR_OK) ret = usb_ret;
#endif
#if APP_AUDIO_EN
    int audio_ret = app_settings_audio_reset();
    if (ret == ERR_OK) ret = audio_ret;
#endif
#if APP_PLAYER_EN
#if APP_STORAGE_PARAM_EN
    int player_ret = app_settings_player_reset();
#else
    int player_ret = app_player_set_mode((app_player_mode_t)APP_PLAYER_MODE_DEFAULT);
#endif
    int timer_ret = app_player_set_stop_timer(0u, 0u);
    int listening_ret = app_player_reset_listening_time();
    if (player_ret == ERR_OK) player_ret = timer_ret;
    if (player_ret == ERR_OK) player_ret = listening_ret;
    if (ret == ERR_OK) ret = player_ret;
#endif
#if APP_TIME_EN
    int time_ret = time_svc_set_epoch(APP_TIME_DEFAULT_EPOCH);
    if (ret == ERR_OK) ret = time_ret;
#endif
    if (ret != ERR_OK) {
        LOG_W("factory reset incomplete: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "恢复失败或未完成" : "Reset incomplete", 2000u);
    } else {
        LOG_I("factory reset completed");
        bsp_system_reset();
    }
}

/* 重启前保存累计时长；保存失败不复位，允许用户重试。 */
void app_sys_reboot_after_stop(void)
{
    if (!sys_can_reset()) return;
#if APP_PLAYER_EN
    int rc = app_player_save_listening_time();
    if (rc != ERR_OK) {
        LOG_W("save listening time before reboot failed: %d", rc);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "保存失败" : "Save failed", 2000u);
        return;
    }
#endif
    bsp_system_reset();
}

void app_sys_reboot(void)
{
    if (!sys_can_reset()) return;
#if APP_UI_EN && APP_PLAYER_EN
    app_player_ui_stop_then(APP_PLAYER_UI_STOP_FOR_REBOOT);
#else
    app_sys_reboot_after_stop();
#endif
}

/* 同步电量和采样电压文本；外供电量和无效快照使用状态文字。 */
static void app_sys_battery_update(void)
{
    const char *message = wegui.setting.language == zh_CN ?
                          "电量暂不可用" : "Battery unavailable";
#if APP_POWER_EN
    app_power_status_t status;

    if (app_power_get_status(&status) == ERR_OK) {
        snprintf(g_app_sys_voltage, sizeof(g_app_sys_voltage), "%u.%03uV",
                 (unsigned)(status.voltage_mv / 1000u), (unsigned)(status.voltage_mv % 1000u));
        snprintf(s_voltage_tip, sizeof(s_voltage_tip),
                 wegui.setting.language == zh_CN ?
                     (status.supply == APP_POWER_SUPPLY_EXTERNAL ? "外供SYS电压\n%s" : "SYS电压\n%s") :
                     (status.supply == APP_POWER_SUPPLY_EXTERNAL ? "External SYS\n%s" : "SYS Voltage\n%s"),
                 g_app_sys_voltage);
        if (app_ui_power_shows_external(&status)) {
            message = status.rechecking ? (wegui.setting.language == zh_CN ? "估算中" : "Checking") :
                      (wegui.setting.language == zh_CN ? "外部供电" : "External");
            snprintf(g_app_sys_battery, sizeof(g_app_sys_battery), "%s", message);
        } else if (status.percent != APP_POWER_PERCENT_UNAVAILABLE) {
            snprintf(g_app_sys_battery, sizeof(g_app_sys_battery), "%u%%", (unsigned)status.percent);
            snprintf(s_battery_tip, sizeof(s_battery_tip),
                     wegui.setting.language == zh_CN ? "电池电量 %u%%" : "Battery: %u%%",
                     (unsigned)status.percent);
            return;
        } else {
            snprintf(g_app_sys_battery, sizeof(g_app_sys_battery), "--");
        }
    } else
#endif
    {
        snprintf(g_app_sys_battery, sizeof(g_app_sys_battery), "--");
        snprintf(g_app_sys_voltage, sizeof(g_app_sys_voltage), "--");
        snprintf(s_voltage_tip, sizeof(s_voltage_tip), "%s",
                 wegui.setting.language == zh_CN ? "电压暂不可用" : "Voltage unavailable");
    }
    snprintf(s_battery_tip, sizeof(s_battery_tip), "%s", message);
}

/* 同步电量快照并显示只读消息。 */
void app_sys_show_battery(void)
{
    app_sys_battery_update();
    wegui_push_message_tip(8, s_battery_tip, 3000u);
}

/* 显示百分比滤波前的采样电压，外供时标明测量点为 SYS。 */
void app_sys_show_voltage(void)
{
    app_sys_battery_update();
    wegui_push_message_tip(8, s_voltage_tip, 3000u);
}

/* 限频更新温度和电源显示文本，仅读取已有采样快照。 */
void app_sys_status_tick(uint32_t now_ms)
{
    static uint32_t last_ms;
    static uint8_t started;
#if APP_SENSOR_TEMP_EN
    static sensor_dev_base_t *sensor;
    float temp;
#endif

    if (started && (uint32_t)(now_ms - last_ms) < APP_UI_SYS_STATUS_REFRESH_MS) return;
    started = 1u;
    last_ms = now_ms;
    app_sys_battery_update();

#if APP_SENSOR_TEMP_EN
    /* 设备名由应用装配决定，这里按名字查找，不跨模块持有驱动实例。 */
    if (!sensor) sensor = sensor_dev_registry_find(APP_SENSOR_TEMP_DEV_NAME);
    if (!sensor) return;
    if (sensor_svc_get_channel(sensor, SENSOR_DEV_CHAN_TEMP, &temp) != ERR_OK) return;

    int whole = (int)(temp >= 0.0f ? temp + 0.5f : temp - 0.5f);
    snprintf(g_app_sys_temp, sizeof(g_app_sys_temp), "%dC", whole);
#endif
}
