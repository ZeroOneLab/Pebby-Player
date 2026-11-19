/**
 * @file    bsp_clock.c
 * @brief   BSP 层系统时钟实现（STM32F401RE / HAL）
 *
 * 时钟源与分频参数由配置表提供，不自动推导配置或回落至其他时钟源。
 * 晶振频率声明须与实际硬件一致，否则通过 HAL 查询得到的频率不可靠。
 */

#include "bsp_clock.h"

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

/* Stop 保留 PLL 和分频配置，唤醒时 HSI 上运行，SysTick 尚未恢复。 */
int bsp_clock_resume_from_stop(void)
{
    uint32_t started = DWT->CYCCNT;
    const uint32_t limit = HSI_VALUE / 10u;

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
