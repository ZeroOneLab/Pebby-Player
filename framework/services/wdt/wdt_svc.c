/**
 * @file    wdt_svc.c
 * @brief   看门狗服务实现 —— IWDG 初始化 + 可选任务监督
 */

#define LOG_TAG "wdt_svc"
#include "log_svc.h"

#include "wdt_svc.h"
#include "os_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_wdg.h"

#include <stddef.h>

#define WDT_SVC_MAX_TASKS       8u     /**< 监督注册表容量 */
#define WDT_TASK_STACK_WORDS    128u   /**< 喂狗任务栈（字） */

typedef struct {
    const char *name;       /**< 静态任务名，仅引用 */
    uint32_t    timeout_ms; /**< 签到期限（ms） */
    uint32_t    last_ms;    /**< 最近签到时刻（ms） */
} wdt_task_slot_t;

static os_task_handle_t s_task;
static wdt_task_slot_t  s_slots[WDT_SVC_MAX_TASKS];
static uint32_t         s_feed_ms;
static uint8_t          s_slot_count;
static uint8_t          s_stopped;     /**< 判定超期后锁存停喂，只能复位解除 */
static int              s_init_error;  /**< 硬件启动尝试后的失败，不允许重试 */

/* 无注册任务时直接通过；快照、判定与签到串行，日志不进入临界区。 */
static uint8_t wdt_svc_checked_in(void)
{
    const char *overdue_name = NULL;
    uint32_t overdue_ms = 0u;
    uint32_t now;
    uint8_t ok;

    os_svc_enter_critical();
    if (!s_stopped) {
        now = os_svc_get_tick_ms();
        for (uint8_t i = 0u; i < s_slot_count; i++) {
            wdt_task_slot_t *slot = &s_slots[i];
            uint32_t elapsed = now - slot->last_ms;

            if (elapsed > slot->timeout_ms) {
                s_stopped = 1u;
                overdue_name = slot->name;
                overdue_ms = elapsed - slot->timeout_ms;
                break;
            }
        }
    }
    ok = !s_stopped;
    os_svc_exit_critical();

    if (overdue_name)
        LOG_E("task '%s' overdue by %lums, stop feeding",
              overdue_name, (unsigned long)overdue_ms);
    return ok;
}

/* 喂狗仅由本任务执行；首轮也使用同一监督判定，不额外放行过期注册。 */
static void wdt_svc_task(void *arg)
{
    uint32_t prev_wake = os_svc_get_tick_ms();
    UNUSED(arg);

    while (1) {
        if (wdt_svc_checked_in()) bsp_wdg_feed();
        os_svc_task_delay_until(&prev_wake, s_feed_ms);
    }
}

int wdt_svc_init(void)
{
    uint32_t timeout_ms = 0u;
    int ret;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (s_task) return ERR_OK;
    if (s_init_error != ERR_OK) return s_init_error;

    /* 在不可逆的硬件启动前校验喂狗预算。 */
    ret = bsp_wdg_get_timeout_ms(&timeout_ms);
    if (ret != ERR_OK) return ret;
    if (timeout_ms < 2u) return ERR_PARAM;
    s_feed_ms = timeout_ms / 2u;

    ret = bsp_wdg_init();
    if (ret != ERR_OK) {
        s_init_error = ret;
        return ret;
    }

    s_task = os_svc_task_create("wdt_svc", wdt_svc_task, NULL,
                                WDT_TASK_STACK_WORDS, OS_PRIO_NORMAL);
    if (!s_task) {
        /* IWDG 已启动，不再重试或用其他路径续命，交调用者报告启动失败。 */
        s_init_error = ERR_NO_MEM;
        return ERR_NO_MEM;
    }

    LOG_I("started: timeout budget=%lums, feed=%lums",
          (unsigned long)timeout_ms, (unsigned long)s_feed_ms);
    return ERR_OK;
}

int wdt_svc_register(const char *name, uint32_t timeout_ms, uint8_t *out_id)
{
    int ret = ERR_OK;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!name || timeout_ms == 0u || !out_id) return ERR_PARAM;

    os_svc_enter_critical();
    if (s_stopped) ret = ERR_NOT_READY;
    else if (s_slot_count >= WDT_SVC_MAX_TASKS) ret = ERR_FULL;
    else {
        wdt_task_slot_t *slot = &s_slots[s_slot_count];

        slot->name = name;
        slot->timeout_ms = timeout_ms;
        slot->last_ms = os_svc_get_tick_ms();
        *out_id = s_slot_count++;
    }
    os_svc_exit_critical();
    return ret;
}

int wdt_svc_checkin(uint8_t id)
{
    int ret = ERR_OK;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;

    os_svc_enter_critical();
    if (id >= s_slot_count) ret = ERR_PARAM;
    else if (s_stopped) ret = ERR_NOT_READY;
    else s_slots[id].last_ms = os_svc_get_tick_ms();
    os_svc_exit_critical();
    return ret;
}
