#ifndef APP_UI_BREAKOUT_H
#define APP_UI_BREAKOUT_H

#include "wegui_4key_port.h"

void app_breakout_ui_begin(void);
void app_breakout_ui_loop(void);
void app_breakout_ui_quit(void);
uint8_t app_breakout_ui_refresh(uint8_t frames, uint16_t time_count);
void app_breakout_ui_key(uint8_t key, Key_return_t event);
int app_breakout_ui_reset_records(void);

#endif
