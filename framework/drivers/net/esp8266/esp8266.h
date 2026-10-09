/**
 * @file    esp8266.h
 * @brief   ESP8266 WiFi 网络驱动（模组入网 + 原生 MQTT 能力）
 *
 * 语义：net_dev_init = 模组就绪 + 关联 AP，成功后即可连 MQTT；
 *      原生 MQTT 能力由 base.mqtt_ops 暴露（实现在 esp8266_mqtt.c，
 *      协议栈、TCP 连接与心跳都由模组固件承担）。
 *      模组侧关闭"上电自动关联"，入网与掉线恢复都由本驱动显式下发。
 */

#ifndef ESP8266_H
#define ESP8266_H

#include <stdint.h>
#include "net_dev.h"

/* ================================================================
 *  ESP8266 WiFi 设备结构体（继承 net_dev_base_t）
 * ================================================================ */

typedef struct {
    net_dev_base_t base;              /**< 基类（必须为第一个成员）     */
    uint8_t        uart_ch;           /**< 所在 UART 设备号            */
    uint8_t        at_ch;             /**< 占用的 AT 通道号   */
    char           ssid[33];          /**< WiFi AP SSID               */
    char           password[65];      /**< WiFi AP 密码               */
} esp8266_t;

/* ================================================================
 *  虚表实例导出
 *
 *  入网 ops（net_dev_ops_t）由本驱动实现；MQTT ops 见 esp8266_mqtt.h。
 * ================================================================ */

extern const net_dev_ops_t g_esp8266_net_dev_ops;      /**< 链路操作虚表 */

/* ================================================================
 *  公共 API
 * ================================================================ */

/**
 * @brief   创建 ESP8266 WiFi 模组网络设备实例
 * @param   [in] dev:       实例指针
 * @param   [in] name:      设备名称
 * @param   [in] uart_ch:   所在 UART 设备号（用于日志/直控）
 * @param   [in] at_ch:     占用的 EmbATlink AT 通道号
 * @param   [in] ssid:      WiFi SSID（可为 NULL）
 * @param   [in] password:  WiFi 密码（可为 NULL）
 * @param   [in] recv_buf:  AT 通道接收缓冲区（命令与响应）
 * @param   [in] recv_buf_size: AT 通道接收缓冲区大小
 * @param   [in] urc_buf:   AT 通道 URC 缓冲区（存放记录体，独立于接收缓冲）
 * @param   [in] urc_buf_size: URC 缓冲区大小
 * @retval  ERR_OK:   成功
 * @retval  ERR_PARAM: 参数无效或 AT 通道初始化失败
 * @retval  ERR_FULL:  设备注册表已满
 */
int esp8266_create(esp8266_t *dev, const char *name, uint8_t uart_ch,
                   uint8_t at_ch, const char *ssid, const char *password,
                   uint8_t *recv_buf, uint16_t recv_buf_size,
                   uint8_t *urc_buf, uint16_t urc_buf_size);

#endif
