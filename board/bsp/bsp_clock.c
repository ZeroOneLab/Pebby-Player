/**
 * @file    bsp_clock.c
 * @brief   BSP 层系统时钟实现（STM32F401RE / HAL）—— 寄存器填值表驱动
 *
 * 表 s_osc / s_clk 就是「要写进 RCC 寄存器的数值」：换板或换主频只改这两张表，
 * 本文件不推导分频系数、不做自动回落，避免时钟变成"算出来的不确定值"。
 *
 * 当前配置（HSE 8MHz）：
 *   HSE 8MHz ──/PLLM=8──► 1MHz(VCO 输入) ──×PLLN=336──► 336MHz(VCO)
 *            ──/PLLP=4──► SYSCLK 84MHz
 *   AHB  /1  ► HCLK  84MHz
 *   APB1 /2  ► PCLK1 42MHz（定时器时钟 = PCLK1×2 = 84MHz）
 *   APB2 /1  ► PCLK2 84MHz
 *   PLLQ = 7 ► 48MHz（USB OTG FS / SDIO）
 *   Flash 等待周期 2WS（84MHz @ VDD 2.7~3.6V）
 *
 * 注意：stm32f4xx_hal_conf.h 的 HSE_VALUE 必须与板上晶振一致（8MHz）——
 *       HAL 用它计算 PLL 输入频率，不一致时 bsp_clock_get_freq() 报出的值是错的。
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
    if (HAL_RCC_OscConfig(&s_osc) != HAL_OK)
        return ERR_FAIL;

    /* 内部会刷新 SystemCoreClock（FreeRTOS 的 configCPU_CLOCK_HZ 取自它） */
    if (HAL_RCC_ClockConfig(&s_clk, BSP_CLOCK_FLASH_LATENCY) != HAL_OK)
        return ERR_FAIL;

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
