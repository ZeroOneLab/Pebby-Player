/**
 * @file    app_power.c
 * @brief   电压缓存校验、供电迟滞与电量估算
 */

#include "app_power.h"

#include <stddef.h>

#include "app_config.h"
#include "error_code.h"
#define LOG_TAG "app_power"
#include "log_svc.h"
#include "os_svc.h"
#include "sensor_svc.h"
#include "bsp_adc.h"

#if APP_POWER_EN

#define APP_POWER_EXTERNAL_HYSTERESIS_MV  50u   /**< 外供退出迟滞电压 */
#define APP_POWER_VOLTAGE_MAX_V           6.0f  /**< SYS 采样有效电压上限 */
#define APP_POWER_LOW_MV                  3000u /**< 放电曲线下限 */
#define APP_POWER_DROP_SAMPLES              3u  /**< 连续低于显示值的采样次数 */
#define APP_POWER_RECHECK_SAMPLES           3u  /**< 拔线后的稳定窗口 */
#define APP_POWER_RECHECK_SPREAD_MV        25u
#define APP_POWER_FAST_READ_MS            250u
#define APP_POWER_FAST_READ_LIMIT           4u

static sensor_dev_base_t *s_sensor;
static uint32_t s_last_fast_read_ms;
static uint16_t s_filtered_mv;
static uint16_t s_recheck_mv[APP_POWER_RECHECK_SAMPLES];
static uint8_t s_recheck_count;
static uint8_t s_rechecking;
static uint8_t s_fast_reads_left;
static uint8_t s_drop_samples;
static app_power_status_t s_status;
static int s_status_result = ERR_NOT_READY;

/* 在短临界区内一起发布状态与有效性。 */
static void power_publish(int result, const app_power_status_t *status)
{
    os_svc_enter_critical();
    if (status) s_status = *status;
    s_status_result = result;
    os_svc_exit_critical();
}

/* 根据单节锂电典型曲线插值，需结合产品电芯和实际负载校准。 */
static uint8_t power_percent(uint32_t mv)
{
    static const struct {
        uint16_t mv;
        uint8_t percent;
    } curve[] = {
        {APP_POWER_LOW_MV, 0}, {3300, 5}, {3500, 10}, {3600, 20},
        {3700, 40}, {3800, 60}, {3900, 75}, {4000, 85}, {4100, 100}
    };
    uint32_t i;

    if (mv <= APP_POWER_LOW_MV) return 0u;
    for (i = 1u; i < sizeof(curve) / sizeof(curve[0]); i++) {
        if (mv < curve[i].mv)
            return (uint8_t)(curve[i - 1u].percent +
                (mv - curve[i - 1u].mv) *
                (curve[i].percent - curve[i - 1u].percent) /
                (curve[i].mv - curve[i - 1u].mv));
    }
    return 100u;
}

/* 最近三个拔线后读数稳定或快采结束时，以中位数重建电量基线。 */
static uint8_t power_recheck_sample(uint16_t mv, uint32_t *median_mv)
{
    uint16_t min, max;

    s_recheck_mv[0] = s_recheck_mv[1];
    s_recheck_mv[1] = s_recheck_mv[2];
    s_recheck_mv[2] = mv;
    if (s_recheck_count < APP_POWER_RECHECK_SAMPLES) s_recheck_count++;
    if (s_recheck_count < APP_POWER_RECHECK_SAMPLES) return 0u;

    min = max = s_recheck_mv[0];
    for (uint8_t i = 1u; i < APP_POWER_RECHECK_SAMPLES; i++) {
        if (s_recheck_mv[i] < min) min = s_recheck_mv[i];
        if (s_recheck_mv[i] > max) max = s_recheck_mv[i];
    }
    if (s_fast_reads_left && (uint32_t)(max - min) > APP_POWER_RECHECK_SPREAD_MV) return 0u;
    *median_mv = (uint32_t)s_recheck_mv[0] + s_recheck_mv[1] + s_recheck_mv[2] - min - max;
    return 1u;
}

/* 启动早期直接采样 SYS，不依赖 sensor service；ADC 采样后自动关闭。 */
int app_power_probe_external(uint8_t *external)
{
    float pin_volt;
    float voltage;

    if (!external) return ERR_PARAM;

    if (bsp_adc_init() != ERR_OK) return ERR_IO;
    if (bsp_adc_read_voltage(BOARD_VOLTAGE_0_ADC_IDX, &pin_volt) != ERR_OK)
        return ERR_IO;

    voltage = pin_volt * (BOARD_VOLTAGE_0_ADC_R1_KOHM + BOARD_VOLTAGE_0_ADC_R2_KOHM) /
              BOARD_VOLTAGE_0_ADC_R2_KOHM;
    *external = (uint32_t)(voltage * 1000.0f + 0.5f) >= APP_POWER_EXTERNAL_MV ? 1u : 0u;
    return ERR_OK;
}

