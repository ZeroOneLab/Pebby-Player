/**
 * @file    bsp_rtc.c
 * @brief   BSP 层 RTC 实现（STM32F401RE / HAL）—— epoch 秒原语
 *
 * F401 的 RTC 是「日历型」外设（TR/DR 存 BCD 日期时间，无 32 位自由计数器），
 * 本层完成 epoch 与 RTC 日历换算，并管理闹钟 A 和 Stop 唤醒定时器。
 *
 * 时钟链路：LSE 32.768kHz → 异步分频 127 / 同步分频 255
 *           → (127+1) × (255+1) = 32768 → 1Hz 日历节拍
 *
 * 首次上电检测封装在 init 内部：备份寄存器 magic 不匹配（备份域掉电丢失，
 * 如未接 VBAT 或首次烧录）时，重新配置 LSE + RTC 时钟源，写入传入的默认 epoch
 * 并回写 magic；magic 匹配则不动日历，RTC 继续走时。
 *
 * 年份约定：HAL 日历只存 2 位年份，基准 2000（支持 2000~2099）。
 */

#include "bsp_rtc.h"

#include "error_code.h"
#include "common.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  可调参数（硬件事实）
 * ================================================================ */

#define RTC_BKP_REG         RTC_BKP_DR0     /**< 备份寄存器：日历有效标记      */
#define RTC_BKP_MAGIC       0xA5A5u         /**< 备份寄存器 magic 值           */
#define RTC_ASYNC_PREDIV    127u            /**< 异步分频（+1）× 同步分频（+1）= 32768 */
#define RTC_SYNC_PREDIV     255u            /**< 同步分频                      */
#define RTC_YEAR_BASE       2000u           /**< 日历 2 位年份基准             */

/* ================================================================
 *  内部状态
 * ================================================================ */

static RTC_HandleTypeDef s_hrtc;    /**< HAL 句柄（芯片仅一路 RTC，无需配置表） */
static volatile uint8_t s_alarm_pending;
static uint8_t           s_ready;   /**< 已初始化标志                          */

/* ================================================================
 *  内部辅助 —— epoch / 日历 互转
 *
 *  换算用 Howard Hinnant 的 civil_from_days / days_from_civil（全整数，无查表），
 *  与 time_svc 的 epoch 语义一致：Unix epoch 秒，1970-01-01 00:00:00 = 0。
 * ================================================================ */

/* 公历日期 → Unix 天数 */
static uint32_t days_from_civil(uint32_t y, uint32_t m, uint32_t d)
{
    uint32_t yy  = y - ((m <= 2u) ? 1u : 0u);
    uint32_t era = yy / 400u;
    uint32_t yoe = yy - era * 400u;
    uint32_t mp  = (m > 2u) ? (m - 3u) : (m + 9u);
    uint32_t doy = (153u * mp + 2u) / 5u + d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;

    return era * 146097u + doe - 719468u;
}

/* Unix 天数 → 公历日期 */
static void civil_from_days(uint32_t days, uint32_t *y, uint32_t *m, uint32_t *d)
{
    uint32_t z   = days + 719468u;
    uint32_t era = z / 146097u;
    uint32_t doe = z - era * 146097u;
    uint32_t yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    uint32_t yy  = yoe + era * 400u;
    uint32_t doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    uint32_t mp  = (5u * doy + 2u) / 153u;
    uint32_t dd  = doy - (153u * mp + 2u) / 5u + 1u;
    uint32_t mm  = (mp < 10u) ? (mp + 3u) : (mp - 9u);

    yy += ((mm <= 2u) ? 1u : 0u);

    *y = yy;
    *m = mm;
    *d = dd;
}

/* 日历 → epoch 秒 */
static uint32_t rtc_cal_to_epoch(const RTC_DateTypeDef *d, const RTC_TimeTypeDef *t)
{
    uint32_t days = days_from_civil((uint32_t)d->Year + RTC_YEAR_BASE,
                                    (uint32_t)d->Month, (uint32_t)d->Date);

    return days * 86400u + (uint32_t)t->Hours * 3600u
           + (uint32_t)t->Minutes * 60u + (uint32_t)t->Seconds;
}

/* epoch 秒 → 日历 */
static void rtc_epoch_to_cal(uint32_t epoch, RTC_DateTypeDef *d, RTC_TimeTypeDef *t)
{
    uint32_t days = epoch / 86400u;
    uint32_t rem  = epoch % 86400u;
    uint32_t y, m, dd;

    civil_from_days(days, &y, &m, &dd);

    t->Hours   = (uint8_t)(rem / 3600u);
    t->Minutes = (uint8_t)((rem % 3600u) / 60u);
    t->Seconds = (uint8_t)(rem % 60u);

    d->Year  = (uint8_t)(y - RTC_YEAR_BASE);
    d->Month = (uint8_t)m;
    d->Date  = (uint8_t)dd;
    /* 1970-01-01 为周四；HAL 星期取值 1=周一 … 7=周日 */
    d->WeekDay = (uint8_t)(((days + 3u) % 7u) + 1u);
}

