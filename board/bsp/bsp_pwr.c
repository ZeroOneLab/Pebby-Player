/**
 * @file    bsp_pwr.c
 * @brief   STM32F103 低功耗实现 —— 标准外设库（SPL）封装
 *
 * Phase 1：仅 Sleep 模式（CPU 停、外设运行、任意中断唤醒）
 *   - 与 F4 的 bsp_pwr Phase 1 策略一致，先保证可靠不睡死
 *   - WFI 指令由 FreeRTOS port.c 执行，本层只确保 SLEEPDEEP=0
 * Phase 2（规划中）：空闲 > 阈值时进入 Stop 模式（RTC 唤醒 + 时钟恢复）
 */

#include "bsp_pwr.h"

#include "stm32f10x.h"

volatile uint32_t g_bsp_pwr_sleep_cnt = 0;  /**< Sleep 模式计数（调试用） */

/**
 * @brief   进入低功耗前准备：确保 Sleep 模式（SLEEPDEEP=0），非 Stop/Standby
 * @note    Sleep 模式下外设时钟继续运行，任意使能的中断即可唤醒；
 *          FreeRTOS 已关闭 SysTick，避免 tick 中断干扰低功耗。
 */
void bsp_pwr_pre_sleep(uint32_t *pxExpectedIdleTime)
{
    (void)pxExpectedIdleTime;
    g_bsp_pwr_sleep_cnt++;

    /* 清除 SLEEPDEEP → 选择 Sleep 模式（仅停 CPU，唤醒延迟 0） */
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
}

void bsp_pwr_post_sleep(uint32_t xExpectedIdleTime)
{
    (void)xExpectedIdleTime;

    /* Sleep 模式唤醒后无需软件恢复（时钟 / 外设未断电） */
}
