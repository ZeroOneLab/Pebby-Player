/**
 * @file    app_ui_screen.h
 * @brief   屏幕空闲策略、熄屏预提示、按键与事件唤醒接口
 *
 * 只在 UI 任务调用。时间基准为 OS 毫秒 tick，不依赖页面刷新或播放内容。
 */

#ifndef APP_UI_SCREEN_H
#define APP_UI_SCREEN_H

#include <stdint.h>

/** @brief 格式化当前弹窗文本；仅 UI 任务调用，下次格式化前有效。 */
char *app_ui_screen_message_text(const char *format, ...);

extern uint8_t g_app_screen_wake_low;       /**< 固定 20% 低电提醒开关 */
extern uint8_t g_app_screen_wake_external;  /**< 外部供电接入亮屏 */
extern uint8_t g_app_screen_wake_player;    /**< 最终播放失败亮屏 */
extern uint8_t g_app_screen_wake_sd;        /**< SD 卡插拔亮屏 */
extern uint8_t g_app_screen_manual_guard;   /**< 手动熄屏后长按中键唤醒 */

/**
 * @brief   保存低电提醒开关
 * @param   无
 * @retval  无
 */
void app_ui_screen_save_wake_low(void);

/**
 * @brief   保存外部供电亮屏开关
 * @param   无
 * @retval  无
 */
void app_ui_screen_save_wake_external(void);

/**
 * @brief   保存播放失败亮屏开关
 * @param   无
 * @retval  无
 */
void app_ui_screen_save_wake_player(void);

/**
 * @brief   保存 SD 卡插拔亮屏开关
 * @param   无
 * @retval  无
 */
void app_ui_screen_save_wake_sd(void);
void app_ui_screen_save_manual_guard(void);

/**
 * @brief   处理事件唤醒与提醒
 * @param   [in] now_ms: 当前 OS 毫秒 tick
 * @retval  无
 * @note    UI 循环处理本轮按键和页面后调用；不模拟按键，不改变业务状态。
 */
void app_ui_screen_events_poll(uint32_t now_ms);

typedef enum {
    APP_UI_SD_ABSENT,
    APP_UI_SD_READY,
    APP_UI_SD_UNAVAILABLE,
} app_ui_sd_status_t;

/* 读取 UI 事件轮询缓存的 SD 状态，仅在 UI 任务调用。 */
app_ui_sd_status_t app_ui_screen_sd_status(void);

/* 倒计时到点时亮屏并排队显示提示。 */
void app_ui_screen_notify_countdown(uint32_t now_ms);
void app_ui_screen_notify_alarm(uint32_t now_ms);

extern int16_t g_app_screen_sleep_minutes;
extern uint8_t g_app_screen_timer_sleep;
void app_ui_screen_edit_sleep(void);
void app_ui_screen_save_sleep(void);
void app_ui_screen_save_timer_sleep(void);
void app_ui_screen_idle(void);

/* 主机弹出读卡器后排队提示，等待亮屏且消息区域空闲。 */
void app_ui_screen_notify_usb_ejected(uint8_t resume_failed);

/**
 * @brief   初始化空闲计时，注册按键门禁和预提示绘制回调
 * @param   无
 * @retval  无
 * @note    在 UI 设置加载完成、WeGui 初始化之后调用；后续计时由按键门禁推进。
 */
void app_ui_screen_init(void);

/**
 * @brief   立即熄屏，保留用户亮度和空闲时间设置
 * @param   无
 * @retval  无
 * @note    跳过预提示；触发按键全部松开后，下次按键只唤醒，不传给当前页面。
 */
void app_ui_screen_off_now(void);

/* 屏幕照明页面：临时使用全屏白色和最高对比度。 */
void app_ui_screen_light_begin(void);
void app_ui_screen_light_loop(void);
void app_ui_screen_light_quit(void);
uint8_t app_ui_screen_light_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   按最近一次按键或事件唤醒时间推进降亮、预提示和熄屏状态
 * @param   [in] now_ms: 当前 OS tick，单位毫秒
 * @retval  无
 * @note    不采集按键；输入门禁须先更新本轮按键活动再调用，避免临界点误熄屏。
 *          预提示不重置空闲起点；按键与启用的事件可唤醒熄屏。
 */
void app_ui_screen_tick(uint32_t now_ms);

/**
 * @brief   查询显示是否开启
 * @param   无
 * @retval  非零  亮屏、暗屏或熄屏预提示
 * @retval  零    已熄屏
 * @note    只查询状态，不唤醒屏幕或重置空闲计时。
 */
uint8_t app_ui_screen_is_on(void);

/** @brief UI 页面轮询持续按键前检查，排除唤醒首帧及随后等待松键的帧。 */
uint8_t app_ui_screen_can_poll_keys(void);

/* 取出并清除一次熄屏后的亮屏事件，仅在 UI 任务调用。 */
uint8_t app_ui_screen_take_wake(void);

/**
 * @brief   查询是否需要暂停页面交互
 * @param   无
 * @retval  非零  熄屏预提示中或已熄屏
 * @retval  零    页面可继续交互
 */
uint8_t app_ui_screen_is_obscured(void);

#endif /* APP_UI_SCREEN_H */
