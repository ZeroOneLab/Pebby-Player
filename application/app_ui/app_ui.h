#ifndef APP_UI_H
#define APP_UI_H

#include <stdint.h>

#define APP_UI_POWER_X  112  /**< 右上角电源图标 x */
#define APP_UI_POWER_Y  2    /**< 右上角电源图标 y */

/**
 * @brief   初始化 UI
 * @param   无
 * @retval  无
 */
void app_ui_init(void);

/**
 * @brief   绘制右上角电源状态（电池 / EXT / 问号）
 * @param   [in] x:       电池位图左上角 x
 * @param   [in] y:       电池位图左上角 y（与 12px 文本垂直居中时取 2）
 * @param   [in] percent: 电量 1~100；101=外部供电；0=未知/欠压
 * @note    电池位图为 16×8，填充和问号按同一 y 偏移绘制；
 *          EXT 文本仍按 6×12 字体对齐到调用页面的文本基线。
 */
void app_ui_draw_power(int16_t x, int16_t y, uint8_t percent);

#endif /* APP_UI_H */
