/**
 * @file    app_mqtt_sensor.c
 * @brief   云接入的传感器属性表实现 —— 环境采样回调与属性表本体
 */

#include "app_mqtt_sensor.h"

#if APP_MQTT_EN

#include "common.h"
#include "error_code.h"
#include "app_config.h"
#include "sensor_svc.h"
#include "sensor_dev.h"

/* 读环境温度 */
static int sensor_get_temp(const void *arg, mqtt_val_t *out)
{
    sensor_dev_base_t *dev = sensor_dev_registry_find(APP_ENV0_DEV_NAME);
    float              v;

    UNUSED(arg);

    if (dev == NULL ||
        sensor_svc_get_channel(dev, SENSOR_DEV_CHAN_TEMP, &v) != ERR_OK)
        return ERR_FAIL;

    out->value.f32_val = v;
    return ERR_OK;
}

/* 读环境湿度 */
static int sensor_get_humi(const void *arg, mqtt_val_t *out)
{
    sensor_dev_base_t *dev = sensor_dev_registry_find(APP_ENV0_DEV_NAME);
    float              v;

    UNUSED(arg);

    if (dev == NULL ||
        sensor_svc_get_channel(dev, SENSOR_DEV_CHAN_HUM, &v) != ERR_OK)
        return ERR_FAIL;

    out->value.f32_val = v;
    return ERR_OK;
}

/* 传感器表：温湿度一组 */
MQTT_PROP_TABLE_DEF(prop_sensor, APP_MQTT_SENSOR_PERIOD_MS,
    { .identifier = "CurrentTemperature", .type = MQTT_DATA_TYPE_F32, .dec = 1, .flags = MQTT_PROP_REPORT, .get = sensor_get_temp },
    { .identifier = "CurrentHumidity", .type = MQTT_DATA_TYPE_F32, .dec = 1, .flags = MQTT_PROP_REPORT, .get = sensor_get_humi },
);

const mqtt_prop_table_t *app_mqtt_sensor_table(void) { return &prop_sensor; }

#endif /* APP_MQTT_EN */
