#include "sensor_svc.h"

#define LOG_TAG "sensor_svc"

#include "log_svc.h"
#include "os_svc.h"
#include "common.h"

/* ================================================================
 *  内部常量
 * ================================================================ */

#define SENSOR_SERVICE_MAX_SENSORS          4       /**< 最大传感器注册数，当前使用 2 个 */
#define SENSOR_TASK_STACK_WORDS             128u    /**< 任务栈 */
#define SENSOR_SERVICE_TICK_MS              100u    /**< 传感器轮询周期（ms）   */
#define SENSOR_SERVICE_RETRY_MAX_FACTOR     12u     /**< 失败退避上限因子：上限 = 正常周期 × 本值 */
#define SENSOR_SERVICE_LOCK_TIMEOUT_MS      1000u   /**< 服务锁等待上限（ms）：不被无限阻塞 */

/* ================================================================
 *  类型定义
 * ================================================================ */

typedef struct {
    sensor_dev_base_t  *sensor;
    uint32_t             period_ms;
    uint32_t             next_read_ms;
    sensor_dev_status_t  status;          /**< 当前状态（服务层管理） */
    uint8_t              fail_count;      /**< 连续失败次数（退避递增依据，成功清零） */
    uint8_t              max_fail_count;  /**< 进入 ERROR 的连续失败阈值 */
    uint32_t             last_read_ms;    /**< 最后一次成功读取的 tick */
    uint32_t             sample_sequence; /**< 成功采样序号，0 表示尚无采样 */
    uint32_t             last_error_ms;   /**< 进入 ERROR 的时间戳，0=未出错 */
    uint8_t              external;        /**< 1=外部驱动采样（服务只管生命周期），0=服务周期读取 */
    uint8_t              active;
} sensor_registration_t;

/* ================================================================
 *  静态状态
 * ================================================================ */

static sensor_registration_t s_registrations[SENSOR_SERVICE_MAX_SENSORS];
static os_mutex_handle_t     s_mutex;
static os_task_handle_t      s_task;
static uint8_t               s_initialized;

static void sensor_sample_completed(sensor_registration_t *r, uint32_t now)
{
    r->last_read_ms = now;
    if (++r->sample_sequence == 0u) r->sample_sequence = 1u;
}

/* ================================================================
 *  失败退避间隔计算
 * ================================================================ */

/**
 * @brief 计算失败恢复退避间隔（ms）
 *   - 退避 = 连续失败次数 × 正常周期，上限 = 周期 × SENSOR_SERVICE_RETRY_MAX_FACTOR（12）
 *     （GPS 2h：2h → 4h → ... → 24h 封顶；各传感器按自身周期等比）；
 *   - 达到上限后不再递增；成功一次即清零还原为正常周期。
 * @note 进入 ERROR 时 fail_count 已 ≥ max_fail_count，故首次恢复等待 ≥ max_fail × 周期；
 *       每次 reinit 失败 fail_count+1，退避随之递增。
 */
static uint32_t sensor_backoff_ms(uint32_t period_ms, uint8_t fail_count)
{
    uint32_t cap = period_ms * SENSOR_SERVICE_RETRY_MAX_FACTOR;
    uint32_t iv  = (uint32_t)fail_count * period_ms;
    return (iv > cap) ? cap : iv;
}

/* ================================================================
 *  传感器服务任务
 * ================================================================ */

