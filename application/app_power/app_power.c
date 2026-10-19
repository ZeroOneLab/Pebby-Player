#include "app_power.h"

#include "app_config.h"
#include "error_code.h"
#define LOG_TAG "app_power"
#include "log_svc.h"
#include "sensor_svc.h"

#if APP_POWER_EN

static sensor_dev_base_t *s_sensor;
static uint32_t s_filtered_mv;
static uint8_t s_external;
static uint8_t s_low_voltage;
static volatile uint8_t s_percent;

int app_power_init(sensor_dev_base_t *sensor)
{
    if (!sensor) return ERR_PARAM;
    s_sensor = sensor;
    s_filtered_mv = 0u;
    s_external = 0u;
    s_low_voltage = 0u;
    s_percent = 0u;
    return ERR_OK;
}

int app_power_update(void)
{
    /* 单节锂电典型放电曲线，需结合产品电芯和实际负载校准。 */
    static const struct {
        uint16_t mv;
        uint8_t percent;
    } curve[] = {
        {3000, 0}, {3300, 5}, {3500, 10}, {3600, 20},
        {3700, 40}, {3800, 60}, {3900, 75}, {4000, 85},
        {4100, 95}, {4200, 100}
    };
    float voltage;
    uint32_t mv, i;
    uint8_t external, percent;
    int rc;

    if (!s_sensor) return ERR_NOT_READY;
    /* 驱动已按分压电阻还原电压，此处直接使用传感器缓存。 */
    rc = sensor_svc_get_channel(s_sensor, SENSOR_DEV_CHAN_VOLTAGE, &voltage);
    if (rc != ERR_OK || !(voltage >= 0.0f && voltage <= 6.0f)) {
        s_filtered_mv = 0u;
        s_external = 0u;
        s_percent = 0u;
        return rc != ERR_OK ? rc : ERR_RANGE;
    }
    mv = (uint32_t)(voltage * 1000.0f + 0.5f);
    external = s_external ? mv > APP_POWER_EXTERNAL_MV - 50u :
                            mv >= APP_POWER_EXTERNAL_MV;
    if (external != s_external) s_filtered_mv = 0u;
    s_external = external;
    if (external) {
        s_percent = APP_POWER_PERCENT_EXTERNAL;
        s_low_voltage = 0u;
        return ERR_OK;
    }
    if (mv < curve[0].mv) {
        if (!s_low_voltage) LOG_W("SYS voltage low: %lu mV", (unsigned long)mv);
        s_low_voltage = 1u;
        s_filtered_mv = 0u;
        s_percent = 0u;
        return ERR_RANGE;
    }
    s_low_voltage = 0u;
    s_filtered_mv = s_filtered_mv ? (s_filtered_mv * 3u + mv + 2u) / 4u : mv;
    percent = 100u;
    for (i = 1u; i < sizeof(curve) / sizeof(curve[0]); i++) {
        if (s_filtered_mv < curve[i].mv) {
            percent = (uint8_t)(curve[i - 1u].percent +
                (s_filtered_mv - curve[i - 1u].mv) *
                (curve[i].percent - curve[i - 1u].percent) /
                (curve[i].mv - curve[i - 1u].mv));
            break;
        }
    }
    /* 0 留给异常或欠压，正常放电范围内至少返回 1。 */
    s_percent = percent ? percent : 1u;
    return ERR_OK;
}

uint8_t app_power_get_percent(void)
{
    return s_percent;
}

#endif /* APP_POWER_EN */
