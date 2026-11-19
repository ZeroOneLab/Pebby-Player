/**
 * @file    bsp_rtc.h
 * @brief   BSP 层 RTC 接口 —— 以 epoch 秒为单位的时间读写
 *
 * 封装 RTC 硬件、日历换算与备份域初始化，支持年份 2000~2099。
 */

#ifndef BSP_RTC_H
#define BSP_RTC_H

#include <stdint.h>

#define BSP_RTC_EPOCH_MIN 946684800ul  /**< 2000-01-01 00:00:00 */
#define BSP_RTC_EPOCH_MAX 4102444799ul /**< 2099-12-31 23:59:59 */

/**
 * @brief   初始化 RTC 外设（含首次上电检测）
 * @param   [in] default_epoch: 首次上电时写入的 Unix 秒，范围 946684800~4102444799
 * @retval  ERR_OK       成功（含已初始化过的场景）
 * @retval  ERR_PARAM    默认 epoch 超出 2000~2099 年范围
 * @retval  ERR_TIMEOUT  LSE 起振超时
 * @retval  ERR_HW       RTC 时钟配置、初始化或写入失败
 * @note    备份寄存器 magic 不匹配时，内部写入 default_epoch 并回写 magic；
 *          备份域（BKP/magic/LSE）相关内容均在本层处理，不外泄
 */
int bsp_rtc_init(uint32_t default_epoch);

/**
 * @brief   读取当前 epoch 秒
 * @param   [out] epoch: 当前 RTC 计数（epoch 秒）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 * @retval  ERR_NOT_READY RTC 未初始化
 * @retval  ERR_HW       RTC 读取失败
 */
int bsp_rtc_get_epoch(uint32_t *epoch);

/**
 * @brief   写入 epoch 秒
 * @param   [in] epoch: 待写入的 Unix 秒，范围 946684800~4102444799（2000~2099 年）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    epoch 超出支持范围，不写入硬件
 * @retval  ERR_NOT_READY RTC 未初始化
 * @retval  ERR_HW       RTC 写入失败
 */
int bsp_rtc_set_epoch(uint32_t epoch);

/** @brief 设置每日闹钟（分钟自午夜算起），或关闭闹钟 A。 */
int bsp_rtc_set_daily_alarm(uint16_t minute, uint8_t enabled);
uint8_t bsp_rtc_take_alarm(void);

/** @brief Stop 用独立 RTC Wakeup 定时器，闹钟 A 可提前唤醒。 */
int bsp_rtc_set_wake_timer(uint16_t ms);
void bsp_rtc_clear_wake_timer(void);
uint16_t bsp_rtc_cycle_stamp(void);

#endif /* BSP_RTC_H */
