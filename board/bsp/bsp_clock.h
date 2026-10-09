/**
 * @file    bsp_clock.h
 * @brief   BSP 层系统时钟接口 —— 时钟树配置与频率查询
 *
 * 要写进 RCC 寄存器的数值集中在 bsp_clock.c 的配置表（换板 / 换主频只改表），
 * 对外只暴露两个语义接口：初始化时钟树、查询实际频率。
 * 频率查询基本必成功且无副作用，直接返回值返回快照，不走 int + 输出参数。
 */

#ifndef BSP_CLOCK_H
#define BSP_CLOCK_H

#include <stdint.h>

/** @brief 系统时钟频率快照（Hz，均为芯片实际生效值） */
typedef struct {
    uint32_t sysclk;   /**< SYSCLK（PLL 输出）        */
    uint32_t hclk;     /**< HCLK（AHB 总线 = SystemCoreClock） */
    uint32_t pclk1;    /**< PCLK1（APB1 总线）        */
    uint32_t pclk2;    /**< PCLK2（APB2 总线）        */
} bsp_clock_freq_t;

/**
 * @brief   初始化系统时钟树（HSE / PLL / AHB-APB 分频 / Flash 等待周期）
 * @param   无
 * @retval  ERR_OK    时钟已按配置表生效
 * @retval  ERR_FAIL  HSE 起振或 PLL 锁定失败（停在 HSI 16MHz，不改配置、不自动回落）
 * @note    寄存器填值取自 bsp_clock.c 的 s_osc / s_clk 配置表；
 *          须在 bsp_system_init()（HAL 引导 + 毫秒时基）之后、
 *          且在 os_svc_start_scheduler() 之前调用
 *          （FreeRTOS 的 SysTick 重载值按启动时的 SystemCoreClock 算定）。
 */
int bsp_clock_init(void);

/**
 * @brief   查询系统时钟频率（读回 RCC 实际配置）
 * @param   无
 * @retval  当前时钟频率快照（Hz）
 */
bsp_clock_freq_t bsp_clock_get_freq(void);

#endif /* BSP_CLOCK_H */
