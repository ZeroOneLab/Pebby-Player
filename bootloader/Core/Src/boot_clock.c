/**
 * @file    boot_clock.c
 * @brief   Bootloader 时钟：HSE 8MHz -> 84MHz，PLLQ=7 -> 48MHz
 */

#include "boot_clock.h"

#include "boot_board.h"

int boot_clock_init(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE2);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_ON;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM       = BOOT_PLL_M;
    osc.PLL.PLLN       = BOOT_PLL_N;
    osc.PLL.PLLP       = BOOT_PLL_P;
    osc.PLL.PLLQ       = BOOT_PLL_Q;

    if (HAL_RCC_OscConfig(&osc) != HAL_OK) return -1;

    clk.ClockType      = RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_HCLK |
                         RCC_CLOCKTYPE_PCLK1  | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = BOOT_APB1_DIV;
    clk.APB2CLKDivider = BOOT_APB2_DIV;

    if (HAL_RCC_ClockConfig(&clk, BOOT_FLASH_LATENCY) != HAL_OK) return -1;

    /* HAL_Init() 时 SysTick 仍按 HSI 配置，切到 84MHz 后必须重配 */
    (void)HAL_InitTick(TICK_INT_PRIORITY);
    SystemCoreClockUpdate();
    return 0;
}
