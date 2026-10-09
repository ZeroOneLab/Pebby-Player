/**
 * @file    app_mqtt.h
 * @brief   云接入主流程 —— 装配、周期上报控制与下行应答
 *
 * 设计模式：装配 + 单任务编排 —— 连接、重连与收包由 MQTT 客户端内部任务负责，
 *   本模块只编排业务节拍（到期上报）与下行应答；
 *   属性表位于 app_mqtt_sensor / app_mqtt_ctrl，上报周期与计时由 mqtt_property 持有。
 *
 * 使用示例：
 *   app_settings_mqtt_init();          // 身份来自 KV
 *   app_mqtt_init();                   // 装配并启动（连接由客户端自愈）
 *   mqtt_prop_set_period(app_mqtt_sensor_table(), 30000);   // 改上报周期
 */

#ifndef APP_MQTT_H
#define APP_MQTT_H

#include <stdint.h>

#include "app_config.h"

#if APP_MQTT_EN

/**
 * @brief   装配并启动云接入（连接档 / 平台初始化 / 客户端 / 订阅 / 应用任务）
 * @param   无
 * @retval  ERR_OK          已启动
 * @retval  ERR_NOT_FOUND   网络设备未注册
 * @retval  ERR_FAIL        平台初始化或客户端初始化失败
 * @retval  ERR_NO_MEM      应用任务或客户端任务创建失败
 * @note    须在 app_net_init() 与 app_settings_mqtt_init() 之后调用；
 *          平台凭据在此算一次，之后只在会话断开时重算。
 */
int app_mqtt_init(void);

#endif /* APP_MQTT_EN */

#endif /* APP_MQTT_H */
