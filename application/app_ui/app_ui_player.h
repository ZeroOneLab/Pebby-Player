#ifndef APP_UI_PLAYER_H
#define APP_UI_PLAYER_H

#include <stdint.h>

#include "wegui_4key_port.h"
#include "app_player.h"

/**
 * @brief   获取当前语言的播放错误提示
 * @param   [in] rc: 错误码
 * @param   [in] rejection: 可为空的格式详情
 * @retval  非 NULL  只读提示文本，下次调用前有效
 * @note    仅 UI 任务调用；返回指针可能引用共享缓冲，不得修改或释放。
 */
char *app_player_ui_error_text(int rc, const audio_reject_info_t *rejection);

/* 菜单控件数据源，只在 UI 任务访问；模式数组按 app_player_mode_t 索引。 */
extern uint8_t g_app_player_mode_selected[APP_PLAYER_MODE_COUNT];
extern uint8_t g_app_player_scope_selected[APP_PLAYER_SCOPE_COUNT];
extern uint8_t g_app_player_inline_selected;
extern uint8_t g_app_player_lyric_selected;
extern uint8_t g_app_player_spectrum_selected;
extern int16_t g_app_player_volume;
extern int16_t g_app_player_lyric_offset;
extern int16_t g_app_player_stereo_strength; /**< 音效滑条临时值，取消时不提交 */

extern int16_t g_app_player_timer_minutes;
extern uint8_t g_app_player_finish_track;

/** @brief 同步一次性剩余分钟与到期状态，不重置计时。 */
void app_player_ui_timer_begin(void);

/** @brief 定时菜单周期同步；滑条编辑期间保留编辑值。 */
void app_player_ui_timer_loop(void);

/** @brief 打开剩余分钟滑条，仅确认实际修改后才重设计时。 */
void app_player_ui_timer_edit_begin(void);
void app_player_ui_timer_edit_change(void);
void app_player_ui_timer_edit_save(void);

/** @brief 修改到期策略，不重置剩余时间。 */
void app_player_ui_finish_track_change(void);

/** @return 1 已停止；0 会话仍占用并提示用户手动停止。不提交停止请求。 */
uint8_t app_player_ui_require_stopped(void);

/** @brief 返回当前播放页面；无会话时只提示，不启动播放。 */
void app_player_ui_now_playing(void);

/** @brief 音乐菜单显式停止播放并取消一次性定时，清理由音频任务完成。 */
void app_player_ui_stop(void);

/**
 * @brief   以只读弹窗显示累计听歌时长，不修改或保存统计
 * @param   无
 * @retval  无
 */
void app_player_ui_listening_time(void);

/**
 * @brief   显示 MP3 的四行只读格式说明
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用，8 秒自动关闭；码率指常规 Layer III 上限，位宽指解码输出。
 */
void app_player_ui_mp3_info(void);

/**
 * @brief   显示 FLAC 的四行只读格式说明
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用，8 秒自动关闭；压缩码率随内容变化，16/24-bit 源统一输出 16-bit。
 */
void app_player_ui_flac_info(void);

/**
 * @brief   显示 WAV PCM16 的四行只读格式说明
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用，8 秒自动关闭；码率为采样率乘位宽乘声道数，不是压缩码率。
 */
void app_player_ui_wav_info(void);

/**
 * @brief   进入音乐设置时同步控件与播放器状态
 * @param   无
 * @retval  无
 */
void app_player_ui_settings_begin(void);

/**
 * @brief   保存音乐设置；持久化关闭时只保留运行期状态
 * @param   无
 * @retval  无
 */
void app_player_ui_settings_save(void);

/**
 * @brief   将模式勾选变化解释为互斥选择并保存
 * @param   无
 * @retval  无
 */
void app_player_ui_mode_change(void);

/**
 * @brief   将播放范围勾选变化解释为互斥选择并保存
 * @param   无
 * @retval  无
 */
void app_player_ui_scope_change(void);

/**
 * @brief   应用显示勾选并保存；分行时歌词与频谱互斥
 * @param   无
 * @retval  无
 */
void app_player_ui_display_change(void);

/**
 * @brief   将歌词偏移滑条值应用到播放器；正值为提前
 * @param   无
 * @retval  无
 */
void app_player_ui_lyric_offset_change(void);

/**
 * @brief   将音量滑条变化应用到播放器
 * @param   无
 * @retval  无
 */
void app_player_ui_volume_change(void);

/**
 * @brief   进入增强滑条时复制确认值；不访问硬件。
 * @param   无
 * @retval  无
 */
void app_player_ui_stereo_begin(void);

/**
 * @brief   确认增强滑条后提交，异步结果由 UI 周期检查。
 * @param   无
 * @retval  无
 */
void app_player_ui_stereo_save(void);

/**
 * @brief   在 UI 任务检查音效结果；成功后保存，失败提示但不停止播放。
 * @param   无
 * @retval  无
 */
void app_player_ui_effects_update(void);

/**
 * @brief   初始化音乐浏览页面的导航状态
 * @param   无
 * @retval  无
 */
void app_player_ui_browser_begin(void);

/**
 * @brief   检查介质并处理文件浏览页面切换
 * @param   无
 * @retval  无
 */
void app_player_ui_browser_loop(void);

/**
 * @brief   挂起或退出文件浏览器
 * @param   无
 * @retval  无
 */
void app_player_ui_browser_quit(void);

/** 确认移出歌曲或删除歌单。 */
void app_player_ui_playlist_confirm(void);

/**
 * @brief   初始化播放页面
 * @param   无
 * @retval  无
 */
void app_player_ui_play_begin(void);

/**
 * @brief   刷新播放状态并处理错误回退
 * @param   无
 * @retval  无
 */
void app_player_ui_play_loop(void);

/**
 * @brief   仅清理播放页面，保留播放会话和定时
 * @param   无
 * @retval  无
 */
void app_player_ui_play_quit(void);

/**
 * @brief   绘制播放页面
 * @param   [in] frames: UI 帧计数
 * @param   [in] time_count: 页面计时
 * @retval  1 已绘制
 * @retval  0 熄屏时跳过绘制
 */
uint8_t app_player_ui_play_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   处理播放页面按键
 * @param   [in] key: 1=上、2=左、3=下、4=右、5=中键
 * @param   [in] event: 按键事件
 * @retval  无
 */
void app_player_ui_key(uint8_t key, Key_return_t event);

#endif /* APP_UI_PLAYER_H */
