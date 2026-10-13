/**
 * @file    bsp_rtc.h
 * @brief   BSP 层 RTC 接口 —— 以 epoch 秒为单位的时间原语
 *
 * STM32F401 的 RTC 是日历型外设（TR/DR 存日期时间），本层对外只暴露 epoch 秒
 * 的读写，epoch ↔ 日历 的换算全部封装在本层；日期/时间语义由 Service 层决定。
 * 备份寄存器与"首次上电检测"同样封装在本层，不对外暴露。
 * 时钟源固定为 LSE 32.768kHz（外部晶振），年份支持 2000~2099。
 *
 * 依赖方向：Service → bsp_rtc → HAL
 */

#ifndef BSP_RTC_H
#define BSP_RTC_H

#include <stdint.h>

/**
 * @brief   初始化 RTC 外设（含首次上电检测）
 * @param   [in] default_epoch: 首次上电（备份域掉电丢失）时写入的默认 epoch 秒
 * @retval  ERR_OK       成功（含已初始化过的场景）
 * @retval  ERR_PARAM    默认 epoch 非法
 * @retval  ERR_TIMEOUT  LSE 起振超时
 * @note    备份寄存器 magic 不匹配时，内部写入 default_epoch 并回写 magic；
 *          备份域（BKP/magic/LSE）相关内容均在本层处理，不外泄
 */
int bsp_rtc_init(uint32_t default_epoch);

/**
 * @brief   读取当前 epoch 秒
 * @param   [out] epoch: 当前 RTC 计数（epoch 秒）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 */
int bsp_rtc_get_epoch(uint32_t *epoch);

/**
 * @brief   写入 epoch 秒
 * @param   [in] epoch: 待写入的 epoch 秒
 * @retval  ERR_OK       成功
 */
int bsp_rtc_set_epoch(uint32_t epoch);

#endif /* BSP_RTC_H */
