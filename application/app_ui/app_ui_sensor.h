/**
 * @file    app_ui_sensor.h
 * @brief   传感器页面 —— 只读显示的数据源与刷新回调
 *
 * 设计模式：
 *   - 每个测量值 / 状态是列表里的一个 wMessage 项，Value_string 指向本模块的显示缓冲
 *   - 设备由 sensor_dev_registry_find() 按注册名即时解析，数值取 sensor_svc 已缓存的
 *     最新采样结果，页面本身不触发采样、不访问总线
 *   - 显示字符串按 1s 节流刷新：与最快传感器周期一致，且格式化浮点开销大
 *
 * 使用示例：
 *   wegui_enter_menu(&m_sensor);   // 菜单项已挂在主菜单链上，进入即用
 */

#ifndef APP_UI_SENSOR_H
#define APP_UI_SENSOR_H

/* ================================================================
 *  显示缓冲（wMessage 的 Value_string / Tip_string 指向此处）
 * ================================================================ */

extern char g_app_sensor_env_temp[16];   /**< 温度："24.6 °C"     */
extern char g_app_sensor_env_humi[16];   /**< 湿度："47.2 %RH"    */
extern char g_app_sensor_env_stat[16];   /**< 温湿度状态文本       */
extern char g_app_sensor_light_volt[16]; /**< 光照电压："1.650 V" */
extern char g_app_sensor_light_stat[16]; /**< 光照状态文本         */
extern char g_app_sensor_wind_speed[16]; /**< 风速："3.2 m/s"     */
extern char g_app_sensor_wind_force[16]; /**< 风力等级："3 级"    */
extern char g_app_sensor_wind_stat[16];  /**< 风速状态文本         */

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   列表页循环回调——节流刷新各显示字符串
 * @param   无
 * @retval  无
 * @note    挂在传感器页及其三个子页的 loop_fun 上
 */
void app_sensor_loop(void);

#endif /* APP_UI_SENSOR_H */
