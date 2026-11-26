#include "app_settings_audio.h"

#include "app_config.h"
#include "audio_svc.h"
#include "error_code.h"
#include <stddef.h>

#if APP_AUDIO_EN
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"

#define AUDIO_VOLUME_KEY       "audio.volume"
#define AUDIO_STEREO_KEY       "audio.stereo_strength"
#define LEGACY_PLAYER_VOLUME  "player.volume"
#define LEGACY_USB_VOLUME     "usb.audio_volume"
#define LEGACY_PLAYER_STEREO  "player.stereo_strength"

static nvs_store_t *s_store;

static uint8_t read_level(const char *key, uint8_t maximum)
{
    uint32_t value;

    if (nvs_svc_get_u32(s_store, key, &value, 0u) == ERR_OK && value <= maximum)
        return (uint8_t)value;
    return maximum + 1u;
}

static int save_level(const char *key, uint8_t level, uint8_t maximum)
{
    if (!s_store) return ERR_NOT_READY;
    if (read_level(key, maximum) == level) return ERR_OK;
    return nvs_svc_set_u32(s_store, key, level);
}
#endif

int app_settings_audio_init(void)
{
    uint8_t volume = APP_AUDIO_VOLUME_DEFAULT;
    uint8_t stereo = 0u;

#if APP_STORAGE_PARAM_EN
    s_store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);
    if (s_store) {
        uint8_t saved_volume = read_level(AUDIO_VOLUME_KEY, AUDIO_DEV_VOLUME_MAX);
        uint8_t saved_stereo = read_level(AUDIO_STEREO_KEY, AUDIO_DEV_STEREO_STRENGTH_MAX);

        if (saved_volume > AUDIO_DEV_VOLUME_MAX) {
            uint8_t player = read_level(LEGACY_PLAYER_VOLUME, AUDIO_DEV_VOLUME_MAX);
            uint8_t usb = read_level(LEGACY_USB_VOLUME, AUDIO_DEV_VOLUME_MAX);

            /* 合并旧音量时取较低的有效值，避免升级后突然变响。 */
            saved_volume = player < usb ? player : usb;
        }
        if (saved_stereo > AUDIO_DEV_STEREO_STRENGTH_MAX)
            saved_stereo = read_level(LEGACY_PLAYER_STEREO, AUDIO_DEV_STEREO_STRENGTH_MAX);
        if (saved_volume <= AUDIO_DEV_VOLUME_MAX) volume = saved_volume;
        if (saved_stereo <= AUDIO_DEV_STEREO_STRENGTH_MAX) stereo = saved_stereo;
    }
#endif
    int rc = audio_svc_set_volume(volume);
    if (rc == ERR_OK) rc = audio_svc_set_stereo_strength(stereo);
#if APP_STORAGE_PARAM_EN
    if (rc == ERR_OK && !s_store) rc = ERR_NOT_READY;
#endif
    return rc;
}

int app_settings_audio_save_volume(void)
{
#if APP_STORAGE_PARAM_EN
    uint8_t volume;
    int rc = audio_svc_get_volume(&volume);

    return rc == ERR_OK ? save_level(AUDIO_VOLUME_KEY, volume, AUDIO_DEV_VOLUME_MAX) : rc;
#else
    return ERR_OK;
#endif
}

int app_settings_audio_save_stereo(void)
{
#if APP_STORAGE_PARAM_EN
    uint8_t stereo;
    int rc = audio_svc_get_stereo_strength(&stereo, NULL, NULL);

    return rc == ERR_OK ? save_level(AUDIO_STEREO_KEY, stereo, AUDIO_DEV_STEREO_STRENGTH_MAX) : rc;
#else
    return ERR_OK;
#endif
}

int app_settings_audio_reset(void)
{
#if APP_STORAGE_PARAM_EN
    static const char *const keys[] = {
        LEGACY_PLAYER_VOLUME, LEGACY_USB_VOLUME, LEGACY_PLAYER_STEREO,
        AUDIO_VOLUME_KEY, AUDIO_STEREO_KEY
    };

    if (!s_store) return ERR_NOT_READY;
    for (unsigned i = 0u; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int rc = nvs_svc_del(s_store, keys[i]);

        if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
    }
#endif
    int rc = audio_svc_set_stereo_strength(0u);
    return rc == ERR_OK ? audio_svc_set_volume(APP_AUDIO_VOLUME_DEFAULT) : rc;
}
#endif /* APP_AUDIO_EN */
