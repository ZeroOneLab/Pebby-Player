#include "app_settings_audio.h"

#include "app_config.h"
#include "audio_svc.h"
#include "error_code.h"
#include <stddef.h>
#include <string.h>

#if APP_AUDIO_EN
static const audio_eq_gains_t s_eq_presets[APP_EQ_PRESET_COUNT] = {
    [APP_EQ_FLAT]        = { .db = {  0, 0,  0 } },
    [APP_EQ_BASS_BOOST]  = { .db = {  4, 0,  0 } },
    [APP_EQ_VOCALS]      = { .db = { -1, 3,  0 } },
    [APP_EQ_SOFT_TREBLE] = { .db = {  0, 0, -2 } },
    [APP_EQ_BASS_EXTRA]  = { .db = {  7, 0,  0 } },
};

typedef struct {
    audio_eq_gains_t custom;
    app_eq_preset_t preset;
} eq_settings_t;

static const eq_settings_t s_flat = { .preset = APP_EQ_FLAT };
static eq_settings_t s_eq;

#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"

#define AUDIO_VOLUME_KEY       "audio.volume30"
#define AUDIO_VOLUME_MODE_KEY  "audio.volume_mode"
#define LEGACY_AUDIO_VOLUME    "audio.volume"
#define LEGACY_VOLUME_MAX      33u
#define AUDIO_STEREO_KEY       "audio.stereo_strength"
#define AUDIO_CHANNEL_MODE_KEY "audio.channel_mode"
#define AUDIO_EQ_KEY           "audio.eq"
#define AUDIO_EQ_FIELD_BITS    5u
#define AUDIO_EQ_PRESET_BITS   3u
#define AUDIO_EQ_PRESET_SHIFT  (AUDIO_EQ_FIELD_BITS * AUDIO_EQ_BANDS)
#define AUDIO_EQ_FORMAT_V2     (UINT32_C(1) << 31)
#define AUDIO_EQ_HAS_CUSTOM    (UINT32_C(1) << 30)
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

/* 旧共用音量从第 24 档开始每步 1 dB。向下取整，升级时不提高增益。
 * 更早的播放器和 USB 独立设置每步 1.5 dB，合并时取较低的有效值。 */
static uint8_t read_volume(void)
{
    uint8_t level = read_level(AUDIO_VOLUME_KEY, AUDIO_DEV_VOLUME_MAX);
    if (level <= AUDIO_DEV_VOLUME_MAX) return level;

    level = read_level(LEGACY_AUDIO_VOLUME, LEGACY_VOLUME_MAX);
    if (level <= LEGACY_VOLUME_MAX) {
        if (level <= 24u) return level;
        return (uint8_t)(24u + (level - 24u) * 2u / 3u);
    }

    uint8_t player = read_level(LEGACY_PLAYER_VOLUME, LEGACY_VOLUME_MAX);
    uint8_t usb = read_level(LEGACY_USB_VOLUME, LEGACY_VOLUME_MAX);
    level = player < usb ? player : usb;
    if (level > LEGACY_VOLUME_MAX) return APP_AUDIO_VOLUME_DEFAULT;
    return level > AUDIO_DEV_VOLUME_MAX ? AUDIO_DEV_VOLUME_MAX : level;
}

/* 新记录同时保存启用的预设和自定义档位，兼容旧记录中单独保存的曲线。 */
static eq_settings_t read_eq(void)
{
    eq_settings_t settings = s_flat;
    uint32_t packed;

    if (nvs_svc_get_u32(s_store, AUDIO_EQ_KEY, &packed, 0u) != ERR_OK) return settings;
    const uint8_t versioned = (packed & AUDIO_EQ_FORMAT_V2) != 0u;
    const uint8_t has_custom = versioned && (packed & AUDIO_EQ_HAS_CUSTOM);
    const unsigned bits = versioned ? AUDIO_EQ_FIELD_BITS : 4u;
    const uint32_t mask = (1u << bits) - 1u;
    const int min_db = versioned ? AUDIO_EQ_MIN_DB : -6;
    const int max_db = versioned ? AUDIO_EQ_MAX_DB : 6;

    packed &= ~AUDIO_EQ_FORMAT_V2;
    if (has_custom) packed &= ~AUDIO_EQ_HAS_CUSTOM;
    const unsigned used_bits = bits * AUDIO_EQ_BANDS + (versioned ? AUDIO_EQ_PRESET_BITS : 0u);
    if (packed >> used_bits) return settings;
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++) {
        const int gain = (int)(packed & mask) + min_db;
        if (gain > max_db) return s_flat;
        settings.custom.db[i] = (int8_t)gain;
        packed >>= bits;
    }
    settings.preset = APP_EQ_CUSTOM;
    if (packed >= APP_EQ_BASS_BOOST && packed < APP_EQ_PRESET_COUNT) {
        if (has_custom) {
            settings.preset = (app_eq_preset_t)packed;
        } else if (memcmp(&settings.custom, &s_eq_presets[packed], sizeof(settings.custom)) == 0) {
            settings.preset = (app_eq_preset_t)packed;
            settings.custom = (audio_eq_gains_t){0};
        }
    }
    return settings;
}
#endif

