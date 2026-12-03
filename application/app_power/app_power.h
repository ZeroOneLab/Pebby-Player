/**
 * @file    app_power.h
 * @brief   SYS 电压推断的供电来源与电池估算快照
 */

#ifndef APP_POWER_H
#define APP_POWER_H

#include <stdint.h>

#include "sensor_dev.h"

#define APP_POWER_PERCENT_UNAVAILABLE  255u

typedef enum {
    APP_POWER_SUPPLY_BATTERY,  /**< 电池供电 */
    APP_POWER_SUPPLY_EXTERNAL, /**< 外部供电 */
} app_power_supply_t;

typedef struct {
    app_power_supply_t supply; /**< 当前供电来源 */
    uint8_t percent;           /**< 界面显示值 0~100，重新估算期间为未就绪 */
    uint8_t estimated_percent; /**< 限速前的滤波估值 0~100，供低电量判断 */
    uint8_t low_voltage;       /**< 电池电压低于放电曲线下限，0=否，1=是 */
    uint16_t voltage_mv;       /**< 最近有效 SYS 采样还原值，mV，未做电量估算的 IIR 滤波 */
    uint8_t rechecking;        /**< 已切回电池供电，等待拔线后的电量重估 */
    uint32_t sample_sequence;  /**< 非零成功采样序号，相同序号表示同一份采样 */
} app_power_status_t;

/**
 * @brief   启动早期直接采样 SYS，判断是否外供
 * @param   [out] external: 1=外供，0=电池
 * @retval  ERR_OK     采样成功
 * @retval  ERR_PARAM  输出为空
 * @retval  ERR_IO     ADC 初始化或采样失败
 * @note    只用于 USB 初始化前的快速判断；不启动 sensor service。
 */
int app_power_probe_external(uint8_t *external);

/**
 * @brief   绑定由 sensor_svc 采样的 SYS 电压设备，并清除电量快照
 * @param   [in] sensor: SYS 电压设备
 * @retval  ERR_OK        绑定成功，首次更新前状态不可用
 * @retval  ERR_PARAM     设备指针为空
 */
int app_power_init(sensor_dev_base_t *sensor);

/**
 * @brief   主任务轮询采样结果，外供时及拔线后短时间内加快采样
 * @param   无
 * @retval  ERR_OK        本次处理成功，同一采样序号最多处理一次
 * @retval  ERR_NOT_READY 设备未绑定或传感器未就绪
 * @retval  ERR_RANGE     电压无效（零、负值、非有限值或超出量程）
 * @retval  其他负值      传感器查询返回的错误
 */
int app_power_update(void);

/**
 * @brief   读取最近一次更新的电源状态快照
 * @param   [out] status: 状态输出，仅在 ERR_OK 时写入
 * @retval  ERR_OK        电压与供电来源有效，百分比可能为 APP_POWER_PERCENT_UNAVAILABLE
 * @retval  ERR_PARAM     输出指针为空
 * @retval  ERR_NOT_READY 尚未完成首次有效更新或传感器未就绪
 * @retval  其他负值      最近一次更新的错误
 * @note    voltage_mv 为分压还原后、百分比滤波前的电压，不是由电量百分比反推。
 *          SYS 外供电压不代表电池端电压、正在充电或已经充满。
 *          外供或拔线重估期间采样失败时，沿用最近一次有效快照。
 */
int app_power_get_status(app_power_status_t *status);

#endif /* APP_POWER_H */
