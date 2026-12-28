/**
 * @file    time_svc.c
 * @brief   时间服务实现 —— 互斥锁保护 + epoch 换算 + 日期/时间/星期读写
 */

#include "time_svc.h"

#define LOG_TAG "time_svc"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "app_config.h"
#include "bsp_rtc.h"
#include "bsp_system.h"
#include "os_svc.h"

#if APP_TIME_EN && (APP_TIME_DEFAULT_EPOCH < BSP_RTC_EPOCH_MIN || APP_TIME_DEFAULT_EPOCH > BSP_RTC_EPOCH_MAX)
#error "APP_TIME_DEFAULT_EPOCH must fit the RTC calendar"
#endif

/* ================================================================
 *  可调参数
 * ================================================================ */

#define TIME_MUTEX_TIMEOUT_MS  100u   /**< 互斥锁等待超时（ms） */
#define TIME_HOUR_MAX          23u    /**< 24 小时制最大小时    */
#define TIME_MINUTE_MAX        59u    /**< 每小时最大分钟       */
#define TIME_SECOND_MAX        59u    /**< 每分钟最大秒数       */

/* ================================================================
 *  静态变量
 * ================================================================ */

static os_mutex_handle_t s_mutex;   /**< RTC 访问互斥锁 */

int time_svc_set_daily_alarm(uint16_t minute, uint8_t enabled)
{
    int rc;

    if (!s_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    rc = bsp_rtc_set_daily_alarm(minute, enabled);
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

uint8_t time_svc_take_alarm(void)
{
    return bsp_rtc_take_alarm();
}

int time_svc_stop(uint16_t max_ms, uint8_t *key_wake)
{
    int rc;

    if (!s_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(s_mutex, OS_NO_WAIT);
    if (rc != ERR_OK) return rc;
    rc = bsp_system_stop(max_ms, key_wake);
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* ================================================================
 *  内部辅助 —— epoch / 日期 互转
 * ================================================================ */

/* 判断闰年 */
static uint8_t is_leap_year(uint16_t year)
{
    return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 1 : 0;
}

/* 软件计算星期（Zeller 公式；返回值 1=周一 ... 7=周日） */
static uint8_t calc_weekday(uint16_t year, uint8_t month, uint8_t day)
{
    uint16_t y = year;
    uint8_t  m = month;

    if (m < 3) {
        m += 12;
        y -= 1;
    }

    uint16_t K = (uint16_t)(y % 100);
    uint16_t J = (uint16_t)(y / 100);
    uint8_t  h = (uint8_t)((day + (13 * (m + 1)) / 5 + K + K / 4 + J / 4 + 5 * J) % 7);

    return (uint8_t)(((h + 5) % 7) + 1);
}

/* 每月天数（非闰年，1 月 = index 0） */
static const uint8_t s_days_in_month[] = {
    31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
};

/* Unix epoch 秒 → 日期 + 时间（7 个输出分量） */
static void epoch_to_date(uint32_t epoch,
                          uint16_t *year, uint8_t *month, uint8_t *day,
                          uint8_t *hours, uint8_t *minutes, uint8_t *seconds)
{
    uint32_t days = epoch / 86400u;
    uint32_t remaining = epoch % 86400u;

    *hours   = (uint8_t)(remaining / 3600u);
    *minutes = (uint8_t)((remaining % 3600u) / 60u);
    *seconds = (uint8_t)(remaining % 60u);

    uint16_t y = 1970;
    while (1) {
        uint16_t days_in_year = is_leap_year(y) ? 366u : 365u;
        if (days < days_in_year) break;
        days -= days_in_year;
        y++;
    }
    *year = y;

    uint8_t m = 0;
    while (1) {
        uint8_t dim = s_days_in_month[m];
        if (m == 1 && is_leap_year(y)) dim = 29;
        if (days < dim) break;
        days -= dim;
        m++;
    }
    *month = m + 1;
    *day   = (uint8_t)(days + 1);
}

/* 日期 + 时间 → Unix epoch 秒 */
static uint32_t date_to_epoch(uint16_t year, uint8_t month, uint8_t day,
                              uint8_t hours, uint8_t minutes, uint8_t seconds)
{
    uint32_t days = 0;

    /* 累计整年天数 */
    for (uint16_t y = 1970; y < year; y++) {
        days += is_leap_year(y) ? 366u : 365u;
    }

    /* 累计整月天数 */
    for (uint8_t m = 0; m < (month - 1); m++) {
        days += s_days_in_month[m];
        if (m == 1 && is_leap_year(year)) days += 1;
    }

    days += day - 1;

    return (uint32_t)(days * 86400ul + (uint32_t)hours * 3600u
                      + (uint32_t)minutes * 60u + seconds);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化：RTC 就绪（写入默认时间）+ 创建互斥锁 */
int time_svc_init(void)
{
    if (s_mutex) {
        LOG_W("already initialized");
        return ERR_OK;
    }

    int ret = bsp_rtc_init(APP_TIME_DEFAULT_EPOCH);
    if (ret != ERR_OK) {
        LOG_E("bsp_rtc_init failed: %d", ret);
        return ret;
    }

    s_mutex = os_svc_mutex_create();
    if (!s_mutex) {
        LOG_E("mutex create failed");
        return ERR_NO_MEM;
    }

    LOG_I("time service started");
    return ERR_OK;
}

/* ── 真实时间 ── */

/* 读取真实时间：锁内读 epoch 再换算为时分秒 */
int time_svc_get_time(uint8_t *hours, uint8_t *minutes, uint8_t *seconds)
{
    uint32_t epoch;
    uint16_t year;
    uint8_t month, day;
    int ret;

    if (!hours || !minutes || !seconds) return ERR_PARAM;
    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) {
        epoch_to_date(epoch, &year, &month, &day, hours, minutes, seconds);
    }

    os_svc_mutex_unlock(s_mutex);
    return ret;
}

/* 设置真实时间：保留当前日期，替换时分秒后回写 epoch */
int time_svc_set_time(uint8_t hours, uint8_t minutes, uint8_t seconds)
{
    uint32_t epoch;
    uint16_t year;
    uint8_t month, day, cur_h, cur_m, cur_s;
    int ret;

    if (hours > TIME_HOUR_MAX || minutes > TIME_MINUTE_MAX || seconds > TIME_SECOND_MAX) return ERR_PARAM;
    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) {
        epoch_to_date(epoch, &year, &month, &day, &cur_h, &cur_m, &cur_s);
        epoch = date_to_epoch(year, month, day, hours, minutes, seconds);
        ret = bsp_rtc_set_epoch(epoch);
    }

    os_svc_mutex_unlock(s_mutex);
    return ret;
}

/* 读取真实日期与星期 */
int time_svc_get_date(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *weekday)
{
    uint32_t epoch;
    uint8_t h, m, s;
    int ret;

    if (!year || !month || !day || !weekday) return ERR_PARAM;
    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) {
        epoch_to_date(epoch, year, month, day, &h, &m, &s);
        *weekday = calc_weekday(*year, *month, *day);
    }

    os_svc_mutex_unlock(s_mutex);
    return ret;
}

uint8_t time_svc_month_days(uint16_t year, uint8_t month)
{
    if (month < 1u || month > sizeof(s_days_in_month)) return 0u;
    return s_days_in_month[month - 1u] + (month == 2u && is_leap_year(year));
}

/* 设置真实日期：保留当前时间，替换年月日后回写 epoch */
int time_svc_set_date(uint16_t year, uint8_t month, uint8_t day)
{
    uint32_t epoch;
    uint16_t cur_year;
    uint8_t cur_month, cur_day, h, m, s;
    uint8_t days_in_month;
    int ret;

    if (year < TIME_YEAR_MIN || year > TIME_YEAR_MAX) return ERR_PARAM;
    days_in_month = time_svc_month_days(year, month);
    if (day < 1u || day > days_in_month) return ERR_PARAM;
    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) {
        epoch_to_date(epoch, &cur_year, &cur_month, &cur_day, &h, &m, &s);
        epoch = date_to_epoch(year, month, day, h, m, s);
        ret = bsp_rtc_set_epoch(epoch);
    }

    os_svc_mutex_unlock(s_mutex);
    return ret;
}

static void calendar_from_epoch(uint32_t epoch, time_calendar_t *calendar)
{
    epoch_to_date(epoch, &calendar->year, &calendar->month, &calendar->day,
                  &calendar->hour, &calendar->minute, &calendar->second);
    calendar->weekday = calc_weekday(calendar->year, calendar->month, calendar->day);
}

/* 预览和保存共用合并规则。草稿中的日可以是 31，落到二月时只取当月有效日。 */
int time_svc_merge_calendar(time_calendar_t *calendar, const time_calendar_t *edit, uint8_t fields)
{
    time_calendar_t now;
    uint8_t last;

    if (!calendar || !edit || fields >= TIME_FIELD_BIT(TIME_FIELD_COUNT)) return ERR_PARAM;
    now = *calendar;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_YEAR))   now.year = edit->year;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_MONTH))  now.month = edit->month;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_DAY))    now.day = edit->day;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_HOUR))   now.hour = edit->hour;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_MINUTE)) now.minute = edit->minute;
    if (fields & TIME_FIELD_BIT(TIME_FIELD_SECOND)) now.second = edit->second;

    last = time_svc_month_days(now.year, now.month);
    if (now.year < TIME_YEAR_MIN || now.year > TIME_YEAR_MAX || !last || !now.day || now.day > 31u ||
        now.hour > TIME_HOUR_MAX || now.minute > TIME_MINUTE_MAX || now.second > TIME_SECOND_MAX)
        return ERR_PARAM;
    if (now.day > last) now.day = last;
    now.weekday = calc_weekday(now.year, now.month, now.day);
    *calendar = now;
    return ERR_OK;
}

