/**
 * @file    bsp_usb.c
 * @brief   STM32F401 USB OTG FS 硬件绑定（无 VBUS 检测，不占用 UART 引脚）
 */
#include "bsp_usb.h"
#include "app_config.h"

#if APP_USB_EN
#include "stm32f4xx_hal.h"

/* 中断可被 OS 临界区屏蔽；不得配置到不受 BASEPRI 保护的优先级。 */
#define BSP_USB_IRQ_PRIORITY  6u
static uint8_t s_initialized;

int bsp_usb_init(void)
{
    uint32_t pll = RCC->PLLCFGR;
    uint32_t m = pll & RCC_PLLCFGR_PLLM;
    uint32_t n = (pll & RCC_PLLCFGR_PLLN) >> RCC_PLLCFGR_PLLN_Pos;
    uint32_t q = (pll & RCC_PLLCFGR_PLLQ) >> RCC_PLLCFGR_PLLQ_Pos;
    uint32_t src = (pll & RCC_PLLCFGR_PLLSRC) ? HSE_VALUE : HSI_VALUE;
    GPIO_InitTypeDef gpio = {0};

    if (s_initialized) return ERR_BUSY;
    if (!(RCC->CR & RCC_CR_PLLRDY) || m == 0u || q == 0u ||
        (uint64_t)src * n != (uint64_t)48000000u * m * q)
        return ERR_NOT_READY;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    __HAL_RCC_USB_OTG_FS_FORCE_RESET();
    __HAL_RCC_USB_OTG_FS_RELEASE_RESET();

    gpio.Pin = GPIO_PIN_11 | GPIO_PIN_12;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = GPIO_AF10_OTG_FS;
    HAL_GPIO_Init(GPIOA, &gpio);

    HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);
    HAL_NVIC_SetPriority(OTG_FS_IRQn, BSP_USB_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(OTG_FS_IRQn);
    s_initialized = 1u;
    return ERR_OK;
}

void bsp_usb_deinit(void)
{
    if (!s_initialized) return;
    HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
    HAL_NVIC_ClearPendingIRQ(OTG_FS_IRQn);
    __HAL_RCC_USB_OTG_FS_CLK_DISABLE();
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_11 | GPIO_PIN_12);
    s_initialized = 0u;
}
#endif /* APP_USB_EN */
