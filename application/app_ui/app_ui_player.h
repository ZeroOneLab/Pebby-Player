#ifndef APP_UI_PLAYER_H
#define APP_UI_PLAYER_H

#include <stdint.h>

#include "wegui_4key_port.h"
#include "app_player.h"

/**
 * @brief   获取当前语言的播放错误提示
 * @param   [in] failure: 当前会话的失败详情
 * @retval  非 NULL  只读提示文本，下次调用前有效
 * @note    仅 UI 任务调用；返回指针可能引用共享缓冲，不得修改或释放。
 */
char *app_player_ui_error_text(const app_player_failure_t *failure);

/* 菜单控件数据源，只在 UI 任务访问；模式数组按 app_player_mode_t 索引。 */
extern uint8_t g_app_player_mode_selected[APP_PLAYER_MODE_COUNT];
extern uint8_t g_app_player_scope_selected[APP_PLAYER_SCOPE_COUNT];
extern uint8_t g_app_player_display_selected[];
extern uint8_t g_app_player_inline_selected;
extern char g_app_player_inline_label[20];
void app_player_ui_draw_scope_hint(void);
extern char g_app_player_random_label[];
extern int16_t g_app_player_lyric_offset;

extern int16_t g_app_player_timer_minutes;
extern char g_app_player_timer_text[12];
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

/** @brief 在「浏览音乐」中定位当前曲目，保留播放会话。 */
void app_player_ui_reveal_current_track(void);

/** @brief 音乐菜单显式停止播放并取消一次性定时，清理由音频任务完成。 */
void app_player_ui_stop(void);

typedef enum {
    APP_PLAYER_UI_STOP_ONLY = 1u,
    APP_PLAYER_UI_STOP_FOR_USB_READER,
    APP_PLAYER_UI_STOP_FOR_USB_AUDIO,
    APP_PLAYER_UI_STOP_FOR_REBOOT,
} app_player_ui_stop_action_t;

/** @brief 空闲时立即执行操作，否则等播放成功停止且提示关闭后执行。仅 UI 任务调用。 */
void app_player_ui_stop_then(app_player_ui_stop_action_t action);

/**
 * @brief   以只读弹窗显示累计听歌时长，不修改或保存统计
 * @param   无
 * @retval  无
 */
void app_player_ui_listening_time(void);

/** @brief 回到音乐列表时恢复播放设置的普通返回路径。 */
void app_player_ui_music_begin(void);
void app_player_ui_music_back(void);

/**
 * @brief   进入音乐设置时同步控件与播放器状态
 * @param   无
 * @retval  无
 */
void app_player_ui_settings_begin(void);
void app_player_ui_settings_loop(void);
void app_player_ui_sync_marker(uint8_t entering);
const uint8_t *app_player_ui_track_icon(const char *dir, const char *name);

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
 * @brief   选择四种画面之一，同行偏好独立保存
 * @param   无
 * @retval  无
 */
void app_player_ui_display_change(void);

/** @brief 切换歌名歌手同行，双显时只提示自动同行。 */
void app_player_ui_inline_change(void);

/**
 * @brief   将歌词偏移滑条值应用到播放器；正值为提前
 * @param   无
 * @retval  无
 */
void app_player_ui_lyric_offset_change(void);

/**
 * @brief   在 UI 任务处理异步播放器操作结果。
 * @param   无
 * @retval  无
 */
void app_player_ui_results_update(void);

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

/** 确认删除整个歌单。 */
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
 * @brief   处理播放页及长按中键打开的操作面板按键
 * @param   [in] key: 1=上、2=左、3=下、4=右、5=中键
 * @param   [in] event: 按键事件
 * @retval  无
 */
void app_player_ui_key(uint8_t key, Key_return_t event);

#endif /* APP_UI_PLAYER_H */
