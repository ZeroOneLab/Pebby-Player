#ifndef APP_SETTINGS_AUDIO_H
#define APP_SETTINGS_AUDIO_H

/* 本地播放与 USB 声卡共用的设备输出参数。 */
int app_settings_audio_init(void);
int app_settings_audio_save_volume(void);
int app_settings_audio_save_stereo(void);
int app_settings_audio_save_channel_mode(void);
int app_settings_audio_save_eq(void);
int app_settings_audio_reset(void);

#endif /* APP_SETTINGS_AUDIO_H */
