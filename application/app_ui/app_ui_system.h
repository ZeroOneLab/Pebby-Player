/**
 * @file    app_ui_system.h
 * @brief   系统设置页面 —— 显示设置 / 语言 / 关于设备 / 恢复出厂 / 重启
 *
 * 设计模式：
 *   - 显示类设置项直接绑定框架 wegui.setting 字段（滑条 / 勾选框），改动即时生效；
 *     亮度在变化回调里写屏幕，语言在勾选回调里同步 wegui.setting.language
 *   - 滑条在"确定"退出时保存（End_tip_func），语言勾选切换即保存
 *   - "关于设备"的型号 / 版本由编译期常量确定
 *   - 恢复出厂：恢复 UI / 播放设置、清零听歌时长，全部成功后复位
 *
 * 使用示例：
 *   wegui_enter_menu(&m_system);   // 菜单项已挂在主菜单链上，进入即用
 */

#ifndef APP_UI_SYSTEM_H
#define APP_UI_SYSTEM_H

#include <stdint.h>

/* ================================================================
 *  显示缓冲（wMessage 的 Value_string / Tip_string 指向此处）
 * ================================================================ */

extern char g_app_sys_model[16];   /**< 产品型号    */
extern char g_app_sys_version[16]; /**< 固件版本     */
extern char g_app_sys_temp[8];     /**< 芯片温度（"42C"），未就绪时为 "--" */

/* ================================================================
 *  控件数据源（复选框直接绑定）
 * ================================================================ */

extern uint8_t g_app_sys_lang;   /**< 语言勾选：0=English(en_US) / 1=中文(zh_CN) */

/* 熄屏设置：两个时间点为分钟，0 表示该阶段关闭；亮度为 1~255 对比度目标。 */
extern int16_t g_app_sys_dim_minutes;
extern int16_t g_app_sys_off_minutes;
extern int16_t g_app_sys_dim_brightness;

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   亮度滑条变化回调——写屏幕对比度（实时预览）
 * @param   无
 * @retval  无
 */
void app_sys_set_brightness(void);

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
 * @brief   暗屏亮度滑条确认——保存
 */
void app_sys_save_dim_brightness(void);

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
 * @brief   语言勾选变化回调——中/英切换并保存（勾选=中文，取消=English）
 * @param   无
 * @retval  无
 */
void app_sys_set_lang(void);

/**
 * @brief   恢复出厂确认回调——恢复 UI/播放器设置及统计，成功后复位
 * @param   无
 * @retval  无
 */
void app_sys_factory_reset(void);

/**
 * @brief   重启——停止后保存听歌时长再软件复位；占用或保存失败时返回
 * @param   无
 * @retval  无
 */
void app_sys_reboot(void);

/**
 * @brief   系统页状态刷新——按固定周期更新芯片温度字符串
 * @param   [in] now_ms: 当前 OS 毫秒 tick
 * @retval  无
 * @note    内部限频，可由 UI 任务每帧调用；传感器未就绪时保留原显示。
 */
void app_sys_status_tick(uint32_t now_ms);

#endif /* APP_UI_SYSTEM_H */
