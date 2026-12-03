/**
 * @file    app_ui_sokoban.h
 * @brief   推箱子对局、选关与进度管理接口
 */
#ifndef APP_UI_SOKOBAN_H
#define APP_UI_SOKOBAN_H

#include <stdint.h>

#include "wegui_4key_port.h"

#define APP_SOKOBAN_LEVELS 8u

/**
 * @brief   读取进度并开始上次选择的关卡，不控制音频
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；页面状态进入时申请，申请失败在页面提示。
 */
void app_sokoban_ui_begin(void);

/**
 * @brief   进入关卡选择页，显示各关最佳步数
 * @param   无
 * @retval  无
 */
void app_sokoban_ui_levels_begin(void);

/** @brief 读取各关的最佳步数，调用前清零输出数组。 */
int app_sokoban_ui_read_records(uint32_t *best);

/**
 * @brief   判定中键单击，在系统提示或屏幕遮挡时取消待处理按键
 * @param   无
 * @retval  无
 */
void app_sokoban_ui_loop(void);

/**
 * @brief   保存变化的选关位置并释放页面状态
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；中途退出不计通关，不保存局中棋盘。
 */
void app_sokoban_ui_quit(void);

/**
 * @brief   绘制棋盘、关卡或结果页，绘制期间不访问存储
 * @param   [in] frames: WeGui 动画帧数
 * @param   [in] time_count: 刷新间隔，单位毫秒
 * @return  非零表示画面更新，零表示无需刷新。
 */
uint8_t app_sokoban_ui_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   处理五键事件，对局中单击中键暂停，双击撤销一步
 * @param   [in] key: 一上、二左、三下、四右、五中
 * @param   [in] event: 消抖后的按键事件
 * @retval  无
 * @note    通关后保留棋盘，中键短按或长按打开结果菜单；菜单内长按返回棋盘。
 */
void app_sokoban_ui_key(uint8_t key, Key_return_t event);

/**
 * @brief   清空推箱子进度，供确认页与恢复出厂调用
 * @param   无
 * @retval  ERR_OK 成功或记录不存在
 * @retval  其他 ERR_* 存储错误，保留内存中的原进度
 * @note    仅 UI 任务调用；关闭持久化时只清空页面内记录。
 */
int app_sokoban_ui_reset_progress(void);

#endif /* APP_UI_SOKOBAN_H */
