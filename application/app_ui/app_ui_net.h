/**
 * @file    app_ui_net.h
 * @brief   网络页面 —— 连接状态 / 账号信息 只读显示的数据源与刷新回调
 *
 * 设计模式：
 *   - 每个显示项是列表里的一个 wMessage，Value_string 指向本模块的显示缓冲
 *   - 数值来自 net_svc 的只读快照（链路状态 / 异常分层 / 本机 IP）与本地配置
 *     （SSID / 密码），页面只把状态翻译成文案，不与模组做任何交互
 *   - 显示字符串按 1s 节流刷新
 *
 * 使用示例：
 *   wegui_enter_menu(&m_net);   // 菜单项已挂在主菜单链上，进入即用
 */

#ifndef APP_UI_NET_H
#define APP_UI_NET_H

/* ================================================================
 *  显示缓冲（wMessage 的 Value_string / Tip_string 指向此处）
 * ================================================================ */

extern char g_app_net_mod_stat[16];  /**< 模组状态："正常" / "异常" / "未就绪"   */
extern char g_app_net_wifi_stat[16]; /**< WiFi 状态："已连接" / "未连接" / "未就绪" */
extern char g_app_net_ip[16];        /**< 本机 IP："192.168.1.100" / "--"      */
extern char g_app_net_ssid[33];      /**< WiFi SSID（只读）                    */
extern char g_app_net_pwd[65];       /**< WiFi 密码（只读）                    */

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   列表页循环回调——节流刷新各显示字符串
 * @param   无
 * @retval  无
 * @note    挂在连接状态页与账号信息页的 loop_fun 上
 */
void app_net_loop(void);

#endif /* APP_UI_NET_H */
