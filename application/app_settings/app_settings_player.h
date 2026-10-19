/**
 * @file    app_settings_player.h
 * @brief   播放器参数组 —— 当前仅持久化音乐音量
 *
 * 存储键：player.volume
 * 保存时机：退出播放页时由 UI 调用 app_settings_player_save()。
 */

#ifndef APP_SETTINGS_PLAYER_H
#define APP_SETTINGS_PLAYER_H

/**
 * @brief   注册并加载播放器参数组
 * @note    必须在 app_player_init() 之后调用；存储未就绪时降级为默认值。
 */
void app_settings_player_init(void);

/**
 * @brief   读取当前播放器音量并保存
 * @retval  ERR_OK 成功（含值未变化）；其他见 settings_svc_save
 */
int app_settings_player_save(void);

/**
 * @brief   恢复播放器参数组出厂值（音量回默认）
 * @retval  ERR_OK 成功；其他见 settings_svc_reset_all
 */
int app_settings_player_reset(void);

#endif /* APP_SETTINGS_PLAYER_H */
