/**
 * @file    app_settings_mqtt.h
 * @brief   MQTT 身份参数组 —— 客户端 ID / 用户名 / 设备密钥持久化（shell 配置，重启生效）
 *
 * 本组参数绑定 MQTT 云接入使用的连接身份：
 *   - 默认值来自 app_config.h 的 APP_MQTT_CLIENT / APP_MQTT_USERNAME / APP_MQTT_SECRET
 *   - shell `mqtt set <client> <username> <secret>` 修改后持久化（KV），下次启动生效
 *   - 存储键：mqtt.client / mqtt.username / mqtt.secret
 */

#ifndef APP_SETTINGS_MQTT_H
#define APP_SETTINGS_MQTT_H

#include <stdint.h>

#include "app_config.h"

#if APP_MQTT_EN

/**
 * @brief   注册并加载 MQTT 身份参数组（默认值或存储值）
 * @param   无
 * @retval  无
 */
void app_settings_mqtt_init(void);

/**
 * @brief   获取当前 MQTT 客户端 ID（设备名）
 * @param   无
 * @retval  客户端 ID 字符串（生命周期覆盖整个运行期）
 */
const char *app_settings_mqtt_client(void);

/**
 * @brief   获取当前 MQTT 用户名
 * @param   无
 * @retval  用户名字符串（生命周期覆盖整个运行期）
 */
const char *app_settings_mqtt_username(void);

/**
 * @brief   获取当前设备密钥
 * @param   无
 * @retval  设备密钥字符串（生命周期覆盖整个运行期）
 */
const char *app_settings_mqtt_secret(void);

/**
 * @brief   写入并持久化 MQTT 连接身份
 * @param   [in] client:   MQTT 客户端 ID / 设备名（长度 < 64）
 * @param   [in] username: MQTT 用户名（长度 < 32）
 * @param   [in] secret:   设备密钥（长度 < 128）
 * @retval  ERR_OK     保存成功（下次启动生效）
 * @retval  ERR_PARAM  任一参数为空
 * @retval  ERR_RANGE  任一项超长
 * @retval  其他       settings_svc_save 错误
 */
int app_settings_mqtt_set(const char *client, const char *username,
                          const char *secret);

#endif /* APP_MQTT_EN */

#endif /* APP_SETTINGS_MQTT_H */