/* 绑定电压设备，首次采样前不发布电池电量。 */
int app_power_init(sensor_dev_base_t *sensor)
{
    const app_power_status_t initial = {
        .supply = APP_POWER_SUPPLY_BATTERY,
        .percent = APP_POWER_PERCENT_UNAVAILABLE,
        .estimated_percent = APP_POWER_PERCENT_UNAVAILABLE
    };

    if (!sensor) return ERR_PARAM;
    s_sensor = sensor;
    s_filtered_mv = 0u;
    s_recheck_count = 0u;
    s_rechecking = 0u;
    s_fast_reads_left = 0u;
    s_drop_samples = 0u;
    power_publish(ERR_NOT_READY, &initial);
    return ERR_OK;
}

/* 校验缓存电压并更新供电来源、滤波电量与欠压标志。 */
int app_power_update(void)
{
    app_power_status_t status = {
        .supply = APP_POWER_SUPPLY_BATTERY,
        .percent = APP_POWER_PERCENT_UNAVAILABLE,
        .estimated_percent = APP_POWER_PERCENT_UNAVAILABLE
    };
    float voltage;
    uint32_t now, mv;
    uint8_t external, was_external;
    int rc;

    if (!s_sensor) return ERR_NOT_READY;
    was_external = s_status.supply == APP_POWER_SUPPLY_EXTERNAL;
    now = os_svc_get_tick_ms();
    if ((was_external || s_fast_reads_left) &&
        now - s_last_fast_read_ms >= APP_POWER_FAST_READ_MS) {
        /* 外供时检测拔线，切回电池后再短时快采。 */
        if (sensor_svc_try_read_now(s_sensor) != ERR_BUSY) {
            s_last_fast_read_ms = now;
            if (s_fast_reads_left) --s_fast_reads_left;
        }
    }
    /* 零值也可能是尚未采样的缓存，不作为可信欠压。 */
    rc = sensor_svc_get_sample(s_sensor, SENSOR_DEV_CHAN_VOLTAGE,
                               &voltage, &status.sample_sequence);
    /* 采样任务短暂持锁时保留已有快照，下轮再取，不制造供电来源变化。 */
    if (rc == ERR_BUSY) return rc;
    if (rc != ERR_OK || !(voltage > 0.0f && voltage <= APP_POWER_VOLTAGE_MAX_V)) {
        s_filtered_mv = 0u;
        s_drop_samples = 0u;
        rc = rc != ERR_OK ? rc : ERR_RANGE;
        if (!was_external && !s_rechecking) power_publish(rc, NULL);
        return rc;
    }
    /* 仅主任务发布快照；读取上次成功值可跨过临时采样失败。 */
    if (status.sample_sequence == s_status.sample_sequence) return ERR_OK;
    mv = (uint32_t)(voltage * 1000.0f + 0.5f);
    status.voltage_mv = (uint16_t)mv;
    external = was_external ? mv > APP_POWER_EXTERNAL_MV - APP_POWER_EXTERNAL_HYSTERESIS_MV :
                              mv >= APP_POWER_EXTERNAL_MV;
    if (external != was_external) {
        s_filtered_mv = 0u;
        s_drop_samples = 0u;
        s_recheck_count = 0u;
        s_rechecking = !external;
        s_fast_reads_left = s_rechecking ? APP_POWER_FAST_READ_LIMIT : 0u;
        s_last_fast_read_ms = now;
    }
    if (external) {
        status.supply = APP_POWER_SUPPLY_EXTERNAL;
    } else {
        status.low_voltage = mv < APP_POWER_LOW_MV;
        if (status.low_voltage && !s_status.low_voltage)
            LOG_W("SYS voltage low: %lu mV", (unsigned long)mv);

        if (!s_rechecking || power_recheck_sample((uint16_t)mv, &mv)) {
            s_filtered_mv = (uint16_t)(s_filtered_mv ? (s_filtered_mv * 3u + mv + 2u) / 4u : mv);
            status.estimated_percent = power_percent(s_filtered_mv);
            status.percent = s_status.percent;
            if (status.percent == APP_POWER_PERCENT_UNAVAILABLE) {
                status.percent = status.estimated_percent;
                s_rechecking = 0u;
                s_fast_reads_left = 0u;
            } else if (status.estimated_percent < status.percent &&
                       power_percent(mv) < status.percent) {
                if (s_drop_samples < APP_POWER_DROP_SAMPLES) s_drop_samples++;
                if (s_drop_samples >= APP_POWER_DROP_SAMPLES) status.percent--;
            } else {
                s_drop_samples = 0u;
            }
        }
    }
    status.rechecking = s_rechecking;
    power_publish(ERR_OK, &status);
    return ERR_OK;
}

/* 原子读取最近一次更新结果，错误时保持输出不变。 */
int app_power_get_status(app_power_status_t *status)
{
    int rc;

    if (!status) return ERR_PARAM;
    os_svc_enter_critical();
    rc = s_status_result;
    if (rc == ERR_OK) *status = s_status;
    os_svc_exit_critical();
    return rc;
}

#endif /* APP_POWER_EN */
