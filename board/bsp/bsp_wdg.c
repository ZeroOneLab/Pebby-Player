/**
 * @file    bsp_wdg.c
 * @brief   独立看门狗实现（STM32F401 / HAL）
 */

#include "bsp_wdg.h"

#include "error_code.h"
#include "stm32f4xx_hal.h"

/* 64 分频、重载值 3999：32kHz 时约 8s；17~47kHz 时约 5.45~15.06s。
 * LSI 上限取 STM32F401xD/xE 数据手册，用于保守估算喂狗预算，不是实测频率。 */
#define WDG_PRESCALER       IWDG_PRESCALER_64
#define WDG_RELOAD          3999u
#define WDG_LSI_MAX_HZ      47000u

static IWDG_HandleTypeDef s_iwdg = {
    .Instance = IWDG,
    .Init = {
        .Prescaler = WDG_PRESCALER,
        .Reload = WDG_RELOAD,
    },
};
static int s_init_result = ERR_NOT_READY;

int bsp_wdg_init(void)
{
    HAL_StatusTypeDef status;

    if (s_init_result != ERR_NOT_READY) return s_init_result;

    /* 硬件自动启动模式还要求 Boot 全程照管；本接口不改写 Option Bytes。 */
    if ((FLASH->OPTCR & FLASH_OPTCR_WDG_SW) == 0u) return ERR_NOT_SUPPORT;

    /* HAL 会先启动 IWDG，再等待配置生效；失败后也可能已无法停止。 */
    status = HAL_IWDG_Init(&s_iwdg);
    if (status == HAL_OK) s_init_result = ERR_OK;
    else if (status == HAL_TIMEOUT) s_init_result = ERR_TIMEOUT;
    else s_init_result = ERR_HW;

    return s_init_result;
}

int bsp_wdg_get_timeout_ms(uint32_t *timeout_ms)
{
    uint32_t divider;

    if (!timeout_ms) return ERR_PARAM;

    /* F4 PR 的合法编码依次对应 4、8、16、32、64、128、256 分频。 */
    divider = 4u << s_iwdg.Init.Prescaler;
    *timeout_ms = ((s_iwdg.Init.Reload + 1u) * divider * 1000u) / WDG_LSI_MAX_HZ;
    return ERR_OK;
}

void bsp_wdg_feed(void)
{
    if (s_init_result == ERR_OK) __HAL_IWDG_RELOAD_COUNTER(&s_iwdg);
}
