/**
 * @file    app_ui_system.h
 * @brief   系统设置回调与温度、电量、电压显示接口
 */

#ifndef APP_UI_SYSTEM_H
#define APP_UI_SYSTEM_H

#include <stdint.h>

/* ================================================================
 *  显示缓冲与只读消息入口
 * ================================================================ */

extern char g_app_sys_model[16];   /**< 产品型号    */
extern char g_app_sys_version[16]; /**< 固件版本     */
extern char g_app_sys_temp[8];     /**< 芯片温度（"42C"），未就绪时为 "--" */
extern char g_app_sys_battery[];  /**< 估算电量、外部供电或拔线后的估算状态 */
extern char g_app_sys_voltage[8];  /**< SYS 采样电压，单位 V，保留三位小数，不可用时为 "--" */

/**
 * @brief   显示当前电量或供电状态的只读消息
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；读取已有快照，不触发 ADC 采样。外供和不可用状态不显示百分比。
 */
void app_sys_show_battery(void);

/**
 * @brief   显示实际采样换算的 SYS 电压
 * @param   无
 * @retval  无
 * @note    仅 UI 任务调用；复用电源快照，未做电量估算的 IIR 滤波。
 *          外供时注明 SYS，不将该电压解释为电池端电压。
 */
void app_sys_show_voltage(void);

/* ================================================================
 *  控件数据源（复选框直接绑定）
 * ================================================================ */

extern uint8_t g_app_sys_lang;   /**< 持久化语言：0=English(en_US) / 1=中文(zh_CN) */
extern uint8_t g_app_sys_lang_selected[2]; /**< 互斥语言选项；下标为 APP_UI_LANGUAGE_* */
extern uint8_t g_app_sys_small_seconds;
extern uint8_t g_app_sys_home_key_icons;
extern uint8_t g_app_sys_menu_icons;

/* 两个时间点均为分钟，0 表示关闭对应阶段；暗屏亮度固定为 1。 */
extern int16_t g_app_sys_dim_minutes;
extern int16_t g_app_sys_off_minutes;

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   亮度滑条变化回调——写屏幕对比度（实时预览）
 * @param   无
 * @retval  无
 */
void app_sys_set_brightness(void);
extern int16_t g_app_brightness_percent;
void app_sys_display_begin(void);

/**
 * @brief   亮度滑条确认回调——保存亮度
 * @param   无
 * @retval  无
 */
void app_sys_save_brightness(void);

/**
 * @brief   暗屏时间滑条进入——记录旧值并设为确认更新
 */
void app_sys_dim_time_edit_begin(void);

/**
 * @brief   熄屏时间滑条进入——记录旧值并设为确认更新
 */
void app_sys_off_time_edit_begin(void);

/**
 * @brief   暗屏时间滑条确认——校验先后关系并保存
 */
void app_sys_save_dim_time(void);

/**
 * @brief   熄屏时间滑条确认——校验先后关系并保存
 */
void app_sys_save_off_time(void);

/**
 * @brief   屏幕帧率滑条确认回调——保存屏幕帧率
 * @param   无
 * @retval  无
 */
void app_sys_save_screen_fps(void);

/**
 * @brief   UI 帧率滑条确认回调——保存 UI 帧率
 * @param   无
 * @retval  无
 */
void app_sys_save_ui_fps(void);

/**
 * @brief   按持久化语言同步界面与两个互斥勾选；进入菜单、加载/恢复设置时调用
 * @param   无
 * @retval  无
 */
void app_sys_language_begin(void);

/**
 * @brief   选择中文；重复选择保持选中，仅语言改变时保存
 * @param   无
 * @retval  无
 */
void app_sys_select_language_zh(void);

/**
 * @brief   选择英文；重复选择保持选中，仅语言改变时保存
 * @param   无
 * @retval  无
 */
void app_sys_select_language_en(void);

/**
 * @brief   保存菜单循环开关，普通菜单与文件浏览立即读取新值
 * @param   无
 * @retval  无
 */
void app_sys_save_menu_loop(void);

/* 界面样式的复选框回调。 */
void app_sys_save_small_seconds(void);
void app_sys_save_home_key_icons(void);
void app_sys_save_menu_numbers(void);
void app_sys_save_menu_icons(void);

/**
 * @brief   切换性能显示，开启时提示窗口包含帧率与界面 CPU 占用
 * @param   无
 * @retval  无
 */
void app_sys_performance_change(void);

/** 物理串口调试开关。加载参数和出厂恢复只应用，菜单更改同时保存。 */
extern uint8_t g_app_sys_uart_debug;
int app_sys_uart_debug_apply(void);
void app_sys_uart_debug_change(void);

/** @brief 固件下载页右键显示升级步骤。 */
void app_sys_project_instructions(void);
char *app_sys_font_steps(void);
void app_sys_draw_font_page(void);

/** @brief 绘制当前项目资料详情页。 */
uint8_t app_sys_project_refresh(uint8_t frames, uint16_t time_count);

/** @brief 分三行显示完整的 96 位芯片 UID。 */
void app_sys_show_chip_id(void);

/**
 * @brief   恢复出厂确认回调——恢复默认设置和时钟、清除相关记录，成功后复位
 * @param   无
 * @retval  无
 */
void app_sys_factory_reset(void);

/** @brief 每次进入恢复出厂设置页时默认选中取消。 */
void app_sys_factory_reset_begin(void);
uint8_t app_sys_factory_reset_refresh(uint8_t frames, uint16_t time_count);

/**
 * @brief   重启——停止后保存听歌时长再软件复位；占用或保存失败时返回
 * @param   无
 * @retval  无
 */
void app_sys_reboot(void);
void app_sys_reboot_after_stop(void);

/**
 * @brief   按刷新周期更新温度、电量与电压显示文本
 * @param   [in] now_ms: 当前 OS tick，单位毫秒
 * @retval  无
 * @note    仅 UI 任务调用，内部限频；温度读取失败时保留原值，电量不可用时显示 "--"。
 */
void app_sys_status_tick(uint32_t now_ms);

#endif /* APP_UI_SYSTEM_H */
