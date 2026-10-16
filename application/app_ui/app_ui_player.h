#ifndef APP_UI_PLAYER_H
#define APP_UI_PLAYER_H

#include <stdint.h>

#include "wegui_4key_port.h"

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
 * @brief   请求停止并清理播放页面
 * @param   无
 * @retval  无
 */
void app_player_ui_play_quit(void);

/**
 * @brief   绘制播放页面
 * @param   [in] frames: UI 帧计数
 * @param   [in] time_count: 页面计时
 * @retval  1 已绘制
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
