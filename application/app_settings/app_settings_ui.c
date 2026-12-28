/**
 * @file    app_settings_ui.c
 * @brief   UI 参数组的界面、事件亮屏与游戏方向持久化
 *
 * 参数绑定：
 *   - sys.language    -> g_app_sys_lang，apply 同步界面语言和两个互斥选项
 *   - sys.brightness  -> wegui.setting.brightness，apply 写屏幕对比度
 *   - sys.screen_fps  -> wegui.setting.screen_fps（wegui 每帧直接读取，无需 apply）
 *   - sys.ui_fps      -> wegui.setting.ui_fps（同上）
 *   - sys.dim_min / sys.off_min -> 熄屏状态机直接读取；暗屏亮度固定为 1
 *   - sys.menu_loop   -> 普通菜单与文件浏览共用的运行期循环开关
 *   - sys.small_sec / sys.menu_num / sys.menu_icon -> 时钟和主菜单样式
 *   - game.tetris.dir -> 俄罗斯方块竖握方向，默认屏幕在左
 *   - sys.wake_low / sys.wake_ext / sys.wake_play / sys.wake_sd -> 事件亮屏开关
 *   - sys.manual_guard -> 手动熄屏防误触开关
 *   - sys.uart_debug   -> USART1 物理调试口，默认关闭，与 USB CDC 独立
 */

#include "app_settings_ui.h"

#include "app_config.h"

#include "app_ui_system.h"
#include "app_ui_tetris.h"
#include "app_ui_screen.h"
#include "app_ui_clock.h"

#include "settings_svc.h"
#include "nvs_svc.h"

#define LOG_TAG "app_settings_ui"
#include "log_svc.h"

#include "error_code.h"

#include "lcd_wegui_driver.h"

/* ================================================================
 *  参数组
 * ================================================================ */

static settings_group_t s_ui_group;   /**< UI 参数组（本组 save / reset 使用） */

/* ================================================================
 *  应用钩子（load / reset 后把参数值推送生效）
 * ================================================================ */

/* 语言：同步到 WeGUI 设置（下一帧绘制生效） */
static void lang_apply(const param_item_t *item)
{
    (void)item;
    app_sys_language_begin();
}

/* 亮度：写屏幕对比度 */
static void bright_apply(const param_item_t *item)
{
    lcd_set_bright((uint8_t)(*(int16_t *)item->var));
}

/* 加载或恢复默认方向后，同步两个互斥菜单项的勾选状态。 */
static void tetris_direction_apply(const param_item_t *item)
{
    (void)item;
    app_tetris_ui_direction_begin();
}

static void uart_debug_apply(const param_item_t *item)
{
    (void)item;
    int ret = app_sys_uart_debug_apply();
    if (ret != ERR_OK) LOG_W("apply UART debug failed: %d", ret);
}

static void alarm_apply(const param_item_t *item)
{
    (void)item;
    app_clock_alarm_apply();
}

/* ================================================================
 *  参数表（新增设置项 = 表里加一行；顺序与 app_setting_id_t 一致）
 * ================================================================ */

