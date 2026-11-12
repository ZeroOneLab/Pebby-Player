/**
 * @file    app_ui_tetris.h
 * @brief   可选竖握方向的俄罗斯方块页面、输入与本地成绩
 *
 * 仅由 UI 任务使用；页面按需申请状态，游戏临时接管前景绘制，退出时恢复。
 * 使用现有显存和片内字模，不控制音频或改变全局屏幕方向。
 */
#ifndef APP_UI_TETRIS_H
#define APP_UI_TETRIS_H

#include <stdint.h>
#include "wegui_4key_port.h"

/** 方向按竖握后屏幕相对按键的位置命名；默认屏幕在左、按键在右。 */
typedef enum {
    APP_TETRIS_SCREEN_LEFT = 0,  /**< 设备逆时针旋转 90° */
    APP_TETRIS_SCREEN_RIGHT,     /**< 设备顺时针旋转 90° */
} app_tetris_direction_t;

/** UI 参数表的持久化绑定值，供游戏显示和输入读取；取方向枚举，仅 UI 任务读写。 */
extern uint8_t g_app_tetris_direction;
/** 菜单复选框的数据源，按方向枚举索引；由方向回调同步，不能用作方向值。 */
extern uint8_t g_app_tetris_direction_selected[2];

/**
 * @brief   同步方向菜单勾选，供参数加载、恢复默认和进入菜单时调用
 * @param   无
 * @retval  无
 */
void app_tetris_ui_direction_begin(void);

/**
 * @brief   选择屏幕在左，保存失败时恢复原方向并提示
 * @param   无
 * @retval  无
 */
void app_tetris_ui_select_left(void);

/**
 * @brief   选择屏幕在右，保存失败时恢复原方向并提示
 * @param   无
 * @retval  无
 */
void app_tetris_ui_select_right(void);

/**
 * @brief   进入新对局并开始三秒倒计时，申请失败由页面提示
 * @param   无
 * @retval  无
 * @note    同一页面实例按 begin/loop/refresh/quit 使用；申请失败后离开仍须调用 quit。
 */
void app_tetris_ui_begin(void);

/**
 * @brief   进入横屏 Top 5 页面，上下翻页，申请失败由页面提示
 * @param   无
 * @retval  无
 * @note    与对局互斥进入，离开时调用 app_tetris_ui_quit；不接管系统前景回调。
 */
void app_tetris_ui_scores_begin(void);

/**
 * @brief   按 OS 毫秒时间推进下落、按住连移和落地锁定
 * @param   无
 * @retval  无
 */
void app_tetris_ui_loop(void);

/**
 * @brief   恢复前景回调并释放状态，中途离开不结算
 * @param   无
 * @retval  无
 */
void app_tetris_ui_quit(void);

/**
 * @brief   绘制到现有显存，不读取文件或保存成绩
 * @param   [in] frames: WeGui 动画帧数
 * @param   [in] time_count: WeGui 刷新间隔（毫秒）
 * @return  非零表示需要提交画面，零表示无需更新。
 */
uint8_t app_tetris_ui_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   对局按所选竖握方向映射五键，榜单保持原横屏键位
 * @param   [in] key: 原设备编号，1 上、2 左、3 下、4 右、5 中
 * @param   [in] event: 消抖后的按键事件
 * @retval  无
 * @note    终局短按或长按中键打开结果菜单；菜单内长按返回竖屏终局。
 */
void app_tetris_ui_key(uint8_t key, Key_return_t event);

/**
 * @brief   删除本地成绩，供确认清空和恢复出厂使用
 * @param   无
 * @retval  ERR_OK 成功或记录不存在
 * @retval  ERR_NOT_READY 持久化存储不可用
 * @return  其他底层存储错误原样返回，失败时保留原内存榜单。
 * @note    关闭参数存储时仅清空当前内存榜单；不改变游戏方向设置。
 */
int app_tetris_ui_reset_scores(void);

#endif /* APP_UI_TETRIS_H */
