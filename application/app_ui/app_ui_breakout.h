#ifndef APP_UI_BREAKOUT_H
#define APP_UI_BREAKOUT_H

#include "wegui_4key_port.h"

#define APP_BREAKOUT_LEVELS 5u

/** @brief 开始上次进入的关卡，首次从第一关开始。 */
void app_breakout_ui_begin(void);
/** @brief 打开选关页，显示通关数和各关的最佳剩余命数。 */
void app_breakout_ui_levels_begin(void);
void app_breakout_ui_loop(void);
void app_breakout_ui_quit(void);
uint8_t app_breakout_ui_refresh(uint8_t frames, uint16_t time_count);
void app_breakout_ui_key(uint8_t key, Key_return_t event);
/** @brief 清除各关成绩和上次开始的关卡。 */
int app_breakout_ui_reset_records(void);
/** @brief 读取各关通关时的最佳剩余命数，未通关为 0。 */
int app_breakout_ui_read_records(uint32_t *best);

#endif