int time_svc_get_calendar(time_calendar_t *calendar)
{
    uint32_t epoch;
    int ret;

    if (!calendar) return ERR_PARAM;
    ret = time_svc_get_epoch(&epoch);
    if (ret == ERR_OK) calendar_from_epoch(epoch, calendar);
    return ret;
}

int time_svc_update_calendar(const time_calendar_t *calendar, uint8_t changed)
{
    uint32_t epoch;
    time_calendar_t merged;
    int ret;

    if (!calendar) return ERR_PARAM;
    if (!changed) return ERR_OK;
    if (!s_mutex) return ERR_NOT_READY;
    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;
    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) {
        calendar_from_epoch(epoch, &merged);
        ret = time_svc_merge_calendar(&merged, calendar, changed);
        /* 若确认瞬间跨月，拒绝悄悄改写用户明确指定的日期。 */
        if (ret == ERR_OK && (changed & TIME_FIELD_BIT(TIME_FIELD_DAY)) &&
            merged.day != calendar->day) ret = ERR_PARAM;
    }
    if (ret == ERR_OK) {
        uint32_t updated = date_to_epoch(merged.year, merged.month, merged.day,
                                         merged.hour, merged.minute, merged.second);
        if (updated != epoch) ret = bsp_rtc_set_epoch(updated);
    }
    os_svc_mutex_unlock(s_mutex);
    return ret;
}

/* ── Unix 时间戳 ── */

/* 读取 Unix 时间戳，仅在成功时更新输出 */
int time_svc_get_epoch(uint32_t *out_epoch)
{
    uint32_t epoch = 0;
    int ret;

    if (!out_epoch) return ERR_PARAM;
    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_get_epoch(&epoch);
    if (ret == ERR_OK) *out_epoch = epoch;

    os_svc_mutex_unlock(s_mutex);
    return ret;
}

/* 设置 Unix 时间戳（网络时间同步入口） */
int time_svc_set_epoch(uint32_t epoch)
{
    uint16_t year;
    uint8_t month, day, h, m, s;
    int ret;

    if (!s_mutex) return ERR_NOT_READY;

    ret = os_svc_mutex_lock(s_mutex, TIME_MUTEX_TIMEOUT_MS);
    if (ret != ERR_OK) return ERR_TIMEOUT;

    ret = bsp_rtc_set_epoch(epoch);

    os_svc_mutex_unlock(s_mutex);

    if (ret == ERR_OK) {
        epoch_to_date(epoch, &year, &month, &day, &h, &m, &s);
        LOG_I("time synced: %04u-%02u-%02u %02u:%02u:%02u",
              year, month, day, h, m, s);
    }

    return ret;
}
