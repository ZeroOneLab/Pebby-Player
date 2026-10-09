/**
 * @file    esp8266_mqtt.h
 * @brief   ESP8266 原生 MQTT 能力（ESP-AT 自带 MQTT 客户端，仅 link 0）
 *
 * 协议栈、TCP 连接与心跳由模组固件维护，主控只下 AT 指令；
 * 能力经 net_dev_base_t.mqtt_ops 暴露（见 net_dev.h 的 net_dev_mqtt_ops_t）。
 * 运行态由 esp8266_mqtt.c 私有持有，本头文件只暴露虚表。
 */

#ifndef ESP8266_MQTT_H
#define ESP8266_MQTT_H

#include <stdint.h>
#include "net_dev.h"

/** @brief 单条下行 URC 记录体缓冲大小 */
#define ESP8266_MQTT_RECV_BUF_SIZE  512u

/** @brief URC 记录下标 */
enum {
    ESP8266_URC_MQTT_RECV = 0,   /**< +MQTTSUBRECV: 下行消息到达 */
};

/** @brief 原生 MQTT 能力虚表（create 时挂到 base.mqtt_ops） */
extern const net_dev_mqtt_ops_t g_esp8266_mqtt_ops;

#endif /* ESP8266_MQTT_H */
