/**
 * @file    app_ui.c
 * @brief   UI 任务
 */

#include "app_config.h"

#include "app_ui.h"

#include "os_svc.h"

#include "lcd_driver.h"
#include "lcd_wegui_driver.h"

#include "app_ui_menu.h"
#include "app_ui_clock.h"

#include "app_settings_ui.h"

/* ================================================================
 *  UI 任务
 * ================================================================ */

static void ui_app_task(void *arg)
{
    uint32_t prev_ms;

    (void)arg;

    lcd_driver_init();
    lcd_wegui_init();

    /* 加载 UI 组持久化参数（亮度 / 帧率 / 语言）：无记录则用默认值，并立即生效 */
    app_settings_ui_init();

    wegui_enter_menu(&m_clock_show);

    prev_ms = os_svc_get_tick_ms();

    while (1) {
        for(uint8_t i = 0; i < 10; i++)
            wegui_1ms_stick();

        wegui_loop_func();
        
        os_svc_task_delay_until(&prev_ms, 10);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化 UI：创建 UI 任务（LCD/WeGUI 初始化在任务内完成） */
void app_ui_init(void)
{
    os_svc_task_create("app_ui", ui_app_task, NULL, 256, OS_PRIO_NORMAL);
}

void app_ui_program_key(uint8_t key, Key_return_t ev)
{
    if(wegui.menu == &m_clock_show)
        app_clock_user_key(key, ev);
}
