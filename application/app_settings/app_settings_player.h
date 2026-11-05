/**
 * @file    app_settings_player.h
 * @brief   播放器参数组 —— 音量、音效、显示与播放模式
 *
 * 存储键：player.volume / player.mode / player.scope / player.display_flags / player.lyric_offset
 *         player.stereo_strength（缺失时默认关闭）
 * 只读统计键：player.listen_seconds；停稳后独立保存，不随普通设置写入。
 * 保存时机：设置确认、离开音乐设置或退出播放页时由 UI 调用。
 */

#ifndef APP_SETTINGS_PLAYER_H
#define APP_SETTINGS_PLAYER_H

#include <stdint.h>

/**
 * @brief   绑定并加载播放器参数组
 * @param   无
 * @retval  ERR_OK 参数已生效且存储可用
 * @retval  ERR_NOT_READY 默认值已生效，但存储未就绪
 * @retval  ERR_NOT_SUPPORT 功能未启用
 * @retval  其他 参数表或加载错误
 * @note    必须在 app_player_init() 之后调用。
 */
int app_settings_player_init(void);

/**
 * @brief   读取当前播放器音量、音效、显示与模式并保存
 * @retval  ERR_OK 成功（含值未变化）；其他见 settings_svc_save
 */
int app_settings_player_save(void);

/**
 * @brief   保存累计听歌秒数；仅供播放器持锁且输出停稳后调用
 * @param   [in] seconds: 待保存的累计秒数
 * @retval  ERR_OK 成功；ERR_NOT_READY 存储未加载；其他为存储错误
 */
int app_settings_player_save_listening(uint32_t seconds);

/**
 * @brief   删除累计听歌记录；仅供播放器恢复出厂流程持锁调用
 * @param   无
 * @retval  ERR_OK 已删除或不存在；ERR_NOT_READY 存储未就绪；其他为存储错误
 */
int app_settings_player_reset_listening(void);

/**
 * @brief   恢复播放器参数组出厂值（包括音量、音效、显示与模式）
 * @retval  ERR_OK 成功；其他见 settings_svc_reset_all
 */
int app_settings_player_reset(void);

#endif /* APP_SETTINGS_PLAYER_H */
