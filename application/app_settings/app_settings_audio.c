#include "app_settings_audio.h"

#include "app_config.h"
#include "audio_eq.h"
#include "audio_svc.h"
#include "error_code.h"
#include <stddef.h>

#if APP_AUDIO_EN
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"

#define AUDIO_VOLUME_KEY       "audio.volume"
#define AUDIO_STEREO_KEY       "audio.stereo_strength"
#define AUDIO_CHANNEL_MODE_KEY "audio.channel_mode"
#define AUDIO_EQ_KEY           "audio.eq"
#define AUDIO_EQ_FIELD_BITS    5u
#define AUDIO_EQ_FORMAT_V2     (UINT32_C(1) << 31)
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

/* 最高位区分新版 5 位档位和原来的 4 位 ±6 dB 档位。 */
static audio_eq_gains_t read_eq(void)
{
    audio_eq_gains_t gains = {0};
    uint32_t packed;

    if (nvs_svc_get_u32(s_store, AUDIO_EQ_KEY, &packed, 0u) != ERR_OK) return gains;
    const uint8_t versioned = (packed & AUDIO_EQ_FORMAT_V2) != 0u;
    const unsigned bits = versioned ? AUDIO_EQ_FIELD_BITS : 4u;
    const uint32_t mask = (1u << bits) - 1u;
    const int min_db = versioned ? AUDIO_EQ_MIN_DB : -6;
    const int max_db = versioned ? AUDIO_EQ_MAX_DB : 6;

    packed &= ~AUDIO_EQ_FORMAT_V2;
    if (packed >> (bits * AUDIO_EQ_BANDS)) return gains;
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++) {
        const int gain = (int)(packed & mask) + min_db;
        if (gain > max_db) return (audio_eq_gains_t){0};
        gains.db[i] = (int8_t)gain;
        packed >>= bits;
    }
    return gains;
}
#endif

int app_settings_audio_init(void)
{
    uint8_t volume = APP_AUDIO_VOLUME_DEFAULT;
    audio_dev_output_effects_t effects = {0};
    audio_eq_gains_t gains = {0};

#if APP_STORAGE_PARAM_EN
    s_store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);
    if (s_store) {
        uint8_t saved_volume = read_level(AUDIO_VOLUME_KEY, AUDIO_DEV_VOLUME_MAX);
        uint8_t saved_stereo = read_level(AUDIO_STEREO_KEY, AUDIO_DEV_STEREO_STRENGTH_MAX);
        uint8_t saved_mode = read_level(AUDIO_CHANNEL_MODE_KEY, AUDIO_DEV_CHANNEL_MASK);

        if (saved_volume > AUDIO_DEV_VOLUME_MAX) {
            uint8_t player = read_level(LEGACY_PLAYER_VOLUME, AUDIO_DEV_VOLUME_MAX);
            uint8_t usb = read_level(LEGACY_USB_VOLUME, AUDIO_DEV_VOLUME_MAX);

            /* 合并旧音量时取较低的有效值，避免升级后突然变响。 */
            saved_volume = player < usb ? player : usb;
        }
        if (saved_stereo > AUDIO_DEV_STEREO_STRENGTH_MAX)
            saved_stereo = read_level(LEGACY_PLAYER_STEREO, AUDIO_DEV_STEREO_STRENGTH_MAX);
        if (saved_volume <= AUDIO_DEV_VOLUME_MAX) volume = saved_volume;
        if (saved_stereo <= AUDIO_DEV_STEREO_STRENGTH_MAX) effects.stereo_strength = saved_stereo;
        if (saved_mode <= AUDIO_DEV_CHANNEL_MASK) effects.channel_mode = saved_mode;
        gains = read_eq();
    }
#endif
    int rc = audio_svc_set_volume(volume);
    if (rc == ERR_OK) rc = audio_svc_set_output_effects(effects);
    if (rc == ERR_OK) rc = audio_eq_set_gains(&gains);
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

int app_settings_audio_save_channel_mode(void)
{
#if APP_STORAGE_PARAM_EN
    audio_dev_output_effects_t effects;
    int rc = audio_svc_get_output_effects(&effects, NULL, NULL);

    return rc == ERR_OK ? save_level(AUDIO_CHANNEL_MODE_KEY, effects.channel_mode,
                                     AUDIO_DEV_CHANNEL_MASK) : rc;
#else
    return ERR_OK;
#endif
}

int app_settings_audio_save_eq(void)
{
#if APP_STORAGE_PARAM_EN
    if (!s_store) return ERR_NOT_READY;
    const audio_eq_gains_t gains = audio_eq_get_gains();
    uint32_t packed = AUDIO_EQ_FORMAT_V2;
    uint32_t previous;

    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++)
        packed |= (uint32_t)(gains.db[i] - AUDIO_EQ_MIN_DB) << (i * AUDIO_EQ_FIELD_BITS);
    if (nvs_svc_get_u32(s_store, AUDIO_EQ_KEY, &previous, 0u) == ERR_OK && previous == packed)
        return ERR_OK;
    return nvs_svc_set_u32(s_store, AUDIO_EQ_KEY, packed);
#else
    return ERR_OK;
#endif
}

int app_settings_audio_reset(void)
{
#if APP_STORAGE_PARAM_EN
    static const char *const keys[] = {
        LEGACY_PLAYER_VOLUME, LEGACY_USB_VOLUME, LEGACY_PLAYER_STEREO,
        AUDIO_VOLUME_KEY, AUDIO_STEREO_KEY, AUDIO_EQ_KEY, AUDIO_CHANNEL_MODE_KEY
    };

    if (!s_store) return ERR_NOT_READY;
    for (unsigned i = 0u; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int rc = nvs_svc_del(s_store, keys[i]);

        if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
    }
#endif
    const audio_eq_gains_t flat = {0};
    const audio_dev_output_effects_t effects = {0};
    int rc = audio_svc_set_output_effects(effects);
    if (rc == ERR_OK) rc = audio_svc_set_volume(APP_AUDIO_VOLUME_DEFAULT);
    return rc == ERR_OK ? audio_eq_set_gains(&flat) : rc;
}
#endif /* APP_AUDIO_EN */
