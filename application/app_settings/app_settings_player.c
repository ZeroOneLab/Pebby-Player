/**
 * @file    app_settings_player.c
 * @brief   播放器参数组 —— 音乐音量持久化
 */

#include "app_settings_player.h"

#include "app_config.h"
#include "app_player.h"
#include "error_code.h"
#include "nvs_svc.h"
#include "settings_svc.h"

#define LOG_TAG "app_settings_player"
#include "log_svc.h"

#if APP_STORAGE_PARAM_EN

/* 参数表只放一项；后续播放模式等参数在这里追加 */
#define APP_SETTING_PLAYER_VOLUME_INDEX  0u

static uint8_t          s_volume = APP_PLAYER_VOLUME_DEFAULT;
static settings_group_t s_player_group;

static void volume_apply(const param_item_t *item)
{
    (void)app_player_set_volume(*(const uint8_t *)item->var);
}

static const param_item_t s_player_settings[] = {
    PARAM_U8("player.volume", s_volume, APP_PLAYER_VOLUME_DEFAULT,
             0, AUDIO_DEV_VOLUME_MAX, volume_apply),
};

void app_settings_player_init(void)
{
    nvs_store_t *store;

    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME,
                               APP_STORAGE_PARAM_PARTITION);

    if (settings_svc_register(&s_player_group, store, s_player_settings,
                              (uint16_t)(sizeof(s_player_settings) /
                                         sizeof(s_player_settings[0]))) != ERR_OK) {
        LOG_E("player settings register failed");
        return;
    }

    if (settings_svc_load(&s_player_group) != ERR_OK) {
        LOG_E("player settings load failed");
        return;
    }

    LOG_I("load \"player.volume\" = %u", (unsigned)s_volume);
}

int app_settings_player_save(void)
{
    uint8_t current;

    if (app_player_get_volume(&current) == ERR_OK) {
        s_volume = current;
    }

    return settings_svc_save(&s_player_group, APP_SETTING_PLAYER_VOLUME_INDEX);
}

int app_settings_player_reset(void)
{
    return settings_svc_reset_all(&s_player_group);
}

#else

void app_settings_player_init(void)
{
}

int app_settings_player_save(void)
{
    return ERR_NOT_SUPPORT;
}

int app_settings_player_reset(void)
{
    return ERR_NOT_SUPPORT;
}

#endif /* APP_STORAGE_PARAM_EN */
