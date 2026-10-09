#include "bsp_delay.h"
#include "stm32f40x.h"
#include "bsp_dwt.h"

/*
 * 基于 DWT->CYCCNT 的纯硬件 spin-wait 延时。
 * 依赖 bsp_system_init() 已使能 DWT（TRCENA + CYCCNTENA），否则 DWT->CYCCNT 不计数。
 */

void bsp_delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) { }
}

void bsp_delay_ms(uint32_t ms)
{
    bsp_delay_us(ms * 1000U);
}
