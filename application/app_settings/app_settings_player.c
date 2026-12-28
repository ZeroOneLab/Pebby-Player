/**
 * @file    app_settings_player.c
 * @brief   本地播放模式、显示与听歌统计持久化
 */

#include "app_settings_player.h"

#include "app_config.h"
#include "app_player.h"
#include "error_code.h"
#include "nvs_svc.h"
#include "settings_svc.h"

#define LOG_TAG "app_settings_player"
#include "log_svc.h"

#if APP_PLAYER_EN
int16_t g_app_player_scroll[APP_PLAYER_SCROLL_COUNT] = {
    [APP_PLAYER_SCROLL_TITLE_PACE] = APP_PLAYER_SCROLL_PACE_DEFAULT_MS,
    [APP_PLAYER_SCROLL_LYRIC_PACE] = APP_PLAYER_SCROLL_PACE_DEFAULT_MS,
    [APP_PLAYER_SCROLL_TITLE_WAIT] = APP_PLAYER_SCROLL_WAIT_DEFAULT_S,
};
#endif

#if APP_STORAGE_PARAM_EN && APP_PLAYER_EN

static uint8_t          s_mode = APP_PLAYER_MODE_DEFAULT;
static uint8_t          s_scope = APP_PLAYER_SCOPE_DEFAULT;
static uint8_t          s_display_flags = APP_PLAYER_DISPLAY_DEFAULT;
static int16_t          s_lyric_offset_ms;
static settings_group_t s_player_group;
static uint8_t s_listening_ready;

#define PLAYER_LISTENING_KEY "player.listen_seconds"

