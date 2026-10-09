/**
 * @file    app_settings_ui.c
 * @brief   UI 参数组 —— 语言 / 亮度 / 帧率的持久化
 *
 * 参数绑定：
 *   - sys.language    -> g_app_sys_lang（复选框数据源），apply 同步 wegui.setting.language
 *   - sys.brightness  -> wegui.setting.brightness，apply 写屏幕对比度
 *   - sys.screen_fps  -> wegui.setting.screen_fps（wegui 每帧直接读取，无需 apply）
 *   - sys.ui_fps      -> wegui.setting.ui_fps（同上）
 */

#include "app_settings_ui.h"

#include "app_config.h"

#include "settings_svc.h"
#include "nvs_svc.h"

#define LOG_TAG "app_settings_ui"
#include "log_svc.h"

#include "error_code.h"

#include "lcd_wegui_driver.h"

/* ================================================================
 *  参数组与 UI 数据源
 * ================================================================ */

static settings_group_t s_ui_group;   /**< UI 参数组（本组 save / reset 使用） */

uint8_t g_app_sys_lang = 1;   /* 默认与 lcd_wegui_init 的 zh_CN 一致 */

/* ================================================================
 *  应用钩子（load / reset 后把参数值推送生效）
 * ================================================================ */

/* 语言：同步到 WeGUI 设置（下一帧绘制生效） */
static void lang_apply(const param_item_t *item)
{
    wegui.setting.language = (*(uint8_t *)item->var != 0) ? zh_CN : en_US;
}

/* 亮度：写屏幕对比度 */
static void bright_apply(const param_item_t *item)
{
    lcd_set_bright((uint8_t)(*(int16_t *)item->var));
}

/* ================================================================
 *  参数表（新增设置项 = 表里加一行；顺序与 app_setting_id_t 一致）
 * ================================================================ */

static const param_item_t s_ui_settings[] = {
    PARAM_U8 ("sys.language",   g_app_sys_lang,           1,    0,  1,   lang_apply),
    /* 默认亮度 0xCF 与 SSD1306 初始化对比度一致 */
    PARAM_I16("sys.brightness", wegui.setting.brightness, 0xCF, 0,  255, bright_apply),
    PARAM_I16("sys.screen_fps", wegui.setting.screen_fps, 60,   30, 120, NULL),
    PARAM_I16("sys.ui_fps",     wegui.setting.ui_fps,     60,   30, 120, NULL),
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
    default:                     return 0;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 注册并加载 UI 参数组（默认值或存储值） */
void app_settings_ui_init(void)
{
    nvs_store_t *store;
    uint16_t i;
    int ret;

    /* 表行数必须与 ID 枚举个数一致 */
    if ((sizeof(s_ui_settings) / sizeof(s_ui_settings[0])) != (size_t)APP_SETTING_COUNT) {
        LOG_E("table mismatch: table=%u, enum=%u",
              (unsigned)(sizeof(s_ui_settings) / sizeof(s_ui_settings[0])),
              (unsigned)APP_SETTING_COUNT);
        return;   /* 保持默认值运行 */
    }

    /* 按名获取存储（幂等 open）；未就绪时降级为仅默认值 */
    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);

    ret = settings_svc_register(&s_ui_group, store, s_ui_settings, (uint16_t)APP_SETTING_COUNT);
    if (ret != ERR_OK) {
        LOG_E("settings_svc_register failed (%d)", ret);
        return;
    }

    ret = settings_svc_load(&s_ui_group);
    if (ret != ERR_OK) {
        LOG_E("settings_svc_load failed (%d)", ret);
        return;
    }

    /* 打印加载后的值，便于确认持久化结果 */
    for (i = 0; i < (uint16_t)APP_SETTING_COUNT; i++) {
        LOG_I("load \"%s\" = %d", s_ui_settings[i].key, ui_value_of((app_setting_id_t)i));
    }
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

    if (ret != ERR_OK) {
        LOG_E("factory reset failed (%d)", ret);
    } else {
        LOG_I("factory reset done");
    }
    return ret;
}