static void sensor_service_task(void *arg)
{
    UNUSED(arg);

    uint32_t prev_wake = os_svc_get_tick_ms();

    while (1) {
        uint32_t now = os_svc_get_tick_ms();

        /* ── 全程持锁，直接操作注册表（短临界区；慢速/高频传感器应走 external 模式）── */
        os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);

        for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
            sensor_registration_t *r = &s_registrations[i];
            if (!r->active) continue;

            switch (r->status) {

            /* ── UNINITED：自动初始化 ── */
            case SENSOR_DEV_STAT_UNINITED: {
                int ret = sensor_dev_init(r->sensor);
                if (ret == ERR_OK) {
                    r->status     = SENSOR_DEV_STAT_READY;
                    r->fail_count = 0;
                    /* 首次读取按周期调度：init 成功后再等一个周期，
                       避免上电即读（如 GNSS 周期 2h 也应当 init 后 2h 才首次读取） */
                    r->next_read_ms = now + r->period_ms;
                    LOG_I("'%s' init OK", r->sensor->name);
                } else {
                    /* 与读取失败同语义：进 ERROR 时 fail_count 已达阈值，
                       首次恢复等待 = max_fail × 周期，避免下一个 tick 立刻重试 */
                    r->status        = SENSOR_DEV_STAT_ERROR;
                    r->fail_count    = r->max_fail_count;
                    r->last_error_ms = now;
                    LOG_W("'%s' init failed: %d", r->sensor->name, ret);
                }
                break;
            }

            /* ── ERROR：按退避间隔尝试重新 init（连续失败次数越多间隔越大）── */
            case SENSOR_DEV_STAT_ERROR: {
                uint32_t backoff = sensor_backoff_ms(r->period_ms, r->fail_count);
                if ((int32_t)(now - r->last_error_ms) >= (int32_t)backoff) {
                    int ret = sensor_dev_init(r->sensor);
                    if (ret == ERR_OK) {
                        r->status        = SENSOR_DEV_STAT_READY;
                        r->fail_count    = 0;
                        r->last_error_ms = 0;
                        LOG_I("'%s' recovered", r->sensor->name);
                    } else {
                        r->fail_count++;                 /* 仍未恢复：退避继续增大 */
                        r->last_error_ms = now;
                        LOG_W("'%s' recover init failed: %d", r->sensor->name, ret);
                    }
                }
                break;
            }

            /* ── READY：普通注册按周期读取；external 由外部驱动采样 ── */
            case SENSOR_DEV_STAT_READY:
                if (r->external)
                    break;   /* 采样由外部驱动负责，成败经 external_read_report 上报 */
                if ((int32_t)(now - r->next_read_ms) < 0)
                    break;

                if (sensor_dev_read(r->sensor) == ERR_OK) {
                    r->fail_count   = 0;                      /* 成功：重置退避 */
                    sensor_sample_completed(r, now);
                    r->next_read_ms = now + r->period_ms;    /* 还原正常周期 */
                } else {
                    r->fail_count++;                         /* 连续失败次数 +1 */
                    if (r->fail_count >= r->max_fail_count) {
                        sensor_dev_deinit(r->sensor);
                        r->status        = SENSOR_DEV_STAT_ERROR;
                        r->last_error_ms = now;
                        LOG_W("'%s' error after %u fails, deinited",
                              r->sensor->name, r->fail_count);
                    }
                    /* 重试阶段：未达阈值前保持正常周期连续重试（不拉长间隔）；
                       达阈值进 ERROR 后，由 ERROR 分支按退避间隔自动 reinit 恢复 */
                    r->next_read_ms = now + r->period_ms;
                }
                break;
            }
        }

        os_svc_mutex_unlock(s_mutex);

        os_svc_task_delay_until(&prev_wake, SENSOR_SERVICE_TICK_MS);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int sensor_svc_init(void)
{
    if (s_initialized) return ERR_OK;

    s_mutex = os_svc_mutex_create();
    if (!s_mutex) {
        LOG_E("mutex create failed");
        return ERR_NO_MEM;
    }

    s_task = os_svc_task_create("sensor_svc",
                                sensor_service_task,
                                NULL,
                                SENSOR_TASK_STACK_WORDS,
                                OS_PRIO_LOW);
    if (!s_task) {
        LOG_E("task create failed");
        return ERR_NO_MEM;
    }

    s_initialized = 1;

    LOG_I("init OK, task='%s' prio=%u stack=%u words",
          "sensor_svc",
          (unsigned int)OS_PRIO_LOW,
          SENSOR_TASK_STACK_WORDS);
    return ERR_OK;
}

int sensor_svc_register(sensor_dev_base_t *sensor, uint32_t period_ms,
                            uint8_t max_fail_count)
{
    LOG_ASSERT(sensor);

    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            os_svc_mutex_unlock(s_mutex);
            return ERR_EXIST;
        }
    }

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (!s_registrations[i].active) {
            s_registrations[i].sensor         = sensor;
            s_registrations[i].period_ms      = period_ms;
            s_registrations[i].next_read_ms   = os_svc_get_tick_ms();
            s_registrations[i].status         = SENSOR_DEV_STAT_UNINITED;
            s_registrations[i].fail_count     = 0;
            s_registrations[i].max_fail_count = max_fail_count;
            s_registrations[i].last_read_ms   = 0;
            s_registrations[i].sample_sequence = 0u;
            s_registrations[i].last_error_ms  = 0;
            s_registrations[i].active         = 1;
            os_svc_mutex_unlock(s_mutex);
            LOG_I("'%s' registered, period=%ums max_fail=%u",
                  sensor->name, period_ms, max_fail_count);
            return ERR_OK;
        }
    }

    os_svc_mutex_unlock(s_mutex);
    LOG_E("registration table full");
    return ERR_FULL;
}

