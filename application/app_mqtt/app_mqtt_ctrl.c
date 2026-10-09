/**
 * @file    app_mqtt_ctrl.c
 * @brief   云接入的控制属性表实现 —— LED1 读/写回调与属性表本体
 */

#include "app_mqtt_ctrl.h"

#if APP_MQTT_EN

#include "common.h"
#include "error_code.h"
#include "dout_dev.h"

/* 读 LED1 状态 */
static int ctrl_get_led1(const void *arg, mqtt_val_t *out)
{
    dout_dev_t *dev = dout_dev_registry_find(APP_LED1_DEV_NAME);

    UNUSED(arg);

    if (dev == NULL)
        return ERR_NODEV;

    out->value.bool_val = (dout_dev_get_state(dev) > 0);
    return ERR_OK;
}

/* 写 LED1：下行 {"LED1":{"value":true}} 即点亮 */
static int ctrl_set_led1(const void *arg, const mqtt_val_t *in)
{
    dout_dev_t *dev = dout_dev_registry_find(APP_LED1_DEV_NAME);

    UNUSED(arg);

    if (dev == NULL)
        return ERR_NODEV;

    return in->value.bool_val ? dout_dev_on(dev) : dout_dev_off(dev);
}

/* 控制表：LED1 */
MQTT_PROP_TABLE_DEF(prop_ctrl, APP_MQTT_CTRL_PERIOD_MS,
    { .identifier = "LED1", .type = MQTT_DATA_TYPE_BOOL, .flags = MQTT_PROP_REPORT | MQTT_PROP_SETABLE, .get = ctrl_get_led1, .set = ctrl_set_led1 },
);

const mqtt_prop_table_t *app_mqtt_ctrl_table(void) { return &prop_ctrl; }

#endif /* APP_MQTT_EN */
