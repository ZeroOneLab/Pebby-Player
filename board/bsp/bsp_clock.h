/**
 * @file    bsp_clock.h
 * @brief   BSP 层系统时钟接口 —— 时钟树初始化与实际频率查询
 *
 * 时钟配置由实现管理；频率查询返回无副作用的实际时钟快照，单位为 Hz。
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
 * @retval  ERR_TIMEOUT HAL 时钟等待超时
 * @retval  ERR_HW 振荡器或 PLL 配置失败；ERR_FAIL 总线时钟或 Flash 等待周期配置失败
 * @note    寄存器填值取自 bsp_clock.c 的 s_osc / s_clk 配置表；
 *          须在 bsp_system_init()（HAL 引导 + 毫秒时基）之后、
 *          且在 os_svc_start_scheduler() 之前调用
 *          （FreeRTOS 的 SysTick 重载值按启动时的 SystemCoreClock 算定）。
 *          失败后不保证仍处于 HSI 或完整配置状态，调用方不得启动正常业务。
 */
int bsp_clock_init(void);
int bsp_clock_resume_from_stop(void);

/** 仅限调度器运行后的任务上下文。音频空闲时请求半速，启动 I2S、USB 或调试串口前恢复。 */
void bsp_clock_set_idle(uint8_t idle);

/**
 * @brief   查询系统时钟频率（读回 RCC 实际配置）
 * @param   无
 * @retval  当前时钟频率快照（Hz）
 */
bsp_clock_freq_t bsp_clock_get_freq(void);

#endif /* BSP_CLOCK_H */
