/**
 * @file    app_settings_net.h
 * @brief   网络参数组 —— WiFi 凭据持久化（shell 配置，重启生效）
 *
 * 本组参数绑定网络设备实例使用的 SSID/密码缓冲区：
 *   - 默认值来自 app_config.h 的 APP_NET0_WIFI_SSID / APP_NET0_WIFI_PASSWORD
 *   - shell `wifi set` 修改后调用 set_wifi 持久化（KV），下次启动加载生效
 *   - 存储键：net.ssid / net.pwd
 */

#ifndef APP_SETTINGS_NET_H
#define APP_SETTINGS_NET_H

/**
 * @brief   注册并加载网络参数组（默认值或存储值）
 * @param   无
 * @retval  无
 * @note    需在 flash 设备就绪后、网络设备创建之前调用；存储未就绪时降级为默认值
 */
void app_settings_net_init(void);

/**
 * @brief   获取当前 WiFi SSID（默认值或存储值）
 * @param   无
 * @retval  SSID 字符串（生命周期覆盖整个运行期）
 */
const char *app_settings_net_ssid(void);

/**
 * @brief   获取当前 WiFi 密码（默认值或存储值）
 * @param   无
 * @retval  密码字符串（生命周期覆盖整个运行期）
 */
const char *app_settings_net_pwd(void);

/**
 * @brief   写入并持久化 WiFi 凭据
 * @param   [in] ssid: SSID（长度 < 33）
 * @param   [in] pwd:  密码（长度 < 65）
 * @retval  ERR_OK     保存成功（下次启动生效）
 * @retval  ERR_PARAM  参数为空
 * @retval  ERR_RANGE  SSID 或密码超长
 * @retval  其他       settings_svc_save 错误
 */
int app_settings_net_set_wifi(const char *ssid, const char *pwd);

#endif /* APP_SETTINGS_NET_H */
