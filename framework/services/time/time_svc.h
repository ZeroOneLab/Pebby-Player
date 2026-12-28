/**
 * @file    time_svc.h
 * @brief   时间服务 —— 真实时间 / Unix 时间戳 的统一入口
 *
 * 职责：
 *   - 真实时间（RTC）：日期/时间/星期 读写
 *   - Unix 时间戳：网络时间同步（HTTP/NTP）
 *   - 互斥锁保护 RTC 并发访问
 *
 * 数据约定：
 *   - BSP 层以 epoch 秒为原语（bsp_rtc），日期/时间换算全部在 Service 层
 *   - 时间参数使用 uint8_t（0-23/0-59/0-59），日期年份使用 uint16_t（2000-2099）
 *   - epoch 范围为 946684800~4102444799；不接受闰秒或不存在的公历日期
 *   - 星期由日期软件计算，不依赖硬件
 */

#ifndef TIME_SVC_H
#define TIME_SVC_H

#include <stdint.h>

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   初始化时间服务：RTC 就绪（写入默认时间）+ 创建互斥锁
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_NO_MEM   互斥锁创建失败
 * @retval  ERR_PARAM    RTC 默认时间参数非法
 * @retval  ERR_TIMEOUT  RTC 起振超时
 */
int time_svc_init(void);

/* ================================================================
 *  真实时间（RTC 来源）
 * ================================================================ */

/**
 * @brief   读取当前真实时间
 * @param   [out] hours:   小时（0-23）
 * @param   [out] minutes: 分钟（0-59）
 * @param   [out] seconds: 秒（0-59）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 * @retval  ERR_TIMEOUT  互斥锁超时
 * @retval  ERR_NOT_READY 服务未初始化
 */
int time_svc_get_time(uint8_t *hours, uint8_t *minutes, uint8_t *seconds);

/**
 * @brief   设置当前真实时间
 * @param   [in] hours:   小时（0-23）
 * @param   [in] minutes: 分钟（0-59）
 * @param   [in] seconds: 秒（0-59）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    时分秒越界，不修改 RTC
 * @retval  ERR_NOT_READY 服务未初始化
 * @retval  ERR_TIMEOUT  互斥锁超时
 * @retval  ERR_HW       RTC 读取或写入失败
 */
int time_svc_set_time(uint8_t hours, uint8_t minutes, uint8_t seconds);

/**
 * @brief   读取当前真实日期（星期由日期计算）
 * @param   [out] year:    完整年份（如 2026）
 * @param   [out] month:   月（1-12）
 * @param   [out] day:     日（1-31）
 * @param   [out] weekday: 星期（1=周一 ... 7=周日）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 * @retval  ERR_TIMEOUT  互斥锁超时
 * @retval  ERR_NOT_READY 服务未初始化
 */
int time_svc_get_date(uint16_t *year, uint8_t *month, uint8_t *day, uint8_t *weekday);

/** 返回指定年月的天数，月份无效时返回 0。 */
uint8_t time_svc_month_days(uint16_t year, uint8_t month);

/**
 * @brief   设置当前真实日期（星期由日期自动计算）
 * @param   [in] year:    完整年份（2000-2099）
 * @param   [in] month:   月（1-12）
 * @param   [in] day:     日（1 至当月天数，包含闰年校验）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    日期越界或不存在，不修改 RTC
 * @retval  ERR_NOT_READY 服务未初始化
 * @retval  ERR_TIMEOUT  互斥锁超时
 * @retval  ERR_HW       RTC 读取或写入失败
 */
int time_svc_set_date(uint16_t year, uint8_t month, uint8_t day);

#define TIME_YEAR_MIN     2000u
#define TIME_YEAR_MAX     2099u

typedef struct {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    uint8_t weekday;  /**< 按日期计算，周一为 1，周日为 7 */
} time_calendar_t;

typedef enum {
    TIME_FIELD_YEAR, TIME_FIELD_MONTH, TIME_FIELD_DAY,
    TIME_FIELD_HOUR, TIME_FIELD_MINUTE, TIME_FIELD_SECOND,
    TIME_FIELD_COUNT
} time_field_t;

#define TIME_FIELD_BIT(field) (1u << (field))

/** 从同一个 RTC 时间戳取得年月日、时分秒和星期。 */
int time_svc_get_calendar(time_calendar_t *calendar);

/** 在内存中合并编辑值。切到短月时显示该月最后一天，保留原始草稿。 */
int time_svc_merge_calendar(time_calendar_t *calendar, const time_calendar_t *edit, uint8_t fields);

/** 在同一次加锁期间读改写 RTC，只有 changed 标记的字段采用编辑值。 */
int time_svc_update_calendar(const time_calendar_t *calendar, uint8_t changed);

/* ================================================================
 *  Unix 时间戳（HTTP 鉴权 / 网络时间同步）
 * ================================================================ */

/**
 * @brief   读取当前 Unix epoch 时间戳（基于 RTC）
 * @param   [out] out_epoch: Unix 时间戳（秒；仅成功时写入）
 * @retval  ERR_OK        成功
 * @retval  ERR_PARAM     输出指针为空
 * @retval  ERR_NOT_READY 服务未初始化
 * @retval  ERR_TIMEOUT   互斥锁超时
 */
int time_svc_get_epoch(uint32_t *out_epoch);

/**
 * @brief   设置当前 Unix epoch 时间戳
 * @param   [in] epoch: Unix 秒，范围 946684800~4102444799（2000~2099 年）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    epoch 超出支持范围，不修改 RTC
 * @retval  ERR_NOT_READY 服务未初始化
 * @retval  ERR_TIMEOUT  互斥锁超时
 * @retval  ERR_HW       RTC 写入失败
 */
int time_svc_set_epoch(uint32_t epoch);

/** @brief 设置每日闹钟并查询一次到点事件。 */
int time_svc_set_daily_alarm(uint16_t minute, uint8_t enabled);
uint8_t time_svc_take_alarm(void);
int time_svc_stop(uint16_t max_ms, uint8_t *key_wake);

#endif /* TIME_SVC_H */