int sensor_svc_register_external(sensor_dev_base_t *sensor, uint32_t retry_period_ms,
                                 uint8_t max_fail_count)
{
    LOG_ASSERT(sensor);

    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            os_svc_mutex_unlock(s_mutex);
            return ERR_EXIST;
        }
    }

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (!s_registrations[i].active) {
            s_registrations[i].sensor         = sensor;
            s_registrations[i].period_ms      = retry_period_ms;   /* 仅作退避基准 */
            s_registrations[i].next_read_ms   = os_svc_get_tick_ms();
            s_registrations[i].status         = SENSOR_DEV_STAT_UNINITED;
            s_registrations[i].fail_count     = 0;
            s_registrations[i].max_fail_count = max_fail_count;
            s_registrations[i].last_read_ms   = 0;
            s_registrations[i].sample_sequence = 0u;
            s_registrations[i].last_error_ms  = 0;
            s_registrations[i].external       = 1;
            s_registrations[i].active         = 1;
            os_svc_mutex_unlock(s_mutex);
            LOG_I("'%s' registered (external), retry=%ums max_fail=%u",
                  sensor->name, retry_period_ms, max_fail_count);
            return ERR_OK;
        }
    }

    os_svc_mutex_unlock(s_mutex);
    LOG_E("registration table full");
    return ERR_FULL;
}

int sensor_svc_external_read_report(sensor_dev_base_t *sensor, uint8_t fails)
{
    uint8_t  do_deinit = 0;
    uint8_t  total     = 0;

    if (!sensor) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);
    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            if (!s_registrations[i].external) {
                os_svc_mutex_unlock(s_mutex);
                return ERR_NOT_FOUND;
            }
            if (fails == 0) {
                /* 成功：清零连续失败计数 */
                s_registrations[i].fail_count    = 0;
                sensor_sample_completed(&s_registrations[i], os_svc_get_tick_ms());
            } else if (s_registrations[i].status == SENSOR_DEV_STAT_READY) {
                /* 失败：累计（仅 READY 状态累计；UNINITED/ERROR 期间不重复累计） */
                s_registrations[i].fail_count = (uint8_t)(s_registrations[i].fail_count + fails);
                if (s_registrations[i].fail_count >= s_registrations[i].max_fail_count) {
                    s_registrations[i].status        = SENSOR_DEV_STAT_ERROR;
                    s_registrations[i].last_error_ms = os_svc_get_tick_ms();
                    total     = s_registrations[i].fail_count;
                    do_deinit = 1;
                }
            }
            os_svc_mutex_unlock(s_mutex);

            /* 锁外执行 deinit（I2C 不阻塞其他注册/注销） */
            if (do_deinit) {
                sensor_dev_deinit(sensor);
                LOG_W("'%s' external error after %u fails, deinited", sensor->name, total);
            }
            return ERR_OK;
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return ERR_NOT_FOUND;
}

