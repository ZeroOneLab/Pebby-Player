#ifndef APP_MAIN_H
#define APP_MAIN_H

#include <stdint.h>
#include "app_config.h"

/**
 * @brief   创建应用主任务并启动 RTOS 调度器（通常不返回）
 * @param   无
 * @retval  无
 */
void app_main(void);

#if APP_UI_EN && APP_PLAYER_EN
typedef enum {
    APP_PLAYER_STARTUP_OK,
    APP_PLAYER_STARTUP_AUDIO_FAILED,
    APP_PLAYER_STARTUP_FAILED,
} app_player_startup_status_t;

/** 启动阶段记录的播放链路初始化结果，在创建 UI 任务前确定。 */
app_player_startup_status_t app_player_startup_status(void);
#endif

#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
/** 在播放器和卷空闲时进入一段 Stop，RTC 分段返回后保持音频待机。 */
int app_system_idle_stop(uint16_t max_ms, uint8_t *key_wake);
/** 退出整机休眠时恢复静音待播，失败可重试。 */
int app_system_idle_resume(void);
#endif

#endif