static void mode_apply(const param_item_t *item)
{
    int ret = app_player_set_mode((app_player_mode_t)*(const uint8_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply player mode failed: %d", ret);
}

static void scope_apply(const param_item_t *item)
{
    int ret = app_player_set_scope((app_player_scope_t)*(const uint8_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply player scope failed: %d", ret);
}

static void display_apply(const param_item_t *item)
{
    int ret = app_player_set_display_flags(*(const uint8_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply player display failed: %d", ret);
}

static void lyric_offset_apply(const param_item_t *item)
{
    int ret = app_player_set_lyric_offset(*(const int16_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply lyric offset failed: %d", ret);
}

static const param_item_t s_player_settings[] = {
    PARAM_U8("player.mode", s_mode, APP_PLAYER_MODE_DEFAULT,
             0, APP_PLAYER_MODE_COUNT - 1, mode_apply),
    PARAM_U8("player.scope", s_scope, APP_PLAYER_SCOPE_DEFAULT,
             0, APP_PLAYER_SCOPE_COUNT - 1, scope_apply),
    PARAM_U8("player.display_flags", s_display_flags, APP_PLAYER_DISPLAY_DEFAULT,
             0, APP_PLAYER_DISPLAY_MASK, display_apply),
    PARAM_I16("player.lyric_offset", s_lyric_offset_ms, 0,
              -APP_PLAYER_LYRIC_OFFSET_MAX_MS, APP_PLAYER_LYRIC_OFFSET_MAX_MS,
              lyric_offset_apply),
    PARAM_I16("player.title_scroll_ms", g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_PACE],
              APP_PLAYER_SCROLL_PACE_DEFAULT_MS, APP_PLAYER_SCROLL_PACE_MIN_MS,
              APP_PLAYER_SCROLL_PACE_MAX_MS, NULL),
    PARAM_I16("player.lyric_scroll_ms", g_app_player_scroll[APP_PLAYER_SCROLL_LYRIC_PACE],
              APP_PLAYER_SCROLL_PACE_DEFAULT_MS, APP_PLAYER_SCROLL_PACE_MIN_MS,
              APP_PLAYER_SCROLL_PACE_MAX_MS, NULL),
    /* 沿用旧键，已保存的秒数现在用于开头等待。 */
    PARAM_I16("player.title_tail_s", g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_WAIT],
              APP_PLAYER_SCROLL_WAIT_DEFAULT_S, APP_PLAYER_SCROLL_WAIT_MIN_S,
              APP_PLAYER_SCROLL_WAIT_MAX_S, NULL),
};

int app_settings_player_init(void)
{
    nvs_store_t *store;
    int ret;

    s_listening_ready = 0u;
    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME,
                               APP_STORAGE_PARAM_PARTITION);
    ret = settings_svc_register(&s_player_group, store, s_player_settings,
                               (uint16_t)(sizeof(s_player_settings) /
                                          sizeof(s_player_settings[0])));
    if (ret != ERR_OK) return ret;

    /* 统计独立读写，不随普通设置保存，避免播放中新增 Flash 写入。 */
    if (store) {
        uint32_t seconds;
        ret = nvs_svc_get_u32(store, PLAYER_LISTENING_KEY, &seconds, 0u);
        if (ret != ERR_OK && ret != ERR_NOT_FOUND) return ret;
        ret = app_player_restore_listening_time(seconds);
        if (ret != ERR_OK) return ret;
        s_listening_ready = 1u;
    }

    ret = settings_svc_load(&s_player_group);
    if (ret != ERR_OK) return ret;
    if (store) {
        uint32_t value;

        /* 仅新记录缺失时迁移旧的互斥选择；初始化不写 Flash。 */
        ret = nvs_svc_get_u32(store, "player.display_flags", &value, 0u);
        if (ret == ERR_NOT_FOUND &&
            nvs_svc_get_u32(store, "player.display", &value, 0u) == ERR_OK && value <= 1u) {
            s_display_flags = value ? APP_PLAYER_DISPLAY_SPECTRUM : APP_PLAYER_DISPLAY_LYRIC;
            ret = app_player_set_display_flags(s_display_flags);
            if (ret != ERR_OK) return ret;
        }
    }
    return store ? ERR_OK : ERR_NOT_READY;
}

int app_settings_player_save(void)
{
    app_player_mode_t mode;
    app_player_scope_t scope;
    int ret = app_player_get_mode(&mode);
    if (ret != ERR_OK) return ret;
    s_mode = (uint8_t)mode;
    ret = app_player_get_scope(&scope);
    if (ret != ERR_OK) return ret;
    s_scope = (uint8_t)scope;
    ret = app_player_get_display_flags(&s_display_flags);
    if (ret != ERR_OK) return ret;
    ret = app_player_get_lyric_offset(&s_lyric_offset_ms);
    if (ret != ERR_OK) return ret;
    return settings_svc_save_all(&s_player_group);
}

/* 由播放器在持有快照锁、输出停稳后调用；失败时保留脏状态。 */
int app_settings_player_save_listening(uint32_t seconds)
{
    if (!s_listening_ready || !s_player_group.store) return ERR_NOT_READY;
    return nvs_svc_set_u32(s_player_group.store, PLAYER_LISTENING_KEY, seconds);
}

int app_settings_player_reset_listening(void)
{
    int ret;

    if (!s_player_group.store) return ERR_NOT_READY;
    ret = nvs_svc_del(s_player_group.store, PLAYER_LISTENING_KEY);
    if (ret == ERR_NOT_FOUND) ret = ERR_OK;
    if (ret == ERR_OK) s_listening_ready = 1u;
    return ret;
}

int app_settings_player_reset(void)
{
    int ret;

    /* 先删除旧键，避免复位后下次启动再次迁移旧选择。 */
    if (s_player_group.store) {
        ret = nvs_svc_del(s_player_group.store, "player.display");
        if (ret != ERR_OK && ret != ERR_NOT_FOUND) return ret;
    }
    ret = settings_svc_reset_all(&s_player_group);
    if (ret == ERR_OK && !s_player_group.store) return ERR_NOT_READY;
    return ret;
}

#else

int app_settings_player_save_listening(uint32_t seconds)
{
    (void)seconds;
    return ERR_NOT_SUPPORT;
}

int app_settings_player_reset_listening(void)
{
    return ERR_NOT_SUPPORT;
}

int app_settings_player_init(void)
{
    return ERR_NOT_SUPPORT;
}

int app_settings_player_save(void)
{
    return ERR_NOT_SUPPORT;
}

int app_settings_player_reset(void)
{
    return ERR_NOT_SUPPORT;
}

#endif /* APP_STORAGE_PARAM_EN && APP_PLAYER_EN */
