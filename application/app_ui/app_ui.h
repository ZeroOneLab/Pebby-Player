/**
 * @file    app_ui.h
 * @brief   UI 任务入口与共用电源绘制接口
 */

#ifndef APP_UI_H
#define APP_UI_H

#include <stdint.h>

#include "app_power.h"

#define APP_UI_POWER_X  112  /**< 右上角电源图标 x */
#define APP_UI_POWER_Y  2    /**< 右上角电源图标 y */
#define APP_UI_GAME_BYTES 224u /**< 共享游戏状态容量（字节） */

/**
 * @brief   借用共享游戏状态区
 * @param   [in] bytes: 状态大小（字节），范围为 1~APP_UI_GAME_BYTES
 * @retval  非 NULL  8 字节对齐的静态区，归还前独占使用
 * @retval  NULL     大小无效或状态区已被借用
 * @note    仅 UI 任务调用；不清零内容，不得交给堆分配器释放。
 */
void *app_ui_game_acquire(uint32_t bytes);

/**
 * @brief   归还共享游戏状态区
 * @param   [in] state: 借用时返回的指针，NULL 或其他指针不作处理
 * @retval  无
 * @note    仅 UI 任务调用；归还后不得继续访问原状态。
 */
void app_ui_game_release(void *state);

/**
 * @brief   创建 UI 任务，LCD 与设置在任务内初始化
 * @param   无
 * @retval  ERR_OK     任务已创建
 * @retval  ERR_NO_MEM 任务创建失败
 */
int app_ui_init(void);

/**
 * @brief   绘制右上角电源状态（电池 / EXT / 问号）
 * @param   [in] x:       电池位图左上角 x
 * @param   [in] y:       电池位图左上角 y（与 12px 文本垂直居中时取 2）
 * @param   [in] status:  有效电源快照，NULL 表示查询失败或未知
 * @retval  无
 * @note    电池电量为 0~100，0% 不填充；外供仅显示 EXT，不使用 percent。
 *          电池位图为 16×8，EXT 文本按 6×12 字体对齐到页面文本基线。
 */
void app_ui_draw_power(int16_t x, int16_t y, const app_power_status_t *status);

#endif /* APP_UI_H */
