/**
 * @file    wdt_svc.c
 * @brief   看门狗服务实现 —— IWDG 初始化 + 监督式喂狗
 */

#define LOG_TAG "wdt_svc"
#include "log_svc.h"

#include "wdt_svc.h"
#include "os_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_wdg.h"

/* 监督注册表容量（按产品关键任务数调整） */
#define WDT_SVC_MAX_TASKS   8u

/* 监督槽位：一个注册任务 = 一条超期判定 */
typedef struct {
    const char *name;       /**< 任务名（静态字符串，仅引用） */
    uint32_t    timeout_ms; /**< 签到期限（ms）               */
    uint32_t    last_ms;    /**< 最近签到时刻（系统 tick）    */
    uint8_t     overdue;    /**< 超期标记（防日志重复）       */
} wdt_task_slot_t;

static os_task_handle_t s_task;                     /**< 喂狗任务句柄 */
static wdt_task_slot_t  s_slots[WDT_SVC_MAX_TASKS]; /**< 监督注册表   */
static uint8_t          s_slot_count;               /**< 已注册任务数 */

/* ================================================================
 *  监督判定
 * ================================================================ */

/* 全部注册任务均在期限内签到 → 可喂狗；无注册任务视为通过（兼容空注册） */
static uint8_t wdt_svc_checked_in(void)
{
    uint32_t now = os_svc_get_tick_ms();
    uint8_t  ok  = 1u;
    uint8_t  i;

    for (i = 0u; i < s_slot_count; i++) {
        wdt_task_slot_t *t = &s_slots[i];

        if ((now - t->last_ms) > t->timeout_ms) {
            if (!t->overdue) {
                t->overdue = 1u;
                LOG_E("task '%s' overdue by %lums, stop feeding",
                      t->name, (unsigned long)(now - t->last_ms - t->timeout_ms));
            }
            ok = 0u;
        }
    }

    return ok;
}

/* ================================================================
 *  喂狗任务 —— 超时经 bsp 查询，喂狗间隔 = 超时 / 2
 * ================================================================ */

static void wdt_svc_task(void *arg)
{
    uint32_t prev_wake;
    uint32_t timeout_ms = 0;
    uint32_t feed_ms;
    UNUSED(arg);

    bsp_wdg_get_timeout_ms(&timeout_ms);
    feed_ms = timeout_ms / 2u;

    LOG_I("watchdog task started, timeout=%lums, feed=%lums",
          (unsigned long)timeout_ms,
          (unsigned long)feed_ms);

    /* 首周期：立即喂狗（覆盖任务尚未开始签到的启动窗口） */
    bsp_wdg_feed();

    prev_wake = os_svc_get_tick_ms();
    os_svc_task_delay_until(&prev_wake, feed_ms);

    while (1) {
        /* 全部注册任务按期签到才喂狗；任一超期即停喂，交由硬件复位 */
        if (wdt_svc_checked_in()) {
            bsp_wdg_feed();
        }

        os_svc_task_delay_until(&prev_wake, feed_ms);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化：启动 IWDG + 创建监督式喂狗任务 */
int wdt_svc_init(void)
{
    uint32_t timeout_ms = 0;
    int ret;

    if (s_task) {
        LOG_W("watchdog already initialized");
        return ERR_OK;
    }

    /* 1. 硬件初始化（启动 IWDG，之后不可停止），超时由 bsp 配置表决定 */
    ret = bsp_wdg_init();
    if (ret != ERR_OK) {
        LOG_E("bsp_wdg_init failed: %d", ret);
        return ret;
    }

    /* 2. 查询实际超时，喂狗周期取一半 */
    ret = bsp_wdg_get_timeout_ms(&timeout_ms);
    if (ret != ERR_OK || timeout_ms == 0) {
        LOG_E("bsp_wdg_get_timeout_ms failed: %d", ret);
        return (ret != ERR_OK) ? ret : ERR_PARAM;
    }

    /* 3. 创建看门狗任务 */
    s_task = os_svc_task_create("wdt_svc",
                            wdt_svc_task,
                            NULL,
                            128u,
                            OS_PRIO_NORMAL);
    if (!s_task) {
        LOG_E("watchdog task create failed");
        return ERR_NO_MEM;
    }

    LOG_I("watchdog started: wdg=%lums, feed=%lums, prio=%lu",
          (unsigned long)timeout_ms,
          (unsigned long)(timeout_ms / 2u),
          (unsigned long)OS_PRIO_NORMAL);

    return ERR_OK;
}

/* 注册一个需要监督的任务（注册即起算首个签到期限） */
int wdt_svc_register(const char *name, uint32_t timeout_ms, uint8_t *out_id)
{
    if (!name || timeout_ms == 0u || !out_id) return ERR_PARAM;
    if (s_slot_count >= WDT_SVC_MAX_TASKS) return ERR_FULL;

    s_slots[s_slot_count].name       = name;
    s_slots[s_slot_count].timeout_ms = timeout_ms;
    s_slots[s_slot_count].last_ms    = os_svc_get_tick_ms();
    s_slots[s_slot_count].overdue    = 0u;

    *out_id = s_slot_count++;
    return ERR_OK;
}

/* 任务签到：刷新期限起点并清除超期标记 */
int wdt_svc_checkin(uint8_t id)
{
    if (id >= s_slot_count) return ERR_PARAM;

    s_slots[id].last_ms = os_svc_get_tick_ms();
    s_slots[id].overdue = 0u;
    return ERR_OK;
}
