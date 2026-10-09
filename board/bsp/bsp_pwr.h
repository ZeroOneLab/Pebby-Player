/**
 * @file    bsp_pwr.h
 * @brief   MCU 低功耗抽象接口 —— 芯片电源模式封装
 *
 * 职责：
 *   - 封装低功耗进入/退出函数（F1：标准外设库 SPL）
 *   - 提供 FreeRTOS tickless idle 所需的 pre/post sleep 回调
 *   - 换芯片只需替换 bsp_pwr.c，接口不变
 *
 * 设计：
 *   - bsp_pwr_pre_sleep / bsp_pwr_post_sleep 由 FreeRTOSConfig.h 中的
 *     configPRE_SLEEP_PROCESSING / configPOST_SLEEP_PROCESSING 宏调用
 *   - 当前实现：Sleep 模式（仅停 CPU，外设全速运行，任意中断唤醒）
 */

#ifndef BSP_PWR_H
#define BSP_PWR_H

#include <stdint.h>

/**
 * @brief   进入低功耗前的准备工作（由 FreeRTOS tickless idle 在临界区内调用）
 * @param   [in,out] pxExpectedIdleTime: 预期空闲时间（FreeRTOS ticks）
 * @retval  无
 * @note    调用时中断已关闭，必须快速完成。当前实现：Sleep 模式。
 */
void bsp_pwr_pre_sleep(uint32_t *pxExpectedIdleTime);

/**
 * @brief   退出低功耗后的恢复工作（由 FreeRTOS tickless idle 在临界区内调用）
 * @param   [in] xExpectedIdleTime: 预期空闲时间（FreeRTOS ticks）
 * @retval  无
 */
void bsp_pwr_post_sleep(uint32_t xExpectedIdleTime);

#endif /* BSP_PWR_H */
