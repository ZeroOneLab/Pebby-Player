/**
 * @file    bsp_wdg.h
 * @brief   BSP 层独立看门狗（IWDG）接口
 *
 * 本层配置分频与重载值，上层查询保守超时预算后决定喂狗节奏。
 */

#ifndef BSP_WDG_H
#define BSP_WDG_H

#include <stdint.h>

/**
 * @brief   初始化并启动独立看门狗
 * @param   无
 * @retval  ERR_OK           成功
 * @retval  ERR_NOT_SUPPORT  硬件启动模式不受当前启动链路支持
 * @retval  ERR_TIMEOUT      硬件配置等待超时
 * @retval  ERR_HW           硬件初始化失败
 * @note    在初始化任务中串行调用；要求 Option Bytes 选择软件启动。
 *          成功后重复调用不重新配置或喂狗；硬件启动尝试失败后返回原错误，不重试。
 *          HAL 失败时硬件也可能已经启动，调用者须进入失败路径，不能假定已停止。
 *          启动后无法软件停止，必须在超时前周期性调用 bsp_wdg_feed()。
 */
int bsp_wdg_init(void);

/**
 * @brief   查询用于喂狗调度的保守超时预算
 * @param   [out] timeout_ms: 按配置和 LSI 频率上限推算的超时（ms，向下取整）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 * @note    可在初始化前查询，不启动硬件；返回值不是标称值或实测复位时间。
 *          估算依赖器件规格条件，喂狗间隔建议取该预算的一半，并保留调度余量。
 */
int bsp_wdg_get_timeout_ms(uint32_t *timeout_ms);

/**
 * @brief   重载独立看门狗计数器
 * @retval  无
 * @note    初始化成功后生效；初始化之前或失败后不执行重载。
 */
void bsp_wdg_feed(void);

#endif /* BSP_WDG_H */
