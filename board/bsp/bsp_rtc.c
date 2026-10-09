/**
 * @file    bsp_rtc.c
 * @brief   BSP 层 RTC 实现 —— STM32F103 标准外设库（SPL）
 *
 * RTC 计数器即 epoch 秒（LSE 32.768kHz / 预分频 32767 → 1Hz）。
 * 首次上电检测封装在 init 内部：备份寄存器 magic 不匹配（备份域掉电丢失）
 * 时，将计数器初始化为传入的默认 epoch 并回写 magic。
 */

#include "bsp_rtc.h"

#define LOG_TAG "bsp_rtc"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_pwr.h"
#include "stm32f10x_bkp.h"
#include "stm32f10x_rtc.h"

#include "bsp_delay.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define RTC_BKP_DR           BKP_DR1     /**< 备份寄存器：RTC 有效标记 */
#define RTC_BKP_MAGIC        0xA5A5u     /**< 备份寄存器 magic 值       */
#define RTC_PRESCALER        32767u      /**< LSE 32.768kHz 分频 → 1Hz */
#define RTC_LSE_TIMEOUT_MS   2000u       /**< LSE 起振等待超时（ms）    */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 等待 LSE 起振（1ms 轮询，超时返回错误） */
static int rtc_wait_lse_ready(void)
{
    uint32_t i;

    for (i = 0; i < RTC_LSE_TIMEOUT_MS; i++) {
        if (RCC_GetFlagStatus(RCC_FLAG_LSERDY) == SET) {
            return ERR_OK;
        }
        bsp_delay_ms(1);
    }

    return ERR_TIMEOUT;
}

/* 读取 RTC 计数器：1Hz 递增存在进位窗口，读两次一致才返回 */
static uint32_t rtc_read_counter(void)
{
    uint32_t v1;
    uint32_t v2;

    do {
        v1 = RTC_GetCounter();
        v2 = RTC_GetCounter();
    } while (v1 != v2);

    return v2;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_rtc_init(uint32_t default_epoch)
{
    /* 备份域访问使能（RTC/BKP 写保护由 PWR DBP 位控制） */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_PWR | RCC_APB1Periph_BKP, ENABLE);
    PWR_BackupAccessCmd(ENABLE);

    /* 已初始化过（RTC 时钟开启且 BKP magic 匹配）→ 仅等待同步后返回 */
    if (((RCC->BDCR & RCC_BDCR_RTCEN) != 0) &&
        (BKP_ReadBackupRegister(RTC_BKP_DR) == RTC_BKP_MAGIC)) {
        RTC_WaitForSynchro();
        return ERR_OK;
    }

    if (default_epoch == 0u) {
        LOG_E("default epoch invalid");
        return ERR_PARAM;
    }

    /* 首次上电：复位备份域，重新配置 LSE + RTC */
    RCC_BackupResetCmd(ENABLE);
    RCC_BackupResetCmd(DISABLE);

    RCC_LSEConfig(RCC_LSE_ON);
    if (rtc_wait_lse_ready() != ERR_OK) {
        LOG_E("lse start failed");
        return ERR_HW;
    }

    RCC_RTCCLKConfig(RCC_RTCCLKSource_LSE);
    RCC_RTCCLKCmd(ENABLE);

    RTC_WaitForSynchro();
    RTC_WaitForLastTask();
    RTC_SetPrescaler(RTC_PRESCALER);
    RTC_WaitForLastTask();
    RTC_SetCounter(default_epoch);
    RTC_WaitForLastTask();

    BKP_WriteBackupRegister(RTC_BKP_DR, RTC_BKP_MAGIC);

    LOG_I("rtc first boot, default epoch=%lu", (unsigned long)default_epoch);
    return ERR_OK;
}

int bsp_rtc_get_epoch(uint32_t *epoch)
{
    if (!epoch) return ERR_PARAM;

    *epoch = rtc_read_counter();
    return ERR_OK;
}

int bsp_rtc_set_epoch(uint32_t epoch)
{
    RTC_WaitForLastTask();
    RTC_SetCounter(epoch);
    RTC_WaitForLastTask();
    return ERR_OK;
}
