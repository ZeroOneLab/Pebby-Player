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
