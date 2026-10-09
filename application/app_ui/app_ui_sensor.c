/**
 * @file    app_ui_sensor.c
 * @brief   传感器页面 —— 温湿度 / 光照 / 风速 只读显示
 */

#include "app_ui_sensor.h"

#include "app_config.h"
#include "error_code.h"

#include "sensor_dev.h"
#include "sensor_svc.h"

#include "os_svc.h"

#define LOG_TAG "app_ui_sensor"
#include "log_svc.h"

#include <stdio.h>

/* ================================================================
 *  显示缓冲
 * ================================================================ */

char g_app_sensor_env_temp[16]   = "--";
char g_app_sensor_env_humi[16]   = "--";
char g_app_sensor_env_stat[16]   = "未就绪";
char g_app_sensor_light_volt[16] = "--";
char g_app_sensor_light_stat[16] = "未就绪";
char g_app_sensor_wind_speed[16] = "--";
char g_app_sensor_wind_force[16] = "--";
char g_app_sensor_wind_stat[16]  = "未就绪";

static uint32_t s_tick_ms;   /**< 上次刷新时刻 */

/* ================================================================
 *  取值与格式化
 * ================================================================ */

/* 取一路传感器最新值格式化进 buf，取不到时填 "--" */
static void sensor_fetch(sensor_dev_base_t *dev, sensor_dev_channel_t ch,
                         const char *fmt, char *buf, size_t len)
{
    float val;

    if (dev && sensor_svc_get_channel(dev, ch, &val) == ERR_OK)
        snprintf(buf, len, fmt, (double)val);
    else
        snprintf(buf, len, "--");
}

/* 取传感器状态显示文本 */
static const char *sensor_stat_text(sensor_dev_base_t *dev)
{
    sensor_dev_status_t status;

    if (!dev || sensor_svc_get_status(dev, &status) != ERR_OK)
        return "--";

    switch (status) {
    case SENSOR_DEV_STAT_READY: return "正常";
    case SENSOR_DEV_STAT_ERROR: return "异常";
    default:                    return "未就绪";
    }
}

/* ================================================================
 *  页面回调
 * ================================================================ */

/* 节流刷新三路传感器的数值与状态 */
void app_sensor_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();

    /* 1s 节流：与最快传感器周期一致，且浮点格式化开销大 */
    if ((now - s_tick_ms) < 1000u) return;
    s_tick_ms = now;

    /* 温湿度 */
    sensor_dev_base_t *env = sensor_dev_registry_find(APP_ENV0_DEV_NAME);
    sensor_fetch(env, SENSOR_DEV_CHAN_TEMP, "%.1f °C",
                 g_app_sensor_env_temp, sizeof(g_app_sensor_env_temp));
    sensor_fetch(env, SENSOR_DEV_CHAN_HUM, "%.1f %%RH",
                 g_app_sensor_env_humi, sizeof(g_app_sensor_env_humi));
    snprintf(g_app_sensor_env_stat, sizeof(g_app_sensor_env_stat),
             "%s", sensor_stat_text(env));

    /* 光照（ADC 电压） */
    sensor_dev_base_t *light = sensor_dev_registry_find(APP_LIGHT0_DEV_NAME);
    sensor_fetch(light, SENSOR_DEV_CHAN_VOLTAGE, "%.3f V",
                 g_app_sensor_light_volt, sizeof(g_app_sensor_light_volt));
    snprintf(g_app_sensor_light_stat, sizeof(g_app_sensor_light_stat),
             "%s", sensor_stat_text(light));

    /* 风速 */
    sensor_dev_base_t *wind = sensor_dev_registry_find(APP_WIND0_DEV_NAME);
    sensor_fetch(wind, SENSOR_DEV_CHAN_WIND_SPEED, "%.1f m/s",
                 g_app_sensor_wind_speed, sizeof(g_app_sensor_wind_speed));
    sensor_fetch(wind, SENSOR_DEV_CHAN_WIND_FORCE, "%.0f 级",
                 g_app_sensor_wind_force, sizeof(g_app_sensor_wind_force));
    snprintf(g_app_sensor_wind_stat, sizeof(g_app_sensor_wind_stat),
             "%s", sensor_stat_text(wind));
}