static int sensor_read_now(sensor_dev_base_t *sensor, uint32_t lock_timeout_ms)
{
    int      ret = ERR_NOT_FOUND;
    uint8_t  do_deinit = 0;
    uint8_t  total     = 0;

    if (!sensor) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;

    /* 与周期采样共用同一把锁，避免并发访问总线。 */
    if (os_svc_mutex_lock(s_mutex, lock_timeout_ms) != ERR_OK) {
        if (lock_timeout_ms)
            LOG_W("read_now: lock busy > %u ms", (unsigned)lock_timeout_ms);
        return ERR_BUSY;
    }

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        sensor_registration_t *r = &s_registrations[i];

        if (!r->active || r->sensor != sensor)
            continue;

        /* 未初始化（服务任务尚未 tick 到）：补一次 init，使"立即采样"不依赖任务调度时序；
           ERROR 状态不在此重试，仍由服务任务按退避策略恢复 */
        if (r->status == SENSOR_DEV_STAT_UNINITED) {
            ret = sensor_dev_init(sensor);
            if (ret != ERR_OK) {
                r->status        = SENSOR_DEV_STAT_ERROR;
                r->fail_count    = r->max_fail_count;
                r->last_error_ms = os_svc_get_tick_ms();
                LOG_W("'%s' init failed (read_now): %d", sensor->name, ret);
                break;
            }
            r->status     = SENSOR_DEV_STAT_READY;
            r->fail_count = 0;
            LOG_D("'%s' init OK (read_now)", sensor->name);
        }

        if (r->status != SENSOR_DEV_STAT_READY) {
            ret = ERR_NOT_READY;
            break;
        }

        uint32_t now = os_svc_get_tick_ms();

        ret = sensor_dev_read(sensor);
        if (ret == ERR_OK) {
            r->fail_count   = 0;
            sensor_sample_completed(r, now);
        } else {
            r->fail_count++;
            if (r->fail_count >= r->max_fail_count) {
                r->status        = SENSOR_DEV_STAT_ERROR;
                r->last_error_ms = now;
                total     = r->fail_count;
                do_deinit = 1;
            }
        }
        /* 无论成败都从"现在"重新起算周期，避免紧接着又被服务任务读一次 */
        r->next_read_ms = now + r->period_ms;
        break;
    }

    os_svc_mutex_unlock(s_mutex);

    if (do_deinit) {
        sensor_dev_deinit(sensor);
        LOG_W("'%s' error after %u fails (read_now), deinited", sensor->name, total);
    } else if (ret == ERR_OK && lock_timeout_ms) {
        LOG_D("'%s' read_now OK", sensor->name);
    }

    return ret;
}

int sensor_svc_read_now(sensor_dev_base_t *sensor)
{
    return sensor_read_now(sensor, SENSOR_SERVICE_LOCK_TIMEOUT_MS);
}

int sensor_svc_try_read_now(sensor_dev_base_t *sensor)
{
    return sensor_read_now(sensor, OS_NO_WAIT);
}

int sensor_svc_unregister(sensor_dev_base_t *sensor)
{
    LOG_ASSERT(sensor);

    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);

    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            s_registrations[i].active = 0;
            os_svc_mutex_unlock(s_mutex);
            LOG_I("'%s' unregistered", sensor->name);
            return ERR_OK;
        }
    }

    os_svc_mutex_unlock(s_mutex);
    return ERR_NOT_FOUND;
}

int sensor_svc_get_channel(sensor_dev_base_t *sensor, sensor_dev_channel_t ch, void *val)
{
    if (!sensor) return ERR_PARAM;
    if (!val)    return ERR_PARAM;

    if (!s_initialized) return ERR_NOT_READY;

    /*
     * 锁保护查询 + 状态检查；sensor_dev_channel_get() 在锁外执行。
     * 这是有意为之：即使传感器在检查后被注销，channel_get 也只是读取驱动内部缓存，
     * 不会访问已释放内存（传感器对象生命周期由应用层管理），因此 TOCTOU 无害。
     */
    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);
    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            if (s_registrations[i].status != SENSOR_DEV_STAT_READY) {
                os_svc_mutex_unlock(s_mutex);
                return ERR_NOT_READY;
            }
            os_svc_mutex_unlock(s_mutex);
            return sensor_dev_channel_get(sensor, ch, val);
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return ERR_NOT_FOUND;
}

/* 在服务锁内复制通道值与序号，最近一次采样失败时不返回旧缓存。 */
int sensor_svc_get_sample(sensor_dev_base_t *sensor, sensor_dev_channel_t ch,
                          void *val, uint32_t *sequence)
{
    int rc = ERR_NOT_FOUND;

    if (!sensor || !val || !sequence) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_mutex, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        sensor_registration_t *r = &s_registrations[i];

        if (!r->active || r->sensor != sensor) continue;
        rc = ERR_NOT_READY;
        if (r->status == SENSOR_DEV_STAT_READY && !r->fail_count && r->sample_sequence) {
            rc = sensor_dev_channel_get(sensor, ch, val);
            if (rc == ERR_OK) *sequence = r->sample_sequence;
        }
        break;
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

int sensor_svc_get_status(sensor_dev_base_t *sensor, sensor_dev_status_t *status)
{
    if (!sensor || !status) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);
    for (int i = 0; i < SENSOR_SERVICE_MAX_SENSORS; i++) {
        if (s_registrations[i].active && s_registrations[i].sensor == sensor) {
            *status = s_registrations[i].status;
            os_svc_mutex_unlock(s_mutex);
            return ERR_OK;
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return ERR_NOT_FOUND;
}