/* 读日历：HAL 要求先 GetTime 再 GetDate，成对读取才是一致快照 */
static int rtc_read_epoch(uint32_t *epoch)
{
    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef d = {0};

    if (HAL_RTC_GetTime(&s_hrtc, &t, RTC_FORMAT_BIN) != HAL_OK) return ERR_HW;
    if (HAL_RTC_GetDate(&s_hrtc, &d, RTC_FORMAT_BIN) != HAL_OK) return ERR_HW;

    *epoch = rtc_cal_to_epoch(&d, &t);
    return ERR_OK;
}

/* 写日历：HAL 要求先 SetTime 再 SetDate（解锁 / 锁定影子寄存器） */
static int rtc_write_epoch(uint32_t epoch)
{
    RTC_TimeTypeDef t = {0};
    RTC_DateTypeDef d = {0};

    if (epoch < BSP_RTC_EPOCH_MIN || epoch > BSP_RTC_EPOCH_MAX) return ERR_PARAM;

    rtc_epoch_to_cal(epoch, &d, &t);

    if (HAL_RTC_SetTime(&s_hrtc, &t, RTC_FORMAT_BIN) != HAL_OK) return ERR_HW;
    if (HAL_RTC_SetDate(&s_hrtc, &d, RTC_FORMAT_BIN) != HAL_OK) return ERR_HW;

    return ERR_OK;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_rtc_init(uint32_t default_epoch)
{
    RCC_OscInitTypeDef       osc  = {0};
    RCC_PeriphCLKInitTypeDef pclk = {0};
    uint8_t                  first_boot;

    if (default_epoch < BSP_RTC_EPOCH_MIN || default_epoch > BSP_RTC_EPOCH_MAX) return ERR_PARAM;

    if (s_ready) return ERR_OK;

    /* ── 备份域访问：RTC 与备份寄存器写保护由 PWR 的 DBP 位控制 ── */
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();

    s_hrtc.Instance = RTC;

    /* 备份寄存器 magic 不匹配 = 备份域掉电丢失（未接 VBAT / 首次烧录） */
    first_boot = (HAL_RTCEx_BKUPRead(&s_hrtc, RTC_BKP_REG) != RTC_BKP_MAGIC) ? 1u : 0u;

    if (first_boot) {
        /* ── LSE 起振（外部 32.768kHz；等待时长由 HAL 的 LSE 超时保护） ── */
        osc.OscillatorType = RCC_OSCILLATORTYPE_LSE;
        osc.LSEState       = RCC_LSE_ON;
        osc.PLL.PLLState   = RCC_PLL_NONE;
        if (HAL_RCC_OscConfig(&osc) != HAL_OK) return ERR_TIMEOUT;

        /* ── RTC 时钟源 = LSE；RTCSEL 仅在备份域复位后可写，故只在本分支配置 ── */
        pclk.PeriphClockSelection = RCC_PERIPHCLK_RTC;
        pclk.RTCClockSelection    = RCC_RTCCLKSOURCE_LSE;
        if (HAL_RCCEx_PeriphCLKConfig(&pclk) != HAL_OK) return ERR_HW;

        /* 本工程 HAL_RTC_MspInit 为空，RTCEN 须自行使能 */
        __HAL_RCC_RTC_ENABLE();
    }

    /* ── 24 小时制 + 127/255 分频（1Hz）；
     *    HAL_RTC_Init 内部按 ISR.INITS 判断：日历已初始化时整段跳过，
     *    因此每次上电调用都不会破坏正在走的日历 ── */
    s_hrtc.Init.HourFormat     = RTC_HOURFORMAT_24;
    s_hrtc.Init.AsynchPrediv   = RTC_ASYNC_PREDIV;
    s_hrtc.Init.SynchPrediv    = RTC_SYNC_PREDIV;
    s_hrtc.Init.OutPut         = RTC_OUTPUT_DISABLE;
    s_hrtc.Init.OutPutPolarity = RTC_OUTPUT_POLARITY_HIGH;
    s_hrtc.Init.OutPutType     = RTC_OUTPUT_TYPE_OPENDRAIN;
    if (HAL_RTC_Init(&s_hrtc) != HAL_OK) return ERR_HW;

    s_ready = 1u;

    if (first_boot) {
        int ret = rtc_write_epoch(default_epoch);

        if (ret != ERR_OK) {
            s_ready = 0u;
            return ret;
        }

        HAL_RTCEx_BKUPWrite(&s_hrtc, RTC_BKP_REG, RTC_BKP_MAGIC);
    }

    return ERR_OK;
}

int bsp_rtc_get_epoch(uint32_t *epoch)
{
    if (epoch == NULL) return ERR_PARAM;
    if (!s_ready) return ERR_NOT_READY;

    return rtc_read_epoch(epoch);
}

int bsp_rtc_set_epoch(uint32_t epoch)
{
    if (!s_ready) return ERR_NOT_READY;

    return rtc_write_epoch(epoch);
}

int bsp_rtc_set_daily_alarm(uint16_t minute, uint8_t enabled)
{
    RTC_AlarmTypeDef alarm = {0};

    if (!s_ready) return ERR_NOT_READY;
    if (minute >= 1440u) return ERR_PARAM;
    HAL_NVIC_DisableIRQ(RTC_Alarm_IRQn);
    if (HAL_RTC_DeactivateAlarm(&s_hrtc, RTC_ALARM_A) != HAL_OK) {
        HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
        return ERR_HW;
    }
    __HAL_RTC_ALARM_CLEAR_FLAG(&s_hrtc, RTC_FLAG_ALRAF);
    __HAL_RTC_ALARM_EXTI_CLEAR_FLAG();
    HAL_NVIC_ClearPendingIRQ(RTC_Alarm_IRQn);
    s_alarm_pending = 0u;
    if (!enabled) return ERR_OK;

    alarm.Alarm = RTC_ALARM_A;
    alarm.AlarmTime.Hours = (uint8_t)(minute / 60u);
    alarm.AlarmTime.Minutes = (uint8_t)(minute % 60u);
    alarm.AlarmMask = RTC_ALARMMASK_DATEWEEKDAY;
    alarm.AlarmSubSecondMask = RTC_ALARMSUBSECONDMASK_ALL;
    alarm.AlarmDateWeekDaySel = RTC_ALARMDATEWEEKDAYSEL_DATE;
    alarm.AlarmDateWeekDay = 1u;
    if (HAL_RTC_SetAlarm_IT(&s_hrtc, &alarm, RTC_FORMAT_BIN) != HAL_OK) return ERR_HW;
    HAL_NVIC_SetPriority(RTC_Alarm_IRQn, 6u, 0u);
    HAL_NVIC_EnableIRQ(RTC_Alarm_IRQn);
    return ERR_OK;
}

uint8_t bsp_rtc_take_alarm(void)
{
    uint32_t mask = __get_PRIMASK();
    uint8_t pending;

    __disable_irq();
    pending = s_alarm_pending;
    s_alarm_pending = 0u;
    __set_PRIMASK(mask);
    return pending;
}

void RTC_Alarm_IRQHandler(void)
{
    HAL_RTC_AlarmIRQHandler(&s_hrtc);
}

void HAL_RTC_AlarmAEventCallback(RTC_HandleTypeDef *hrtc)
{
    if (hrtc == &s_hrtc) s_alarm_pending = 1u;
}

int bsp_rtc_set_wake_timer(uint16_t ms)
{
    uint32_t ticks = ((uint32_t)ms * 2048u + 999u) / 1000u;

    if (!s_ready) return ERR_NOT_READY;
    if (!ticks || ticks > 65536u) return ERR_PARAM;
    HAL_NVIC_SetPriority(RTC_WKUP_IRQn, 6u, 0u);
    HAL_NVIC_ClearPendingIRQ(RTC_WKUP_IRQn);
    HAL_NVIC_EnableIRQ(RTC_WKUP_IRQn);
    if (HAL_RTCEx_SetWakeUpTimer_IT(&s_hrtc, ticks - 1u, RTC_WAKEUPCLOCK_RTCCLK_DIV16) == HAL_OK)
        return ERR_OK;
    bsp_rtc_clear_wake_timer();
    return ERR_HW;
}

void bsp_rtc_clear_wake_timer(void)
{
    HAL_NVIC_DisableIRQ(RTC_WKUP_IRQn);
    (void)HAL_RTCEx_DeactivateWakeUpTimer(&s_hrtc);
    __HAL_RTC_WAKEUPTIMER_EXTI_CLEAR_FLAG();
    HAL_NVIC_ClearPendingIRQ(RTC_WKUP_IRQn);
}

void RTC_WKUP_IRQHandler(void)
{
    HAL_RTCEx_WakeUpTimerIRQHandler(&s_hrtc);
}

/* RTC 以 256Hz 标记经过时间。读取日期释放 RTC 日历影子寄存器。 */
uint16_t bsp_rtc_cycle_stamp(void)
{
    RTC_TimeTypeDef time;
    RTC_DateTypeDef date;

    HAL_RTC_GetTime(&s_hrtc, &time, RTC_FORMAT_BIN);
    HAL_RTC_GetDate(&s_hrtc, &date, RTC_FORMAT_BIN);
    return (uint16_t)((uint32_t)time.Seconds * 256u + RTC_SYNC_PREDIV - time.SubSeconds);
}