int app_settings_audio_init(void)
{
    uint8_t volume = APP_AUDIO_VOLUME_DEFAULT;
    audio_volume_mode_t volume_mode = AUDIO_VOLUME_MODE_DEFAULT;
    audio_dev_output_effects_t effects = {0};
    s_eq = s_flat;

#if APP_STORAGE_PARAM_EN
    s_store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);
    if (s_store) {
        volume = read_volume();
        const uint8_t saved_volume_mode = read_level(AUDIO_VOLUME_MODE_KEY, AUDIO_VOLUME_MODE_COUNT - 1u);
        uint8_t saved_stereo = read_level(AUDIO_STEREO_KEY, AUDIO_DEV_STEREO_STRENGTH_MAX);
        const uint8_t saved_channels = read_level(AUDIO_CHANNEL_MODE_KEY, AUDIO_DEV_CHANNEL_MASK);

        if (saved_volume_mode < AUDIO_VOLUME_MODE_COUNT)
            volume_mode = (audio_volume_mode_t)saved_volume_mode;
        if (saved_stereo > AUDIO_DEV_STEREO_STRENGTH_MAX)
            saved_stereo = read_level(LEGACY_PLAYER_STEREO, AUDIO_DEV_STEREO_STRENGTH_MAX);
        if (saved_stereo <= AUDIO_DEV_STEREO_STRENGTH_MAX) effects.stereo_strength = saved_stereo;
        if (saved_channels <= AUDIO_DEV_CHANNEL_MASK) effects.channel_mode = saved_channels;
        s_eq = read_eq();
    }
#endif
    int rc = audio_svc_set_volume_config(volume, volume_mode);
    if (rc == ERR_OK) rc = audio_svc_set_output_effects(effects);
    if (rc == ERR_OK) rc = app_settings_audio_apply_eq();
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

int app_settings_audio_select_volume_mode(audio_volume_mode_t mode)
{
    if ((unsigned)mode >= AUDIO_VOLUME_MODE_COUNT) return ERR_RANGE;
    if (mode == audio_svc_get_volume_mode()) return ERR_OK;
#if APP_STORAGE_PARAM_EN
    int rc = save_level(AUDIO_VOLUME_MODE_KEY, (uint8_t)mode, AUDIO_VOLUME_MODE_COUNT - 1u);
    if (rc != ERR_OK) return rc;
#endif
    return audio_svc_set_volume_mode(mode);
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

app_eq_preset_t app_settings_audio_eq_preset(void)
{
    return s_eq.preset;
}

audio_eq_gains_t app_settings_audio_custom_eq(void)
{
    return s_eq.custom;
}

int app_settings_audio_apply_eq(void)
{
    return audio_eq_set_gains(s_eq.preset == APP_EQ_CUSTOM ? &s_eq.custom : &s_eq_presets[s_eq.preset]);
}

static int save_eq(eq_settings_t settings)
{
#if APP_STORAGE_PARAM_EN
    if (!s_store) return ERR_NOT_READY;
    uint32_t packed = AUDIO_EQ_FORMAT_V2;
    uint32_t previous;

    if (settings.preset != APP_EQ_CUSTOM)
        packed |= AUDIO_EQ_HAS_CUSTOM | ((uint32_t)settings.preset << AUDIO_EQ_PRESET_SHIFT);
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++)
        packed |= (uint32_t)(settings.custom.db[i] - AUDIO_EQ_MIN_DB) << (i * AUDIO_EQ_FIELD_BITS);
    if (nvs_svc_get_u32(s_store, AUDIO_EQ_KEY, &previous, 0u) != ERR_OK || previous != packed) {
        int rc = nvs_svc_set_u32(s_store, AUDIO_EQ_KEY, packed);
        if (rc != ERR_OK) return rc;
    }
#endif
    s_eq = settings;
    return app_settings_audio_apply_eq();
}

int app_settings_audio_select_eq_preset(app_eq_preset_t preset)
{
    if (preset != APP_EQ_CUSTOM &&
        ((unsigned)preset < APP_EQ_BASS_BOOST || (unsigned)preset >= APP_EQ_PRESET_COUNT))
        return ERR_RANGE;
    return save_eq((eq_settings_t){ .custom = s_eq.custom, .preset = preset });
}

int app_settings_audio_save_custom_eq(audio_eq_gains_t gains)
{
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++) {
        if (gains.db[i] < AUDIO_EQ_MIN_DB || gains.db[i] > AUDIO_EQ_MAX_DB)
            return ERR_RANGE;
    }
    return save_eq((eq_settings_t){ .custom = gains, .preset = APP_EQ_CUSTOM });
}

int app_settings_audio_reset(void)
{
#if APP_STORAGE_PARAM_EN
    static const char *const keys[] = {
        LEGACY_PLAYER_VOLUME, LEGACY_USB_VOLUME, LEGACY_PLAYER_STEREO, LEGACY_AUDIO_VOLUME,
        AUDIO_VOLUME_KEY, AUDIO_VOLUME_MODE_KEY, AUDIO_STEREO_KEY, AUDIO_EQ_KEY, AUDIO_CHANNEL_MODE_KEY
    };

    if (!s_store) return ERR_NOT_READY;
    for (unsigned i = 0u; i < sizeof(keys) / sizeof(keys[0]); i++) {
        int rc = nvs_svc_del(s_store, keys[i]);

        if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
    }
#endif
    const audio_dev_output_effects_t effects = {0};
    int rc = audio_svc_set_output_effects(effects);
    if (rc == ERR_OK)
        rc = audio_svc_set_volume_config(APP_AUDIO_VOLUME_DEFAULT, AUDIO_VOLUME_MODE_DEFAULT);
    if (rc != ERR_OK) return rc;
    s_eq = s_flat;
    return app_settings_audio_apply_eq();
}
#endif /* APP_AUDIO_EN */
