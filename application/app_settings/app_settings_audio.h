#ifndef APP_SETTINGS_AUDIO_H
#define APP_SETTINGS_AUDIO_H

#include "audio_dev.h"
#include "audio_eq.h"

/* 预设编号存入参数区，1 已停用。 */
typedef enum {
    APP_EQ_CUSTOM,
    APP_EQ_BASS_BOOST = 2,
    APP_EQ_VOCALS,
    APP_EQ_SOFT_TREBLE,
    APP_EQ_BASS_EXTRA,
    APP_EQ_FLAT = 6,  /* 保留已存的自定义和四种音效编号 */
    APP_EQ_PRESET_COUNT,
} app_eq_preset_t;

/* 本地播放与 USB 声卡共用的设备输出参数。 */
int app_settings_audio_init(void);
int app_settings_audio_save_volume(void);
int app_settings_audio_select_volume_mode(audio_volume_mode_t mode);
int app_settings_audio_save_stereo(void);
int app_settings_audio_save_channel_mode(void);
app_eq_preset_t app_settings_audio_eq_preset(void);
audio_eq_gains_t app_settings_audio_custom_eq(void);
int app_settings_audio_apply_eq(void);
int app_settings_audio_select_eq_preset(app_eq_preset_t preset);
int app_settings_audio_save_custom_eq(audio_eq_gains_t gains);
int app_settings_audio_reset(void);

#endif /* APP_SETTINGS_AUDIO_H */
