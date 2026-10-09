/**
 * @file    onenet_mqtt.h
 * @brief   OneNET 物模型 MQTT 适配 —— mqtt_cloud_ops_t 的实现
 *
 * 使用示例：
 *   mqtt_conn_cfg_t conn;
 *   snprintf(conn.client_id, sizeof(conn.client_id), "%s", client);
 *   snprintf(conn.username,  sizeof(conn.username),  "%s", username);
 *   snprintf(conn.secret,    sizeof(conn.secret),    "%s", device_secret);
 *   conn.credential_valid_s = 365u * 24u * 3600u;
 *   mqtt_cloud_init(&mqtt_cloud_onenet, &conn);    // 填 broker / 主题 / password
 *
 * OneNET 规则（本平台私有知识，框架一概不知）：
 *   client_id = 设备名，username = 产品 ID（均由应用填）
 *   password  = Token(version=2018-10-31&res=products/{pid}/devices/{dev}
 *               &et=..&method=sha1&sign=..)，由设备密钥 HMAC-SHA1 计算
 *   主题      = $sys/{pid}/{dev}/thing/property/{post,set,post/reply,set_reply}
 *   报文      = {"id":"N","version":"1.0","params":{...}}；应答 {"id":"N","code":C,"msg":"M"}
 */

#ifndef ONENET_MQTT_H
#define ONENET_MQTT_H

#include "mqtt_cloud.h"

/** @brief 平台实例 */
extern const mqtt_cloud_t mqtt_cloud_onenet;

#endif /* ONENET_MQTT_H */
