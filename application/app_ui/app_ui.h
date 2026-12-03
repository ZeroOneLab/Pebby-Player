/**
 * @file    app_ui.h
 * @brief   UI 任务入口、游戏记录页与共用绘制接口
 */

#ifndef APP_UI_H
#define APP_UI_H

#include <stdint.h>

#include "app_power.h"
#include "audio_eq.h"

#define APP_UI_POWER_X  112  /**< 右上角电源图标 x */
#define APP_UI_POWER_Y  2    /**< 右上角电源图标 y */
#define APP_UI_GAME_BYTES 224u /**< 共享游戏状态容量（字节） */
#define APP_UI_GAME_TOP_COUNT 5u /**< 计分游戏的榜单条目数 */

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

/** @brief 管理只读游戏榜单并处理独立的清除确认。 */
void app_ui_game_records_begin(void);
void app_ui_game_records_quit(void);
uint8_t app_ui_game_records_refresh(uint8_t frames, uint16_t time_count);
void app_ui_game_clear_records(void);

/** @brief 进入或绘制共用的只读说明页。 */
void app_ui_help_begin(void);
uint8_t app_ui_help_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   创建 UI 任务，LCD 与设置在任务内初始化
 * @param   无
 * @retval  ERR_OK     任务已创建
 * @retval  ERR_NO_MEM 任务创建失败
 */
int app_ui_init(void);

/* 音乐和 USB 菜单共用的音频滑条。 */
extern int16_t g_app_ui_audio_volume;
extern int16_t g_app_ui_audio_stereo;
extern int16_t g_app_ui_audio_eq[AUDIO_EQ_BANDS];
extern uint8_t g_app_ui_audio_mono;
extern uint8_t g_app_ui_audio_swap;
void app_ui_audio_volume_sync(void);
void app_ui_audio_volume_change(void);
void app_ui_audio_volume_save(void);
void app_ui_audio_stereo_begin(void);
void app_ui_audio_stereo_save(void);
void app_ui_audio_mono_change(void);
void app_ui_audio_swap_change(void);
void app_ui_audio_eq_begin(void);
void app_ui_audio_eq_edit_begin(void);
void app_ui_audio_eq_save(void);

/**
 * @brief   绘制右上角电源状态（电池 / USB / 问号）
 * @param   [in] x:       电池位图左上角 x
 * @param   [in] y:       电池位图左上角 y（与 12px 文本垂直居中时取 2）
 * @param   [in] status:  有效电源快照，NULL 表示查询失败或未知
 * @retval  无
 * @note    电池电量为 0~100，0% 不填充；外供显示 USB。
 *          电池位图为 16×8，USB 文本按 6×12 字体对齐到页面文本基线。
 */
void app_ui_draw_power(int16_t x, int16_t y, const app_power_status_t *status);

/** @brief 绘制电池外框，内部用电量、外供闪电或未知标记表示状态。 */
void app_ui_draw_battery(int16_t x, int16_t y, const app_power_status_t *status);

/** @brief 拔线后保持外供显示，直到有新的电池百分比。 */
static inline uint8_t app_ui_power_shows_external(const app_power_status_t *status)
{
    return status && (status->supply == APP_POWER_SUPPLY_EXTERNAL || status->rechecking);
}

/** @brief 在页面选项列表顶部绘制左右键提示和分隔线。 */
void app_ui_draw_options_hint(void);

/** @brief 绘制左右对齐、中央独立居中的一行文字。 */
void app_ui_draw_text_row(int16_t y, char *left, char *center, char *right);

/** @brief 绘制 13px 表头下的一行选项，右侧保留滚动条空间。 */
void app_ui_draw_option_row(uint8_t row, char *label, char *value, uint8_t selected);

/** @brief 在棋盘上绘制横向焦点的暂停面板。 */
void app_ui_draw_game_panel(char *title, char *const *choices, uint8_t count, uint8_t focus);

/** @brief 按文字的实际像素宽度水平居中。 */
void app_ui_draw_centered_text(int16_t y, char *text);

/** @brief 在 13px 表头下的列表右侧显示当前可视范围。 */
void app_ui_draw_list_scrollbar(uint32_t top, uint32_t count, uint8_t visible_rows);

#endif /* APP_UI_H */
