/**
 * @file    app_ui_2048.h
 * @brief   横屏 2048 页面与本地成绩接口
 */
#ifndef APP_UI_2048_H
#define APP_UI_2048_H

#include <stdint.h>

#include "wegui_4key_port.h"

/**
 * @brief   申请页面状态并开始新对局，不控制音频
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；内存不足由页面提示。
 */
void app_2048_ui_begin(void);

/**
 * @brief   进入分页的本地 Top 5
 * @param   无
 * @retval  无
 */
void app_2048_ui_scores_begin(void);

/**
 * @brief   在系统提示与熄屏期间暂停，恢复后等待手动继续
 * @param   无
 * @retval  无
 */
void app_2048_ui_loop(void);

/**
 * @brief   释放页面状态，中途放弃的对局不提交成绩
 * @param   无
 * @retval  无
 */
void app_2048_ui_quit(void);

/**
 * @brief   绘制棋盘、暂停或成绩页，不访问存储
 * @param   [in] frames: WeGui 动画帧数
 * @param   [in] time_count: 刷新间隔，单位毫秒
 * @return  非零表示画面更新，零表示无需刷新。
 */
uint8_t app_2048_ui_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   处理方向移动、中键暂停及长按操作菜单
 * @param   [in] key: 一上、二左、三下、四右、五中
 * @param   [in] event: 消抖后的按键事件
 * @retval  无
 * @note    终局及首次达到 2048 后保留棋盘，中键短按或长按打开对应菜单；菜单内长按返回棋盘。
 */
void app_2048_ui_key(uint8_t key, Key_return_t event);

/**
 * @brief   删除 2048 本地成绩，供确认页与恢复出厂调用
 * @param   无
 * @retval  ERR_OK 成功或记录不存在
 * @retval  其他 ERR_* 存储错误，保留内存中的原榜单
 * @note    仅 UI 任务调用；关闭持久化时只清空页面内成绩。
 */
int app_2048_ui_reset_scores(void);

#endif /* APP_UI_2048_H */
