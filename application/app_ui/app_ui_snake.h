/**
 * @file    app_ui_snake.h
 * @brief   贪吃蛇页面、按键和本地成绩接口
 *
 * 页面状态仅由 UI 任务使用，进入时申请、退出时释放；不控制音频播放。
 */
#ifndef APP_UI_SNAKE_H
#define APP_UI_SNAKE_H

#include <stdint.h>
#include "wegui_4key_port.h"

/**
 * @brief   进入新对局，读取成绩并开始倒计时；申请失败由页面提示
 * @param   无
 * @retval  无
 */
void app_snake_ui_begin(void);

/**
 * @brief   进入分页的本地 Top 5 页面；申请失败由页面提示
 * @param   无
 * @retval  无
 */
void app_snake_ui_scores_begin(void);

/**
 * @brief   按 OS 毫秒时间推进对局；弹窗和熄屏提示期间自动暂停
 * @param   无
 * @retval  无
 * @note    结束后保留终局棋盘，等待用户打开操作菜单。
 */
void app_snake_ui_loop(void);

/**
 * @brief   释放页面持有的堆内存；放弃中的对局不结算
 * @param   无
 * @retval  无
 */
void app_snake_ui_quit(void);

/**
 * @brief   绘制游戏或成绩页面，不访问存储
 * @param   [in] frames: WeGui 动画帧数
 * @param   [in] time_count: WeGui 刷新间隔（毫秒）
 * @return  非零表示画面已更新，零表示无需刷新。
 */
uint8_t app_snake_ui_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   解释当前页面的五键事件
 * @param   [in] key: 1 上、2 左、3 下、4 右、5 中
 * @param   [in] event: 消抖后的按键事件
 * @retval  无
 * @note    终局短按或长按中键打开结果菜单；菜单内长按返回终局。
 */
void app_snake_ui_key(uint8_t key, Key_return_t event);

/**
 * @brief   删除本地成绩，供确认清空和恢复出厂使用
 * @param   无
 * @retval  ERR_OK 成功或记录不存在；其他 ERR_* 为存储错误
 * @note    仅在 UI 任务调用；未编译持久化时只清空页面内成绩。
 */
int app_snake_ui_reset_scores(void);

#endif /* APP_UI_SNAKE_H */
