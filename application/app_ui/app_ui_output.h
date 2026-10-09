/**
 * @file    app_ui_output.h
 * @brief   输出控制页面 —— 数据源与硬件回调
 *
 * 设计模式：
 *   - 页面为 WeGui 列表菜单：勾选项用 wCheckBox，数值项用 wSlider
 *   - UI 变量是唯一真值源，框架直接读写这些变量，回调负责同步到硬件
 *   - 设备句柄由回调按注册名从驱动注册表即时解析，菜单表只引用变量与回调，
 *     不感知具体硬件型号，也不需要初始化步骤
 *   - 灯珠亮度（PWM）为单寄存器写，改值即下发；RGB 的颜色与亮度
 *     改值只置脏，由 app_out_loop() 节流下发（一帧走阻塞式 DMA 发送）
 *
 * 使用示例：
 *   wegui_enter_menu(&m_output_ctrl);   // 菜单项已挂在主菜单链上，进入即用
 */

#ifndef APP_UI_OUTPUT_H
#define APP_UI_OUTPUT_H

#include <stdint.h>

/* ================================================================
 *  UI 数据源（框架直接读写的控件变量）
 * ================================================================ */

extern uint8_t g_app_out_led1;       /**< led1 开关：0=关 1=开     */
extern uint8_t g_app_out_relay;      /**< 继电器开关：0=关 1=开    */
extern int16_t g_app_out_lamp;       /**< 灯珠亮度：0~100（%）     */
extern int16_t g_app_out_rgb_r;      /**< RGB 红色分量：0~255      */
extern int16_t g_app_out_rgb_g;      /**< RGB 绿色分量：0~255      */
extern int16_t g_app_out_rgb_b;      /**< RGB 蓝色分量：0~255      */
extern int16_t g_app_out_rgb_bright; /**< RGB 整体亮度：0~100（%） */

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   列表页循环回调——RGB 调色节流下发
 * @param   无
 * @retval  无
 * @note    挂在输出控制页与 RGB 子页的 loop_fun 上
 */
void app_out_loop(void);

/**
 * @brief   LED1 勾选变化回调
 * @param   无
 * @retval  无
 */
void app_out_set_led1(void);

/**
 * @brief   继电器勾选变化回调
 * @param   无
 * @retval  无
 */
void app_out_set_relay(void);

/**
 * @brief   灯珠亮度滑条变化回调
 * @param   无
 * @retval  无
 */
void app_out_set_lamp(void);

/**
 * @brief   RGB 分量滑条变化回调（只置脏标志）
 * @param   无
 * @retval  无
 */
void app_out_set_rgb(void);

/**
 * @brief   立即下发 RGB 当前值
 * @param   无
 * @retval  无
 * @note    作为滑条的 End_tip_func，确认后即时生效，不等节流
 */
void app_out_apply_rgb(void);

#endif /* APP_UI_OUTPUT_H */
