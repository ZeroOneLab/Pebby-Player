#include "bsp_delay.h"
#include "stm32f4xx.h"

/*
 * 基于 DWT->CYCCNT 的纯硬件 spin-wait 延时（DWT 定义见 CMSIS core_cm4.h）。
 * 依赖 bsp_system_init() 已使能 DWT（TRCENA + CYCCNTENA），否则 DWT->CYCCNT 不计数；
 * 未使能时直接返回，避免死等。
 */

void bsp_delay_us(uint32_t us)
{
    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0)
        return;                 /* DWT 未使能（bsp_system_init 未调用） */

    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) { }
}

void bsp_delay_ms(uint32_t ms)
{
    bsp_delay_us(ms * 1000U);
}
