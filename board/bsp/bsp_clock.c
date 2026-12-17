/**
 * @file    bsp_clock.c
 * @brief   BSP 层系统时钟实现（STM32F401RE / HAL）
 *
 * 时钟源与分频参数由配置表提供，不自动推导配置或回落至其他时钟源。
 * 晶振频率声明须与实际硬件一致，否则通过 HAL 查询得到的频率不可靠。
 */

#include "bsp_clock.h"
#include "app_config.h"

#include "error_code.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  时钟配置表（字段值 = 要写进 RCC 寄存器的数值）
 * ================================================================ */

/* RCC_CR / RCC_PLLCFGR：时钟源 + 锁相环参数 */
static RCC_OscInitTypeDef s_osc = {
    .OscillatorType = RCC_OSCILLATORTYPE_HSE,
    .HSEState       = RCC_HSE_ON,
    .PLL = {
        .PLLState  = RCC_PLL_ON,
        .PLLSource = RCC_PLLSOURCE_HSE,
        .PLLM      = 8u,
        .PLLN      = 336u,
        .PLLP      = RCC_PLLP_DIV4,
        .PLLQ      = 7u,
    },
};

/* RCC_CFGR：系统时钟源 + AHB/APB 分频 */
static RCC_ClkInitTypeDef s_clk = {
    .ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                      RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2,
    .SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK,
    .AHBCLKDivider  = RCC_SYSCLK_DIV1,
    .APB1CLKDivider = RCC_HCLK_DIV2,
    .APB2CLKDivider = RCC_HCLK_DIV1,
};

/* FLASH_ACR：等待周期（84MHz 需 2WS） */
#define BSP_CLOCK_FLASH_LATENCY   FLASH_LATENCY_2
#define BSP_CLOCK_RUN_HZ          84000000u
#define BSP_CLOCK_IDLE_HZ         (BSP_CLOCK_RUN_HZ / 2u)

#if APP_IDLE_LOW_POWER_EN
/* RVDS ARM_CM4F 移植层在重置 SysTick 时同步更新 tickless 参数。 */
extern void vPortSetupTimerInterrupt(void);
#endif

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_clock_init(void)
{
    HAL_StatusTypeDef ret = HAL_RCC_OscConfig(&s_osc);

    if (ret != HAL_OK) return ret == HAL_TIMEOUT ? ERR_TIMEOUT : ERR_HW;

    ret = HAL_RCC_ClockConfig(&s_clk, BSP_CLOCK_FLASH_LATENCY);
    if (ret != HAL_OK) return ret == HAL_TIMEOUT ? ERR_TIMEOUT : ERR_FAIL;
    return ERR_OK;
}

void bsp_clock_set_idle(uint8_t idle)
{
#if APP_IDLE_LOW_POWER_EN
    uint32_t saved = __get_PRIMASK();
    const uint32_t target = idle ? BSP_CLOCK_IDLE_HZ : BSP_CLOCK_RUN_HZ;
    __disable_irq();
    if (SystemCoreClock == target ||
        (idle && ((RCC->CR & RCC_CR_PLLI2SON) ||
                  (RCC->APB1ENR & RCC_APB1ENR_TIM3EN) ||
                  (RCC->AHB2ENR & RCC_AHB2ENR_OTGFSEN) ||
                  (RCC->AHB1ENR & (RCC_AHB1ENR_DMA1EN | RCC_AHB1ENR_DMA2EN)) ||
                  /* USART1 以 PCLK2 计算波特率，调试期间保持 84 MHz。 */
                  (RCC->APB2ENR & (RCC_APB2ENR_ADC1EN | RCC_APB2ENR_USART1EN))))) {
        __set_PRIMASK(saved);
        return;
    }

    /* PLL、PLLQ 和 Flash 等待周期保持不变。先降 HCLK 后减 APB1 分频，
     * 升频按相反顺序操作，防止 PCLK1 超过 42 MHz。两档 SPI2 均为 5.25 MHz。 */
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk;
    uint32_t left = SysTick->VAL;
    if (!left) left = SystemCoreClock / APP_OS_TICK_HZ;
    if (idle) {
        MODIFY_REG(RCC->CFGR, RCC_CFGR_HPRE, RCC_SYSCLK_DIV2);
        __DSB();
        MODIFY_REG(RCC->CFGR, RCC_CFGR_PPRE1, RCC_HCLK_DIV1);
        left = (left + 1u) / 2u;
    } else {
        MODIFY_REG(RCC->CFGR, RCC_CFGR_PPRE1, RCC_HCLK_DIV2);
        __DSB();
        __NOP(); __NOP(); __NOP(); __NOP();
        MODIFY_REG(RCC->CFGR, RCC_CFGR_HPRE, RCC_SYSCLK_DIV1);
        left *= 2u;
    }
    __DSB();
    __ISB();
    SystemCoreClock = target;
    vPortSetupTimerInterrupt();
    /* 与 port.c 的部分节拍恢复相同。保留已挂起的节拍，不调用 HAL_InitTick。 */
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk;
    SysTick->LOAD = (left < 2u ? 2u : left) - 1u;
    SysTick->VAL = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_TICKINT_Msk | SysTick_CTRL_ENABLE_Msk;
    SysTick->LOAD = target / APP_OS_TICK_HZ - 1u;
    __set_PRIMASK(saved);
#else
    (void)idle;
#endif
}

/* Stop 保留 PLL 和分频配置，唤醒时 HSI 上运行，SysTick 尚未恢复。 */
int bsp_clock_resume_from_stop(void)
{
    uint32_t started = DWT->CYCCNT;
    const uint32_t limit = (HSI_VALUE / 10u) >> ((RCC->CFGR & RCC_CFGR_HPRE) == RCC_SYSCLK_DIV2);

    if (__HAL_RCC_GET_SYSCLK_SOURCE() == RCC_CFGR_SWS_PLL) return ERR_OK;
    __HAL_RCC_HSE_CONFIG(RCC_HSE_ON);
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_HSERDY))
        if (DWT->CYCCNT - started >= limit) return ERR_TIMEOUT;
    __HAL_RCC_PLL_ENABLE();
    while (!__HAL_RCC_GET_FLAG(RCC_FLAG_PLLRDY))
        if (DWT->CYCCNT - started >= limit) return ERR_TIMEOUT;
    __HAL_RCC_SYSCLK_CONFIG(RCC_SYSCLKSOURCE_PLLCLK);
    while (__HAL_RCC_GET_SYSCLK_SOURCE() != RCC_CFGR_SWS_PLL)
        if (DWT->CYCCNT - started >= limit) return ERR_TIMEOUT;
    return ERR_OK;
}

bsp_clock_freq_t bsp_clock_get_freq(void)
{
    bsp_clock_freq_t freq;

    freq.sysclk = HAL_RCC_GetSysClockFreq();
    freq.hclk   = HAL_RCC_GetHCLKFreq();
    freq.pclk1  = HAL_RCC_GetPCLK1Freq();
    freq.pclk2  = HAL_RCC_GetPCLK2Freq();
    return freq;
}
