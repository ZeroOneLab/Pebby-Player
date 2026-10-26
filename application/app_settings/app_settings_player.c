/**
 * @file    app_settings_player.c
 * @brief   播放器参数组 —— 音量与播放模式持久化
 */

#include "app_settings_player.h"

#include "app_config.h"
#include "app_player.h"
#include "error_code.h"
#include "nvs_svc.h"
#include "settings_svc.h"

#define LOG_TAG "app_settings_player"
#include "log_svc.h"

#if APP_STORAGE_PARAM_EN && APP_PLAYER_EN

static uint8_t          s_volume = APP_PLAYER_VOLUME_DEFAULT;
static uint8_t          s_mode = APP_PLAYER_MODE_DEFAULT;
static settings_group_t s_player_group;

static void volume_apply(const param_item_t *item)
{
    int ret = app_player_set_volume(*(const uint8_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply player volume failed: %d", ret);
}

static void mode_apply(const param_item_t *item)
{
    int ret = app_player_set_mode((app_player_mode_t)*(const uint8_t *)item->var);
    if (ret != ERR_OK) LOG_E("apply player mode failed: %d", ret);
}

static const param_item_t s_player_settings[] = {
    PARAM_U8("player.volume", s_volume, APP_PLAYER_VOLUME_DEFAULT,
             0, AUDIO_DEV_VOLUME_MAX, volume_apply),
    PARAM_U8("player.mode", s_mode, APP_PLAYER_MODE_DEFAULT,
             0, APP_PLAYER_MODE_COUNT - 1, mode_apply),
};

int app_settings_player_init(void)
{
    nvs_store_t *store;
    int ret;

    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME,
                               APP_STORAGE_PARAM_PARTITION);
    ret = settings_svc_register(&s_player_group, store, s_player_settings,
                               (uint16_t)(sizeof(s_player_settings) /
                                          sizeof(s_player_settings[0])));
    if (ret != ERR_OK) return ret;

    ret = settings_svc_load(&s_player_group);
    if (ret != ERR_OK) return ret;
    return store ? ERR_OK : ERR_NOT_READY;
}

int app_settings_player_save(void)
{
    app_player_mode_t mode;
    int ret = app_player_get_volume(&s_volume);

    if (ret != ERR_OK) return ret;
    ret = app_player_get_mode(&mode);
    if (ret != ERR_OK) return ret;
    s_mode = (uint8_t)mode;
    return settings_svc_save_all(&s_player_group);
}

int app_settings_player_reset(void)
{
    int ret = settings_svc_reset_all(&s_player_group);
    if (ret == ERR_OK && !s_player_group.store) return ERR_NOT_READY;
    return ret;
}

#else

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
