/**
 * @file    app_mqtt_ctrl.h
 * @brief   云接入的控制属性表 —— 可写执行器
 *
 * 只读遥测见 app_mqtt_sensor.h；组包、发布、下行应答由 app_mqtt.c 决定。
 *
 * 使用示例：
 *   mqtt_cloud_handle_downlink(APP_CLOUD, app_mqtt_ctrl_table(), json, len, &id);
 */

#ifndef APP_MQTT_CTRL_H
#define APP_MQTT_CTRL_H

#include <stdint.h>

#include "app_config.h"

#if APP_MQTT_EN

#include "mqtt_property.h"

/**
 * @brief   取执行器属性表
 * @param   无
 * @retval  非 NULL  属性表指针（静态常驻）
 */
const mqtt_prop_table_t *app_mqtt_ctrl_table(void);

#endif /* APP_MQTT_EN */

#endif /* APP_MQTT_CTRL_H */
