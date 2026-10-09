/**
 * @file    app_mqtt_sensor.h
 * @brief   云接入的传感器属性表 —— 只读遥测（温度 / 湿度）
 *
 * 可写执行器见 app_mqtt_ctrl.h；上报周期与计时由 mqtt_property 持有，
 * 组包、发布、下行应答由 app_mqtt.c 决定。
 */

#ifndef APP_MQTT_SENSOR_H
#define APP_MQTT_SENSOR_H

#include <stdint.h>

#include "app_config.h"

#if APP_MQTT_EN

#include "mqtt_property.h"

/**
 * @brief   取传感器属性表
 * @param   无
 * @retval  非 NULL  属性表指针（静态常驻）
 */
const mqtt_prop_table_t *app_mqtt_sensor_table(void);

#endif /* APP_MQTT_EN */

#endif /* APP_MQTT_SENSOR_H */
