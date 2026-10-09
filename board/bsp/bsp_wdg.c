/**
 * @file    bsp_wdg.c
 * @brief   BSP 层独立看门狗实现 —— STM32F103 标准外设库（SPL）
 *
 * 超时由配置表内的分频系数（预分频档 + 重载值）决定，不出现时间字面量：
 *   LSI 40kHz / 256 = 156.25Hz，5s 需求 → 156.25 × 5 ≈ 781
 *   实际超时 = 781 × 256 × 1000 / 40000 ≈ 4998ms
 */

#include "bsp_wdg.h"

#define LOG_TAG "bsp_wdg"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "stm32f10x.h"
#include "stm32f10x_iwdg.h"

/* ================================================================
 *  配置
 * ================================================================ */

#define LSI_NOMINAL_HZ   40000u  /**< LSI 标称频率（Hz） */

typedef struct {
    uint8_t  prescaler;   /**< IWDG 预分频档 */
    uint16_t reload;      /**< 重载值  */
} wdg_cfg_t;

static const wdg_cfg_t s_cfg = {
    .prescaler = IWDG_Prescaler_256,
    .reload    = 781u,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_wdg_init(void)
{
    uint32_t timeout_ms = 0;

    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(s_cfg.prescaler);
    IWDG_SetReload(s_cfg.reload);
    IWDG_ReloadCounter();
    IWDG_Enable();

    bsp_wdg_get_timeout_ms(&timeout_ms);
    LOG_I("iwdg started, timeout=%lums", (unsigned long)timeout_ms);
    return ERR_OK;
}

int bsp_wdg_get_timeout_ms(uint32_t *timeout_ms)
{
    uint32_t divider;

    if (!timeout_ms) return ERR_PARAM;

    /* 预分频档 4/8/.../256 对应码值 0/1/.../6 → 分频比 = 4 << 码值 */
    divider = 4u << (uint32_t)(s_cfg.prescaler & 0x07u);
    *timeout_ms = (uint32_t)(((uint64_t)s_cfg.reload * divider * 1000u) / LSI_NOMINAL_HZ);
    return ERR_OK;
}

void bsp_wdg_feed(void)
{
    IWDG_ReloadCounter();
}
