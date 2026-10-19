#ifndef APP_POWER_H
#define APP_POWER_H

#include <stdint.h>
#include "sensor_dev.h"

#define APP_POWER_PERCENT_UNKNOWN   0u    /**< 电量未知或欠压 */
#define APP_POWER_PERCENT_EXTERNAL  101u  /**< 外部供电 */

/** @brief 启动时绑定由 sensor_svc 采样的 SYS 电压设备。 */
int app_power_init(sensor_dev_base_t *sensor);

/** @brief 主任务按采样周期更新电量；负值表示采样失败或电压超出有效范围。 */
int app_power_update(void);

/**
 * @brief 读取电量：1~100 为电池估算百分比，101 为外部供电，0 为异常或欠压。
 * @note  SYS 电压仅用于估算，外部供电不表示正在充电或已经充满。
 */
uint8_t app_power_get_percent(void);

#endif /* APP_POWER_H */