static const param_item_t s_ui_settings[] = {
    PARAM_U8 ("sys.language",   g_app_sys_lang, APP_UI_LANGUAGE_DEFAULT, APP_UI_LANGUAGE_EN_US, APP_UI_LANGUAGE_ZH_CN,   lang_apply),
    PARAM_I16("sys.brightness", wegui.setting.brightness, APP_UI_BRIGHTNESS_DEFAULT, 1,  255, bright_apply),
    PARAM_I16("sys.screen_fps", wegui.setting.screen_fps, APP_UI_SCREEN_FPS_DEFAULT,   30, 120, NULL),
    PARAM_I16("sys.ui_fps",     wegui.setting.ui_fps,     APP_UI_FPS_DEFAULT,   30, 120, NULL),
    PARAM_I16("sys.dim_min",    g_app_sys_dim_minutes, APP_UI_DIM_MINUTES_DEFAULT, 0, APP_UI_SCREEN_DIM_MAX_MINUTES, NULL),
    PARAM_I16("sys.off_min",    g_app_sys_off_minutes, APP_UI_OFF_MINUTES_DEFAULT, 0, APP_UI_SCREEN_OFF_MAX_MINUTES, NULL),
    PARAM_U8 ("sys.menu_loop",  wegui.setting.menu_loop_en, APP_UI_MENU_LOOP_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("game.tetris.dir", g_app_tetris_direction, APP_TETRIS_SCREEN_LEFT,
              APP_TETRIS_SCREEN_LEFT, APP_TETRIS_SCREEN_RIGHT, tetris_direction_apply),
    PARAM_U8 ("sys.wake_low", g_app_screen_wake_low, APP_UI_WAKE_LOW_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.wake_ext", g_app_screen_wake_external, APP_UI_WAKE_EXTERNAL_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.wake_play", g_app_screen_wake_player, APP_UI_WAKE_PLAYER_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.wake_sd", g_app_screen_wake_sd, APP_UI_WAKE_SD_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.manual_guard", g_app_screen_manual_guard, 0, 0, 1, NULL),
    PARAM_I16("sys.alarm", g_app_clock_alarm, 7 * 60 * 2, 0, 2879, alarm_apply),
    PARAM_I16("sys.sleep_min", g_app_screen_sleep_minutes, APP_UI_SLEEP_MINUTES_DEFAULT, 0, APP_UI_SCREEN_OFF_MAX_MINUTES, NULL),
    PARAM_U8 ("sys.timer_sleep", g_app_screen_timer_sleep, 0, 0, 1, NULL),
    PARAM_U8 ("sys.uart_debug", g_app_sys_uart_debug, 0, 0, 1, uart_debug_apply),
    PARAM_U8 ("sys.small_sec", g_app_sys_small_seconds, APP_UI_SMALL_SECONDS_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.menu_num", wegui.setting.menu_numbers_en, APP_UI_MENU_NUMBERS_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.menu_icon", g_app_sys_menu_icons, APP_UI_MENU_ICONS_DEFAULT, 0, 1, NULL),
    PARAM_U8 ("sys.home_icons", g_app_sys_home_key_icons, APP_UI_HOME_KEY_ICONS_DEFAULT, 0, 1, NULL),
};

/* ================================================================
 *  内部工具
 * ================================================================ */

/* 读取 UI 组某项当前值（本组均为数值型，统一按 int 返回） */
static int ui_value_of(app_setting_id_t id)
{
    switch (id) {
    case APP_SETTING_LANGUAGE:   return (int)g_app_sys_lang;
    case APP_SETTING_BRIGHTNESS: return (int)wegui.setting.brightness;
    case APP_SETTING_SCREEN_FPS: return (int)wegui.setting.screen_fps;
    case APP_SETTING_UI_FPS:     return (int)wegui.setting.ui_fps;
    case APP_SETTING_DIM_MINUTES: return (int)g_app_sys_dim_minutes;
    case APP_SETTING_OFF_MINUTES: return (int)g_app_sys_off_minutes;
    case APP_SETTING_MENU_LOOP:   return (int)wegui.setting.menu_loop_en;
    case APP_SETTING_TETRIS_DIRECTION: return (int)g_app_tetris_direction;
    case APP_SETTING_WAKE_LOW: return (int)g_app_screen_wake_low;
    case APP_SETTING_WAKE_EXTERNAL: return (int)g_app_screen_wake_external;
    case APP_SETTING_WAKE_PLAYER: return (int)g_app_screen_wake_player;
    case APP_SETTING_WAKE_SD: return (int)g_app_screen_wake_sd;
    case APP_SETTING_MANUAL_GUARD: return (int)g_app_screen_manual_guard;
    case APP_SETTING_ALARM: return (int)g_app_clock_alarm;
    case APP_SETTING_AUTO_SLEEP: return (int)g_app_screen_sleep_minutes;
    case APP_SETTING_UART_DEBUG: return (int)g_app_sys_uart_debug;
    case APP_SETTING_TIMER_SLEEP: return (int)g_app_screen_timer_sleep;
    case APP_SETTING_SMALL_SECONDS: return (int)g_app_sys_small_seconds;
    case APP_SETTING_MENU_NUMBERS: return (int)wegui.setting.menu_numbers_en;
    case APP_SETTING_MENU_ICONS: return (int)g_app_sys_menu_icons;
    case APP_SETTING_HOME_KEY_ICONS: return (int)g_app_sys_home_key_icons;
    default:                     return 0;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 注册并加载 UI 参数组（默认值或存储值） */
int app_settings_ui_init(void)
{
    nvs_store_t *store = NULL;
    int ret;

    if ((sizeof(s_ui_settings) / sizeof(s_ui_settings[0])) != (size_t)APP_SETTING_COUNT)
        return ERR_PARAM;

#if APP_STORAGE_PARAM_EN
    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);
#endif
    ret = settings_svc_register(&s_ui_group, store, s_ui_settings, (uint16_t)APP_SETTING_COUNT);
    if (ret != ERR_OK) return ret;

    ret = settings_svc_load(&s_ui_group);
    if (ret != ERR_OK) return ret;

#if APP_STORAGE_PARAM_EN
    /* 默认值已生效，但上层仍须知道当前无法持久化。 */
    if (!store) return ERR_NOT_READY;
#endif
    return ERR_OK;
}

/* 保存单个 UI 参数 */
int app_settings_ui_save(app_setting_id_t id)
{
    int ret;

    /* 转无符号比较：负数 id 同样被拦截 */
    if ((unsigned)id >= (unsigned)APP_SETTING_COUNT) {
        return ERR_PARAM;
    }

    ret = settings_svc_save(&s_ui_group, (uint16_t)id);
    if (ret != ERR_OK) {
        LOG_E("save id=%d failed (%d)", (int)id, ret);
    } else {
        LOG_I("save \"%s\" = %d", s_ui_settings[id].key, ui_value_of(id));
    }
    return ret;
}

/* 恢复 UI 组出厂值 */
int app_settings_ui_reset(void)
{
    int ret = settings_svc_reset_all(&s_ui_group);
#if APP_STORAGE_PARAM_EN
    if (ret == ERR_OK && !s_ui_group.store) return ERR_NOT_READY;
#endif
    return ret;
}
