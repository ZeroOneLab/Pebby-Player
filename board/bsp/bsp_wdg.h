/**
 * @file    bsp_wdg.h
 * @brief   BSP 层独立看门狗（IWDG）接口
 *
 * 超时由本层配置表的分频系数决定，上层经 bsp_wdg_get_timeout_ms()
 * 查询后决定喂狗节奏，超时参数不耦合到上层。
 */

#ifndef BSP_WDG_H
#define BSP_WDG_H

#include <stdint.h>

/**
 * @brief   初始化并启动独立看门狗
 * @param   无
 * @retval  ERR_OK       成功
 * @note    超时由本层配置表分频系数决定，启动后无法软件停止；
 *          必须在超时前周期性调用 bsp_wdg_feed()
 */
int bsp_wdg_init(void);

/**
 * @brief   查询实际超时时间
 * @param   [out] timeout_ms: 由分频系数反推的实际超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 * @note    喂狗间隔建议取超时的一半
 */
int bsp_wdg_get_timeout_ms(uint32_t *timeout_ms);

/**
 * @brief   喂狗 —— 重载 IWDG 递减计数器
 * @retval  无
 */
void bsp_wdg_feed(void);

#endif /* BSP_WDG_H */
