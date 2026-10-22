/**
 * @file    usb_msc_svc.c
 * @brief   USB MSC 服务（策略层）—— 主机接入自动接管 / 拔出自动归还
 *
 * 职责：
 *  - 主机枚举后自动接管 MSC 介质：按 usb_msc_if 的 LUN 表逐个
 *    “让出板端卷 → 接管介质”，任一步失败整体回滚
 *  - 总线挂起（拔线/主机停止访问）后自动归还，恢复板端文件系统挂载
 *  - 主机弹出介质（SCSI START STOP UNIT, LoEj=1）后立即归还，
 *    并对主机保持“无介质”应答直至总线断开
 *  - usb_msc_svc_start / usb_msc_svc_stop 控制自动接管开关
 *    （默认关闭：安全默认，不抢占板端卷）
 *
 * 分层约定：
 *  - 本文件不引用产品/板级宏与介质驱动类型（换介质 / 加 LUN / 换板零改动）
 *  - 设备级（上电 / 枚举状态）在 usb_device；介质绑定与 MSC 库契约在 usb_msc_if.c
 *  - 裁剪：整体由 APP_USB_MSC_EN 包裹（=0 时编译为空单元）
 */

#include "usb_msc_svc.h"

#include "app_config.h"

#if APP_USB_MSC_EN

#define LOG_TAG "usb_msc_svc"

#include "common.h"
#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"

#include "usb_device.h"
#include "fs_vol_svc.h"
#include "usb_msc_if.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define USB_MSC_SVC_POLL_MS         50u             /**< 主机状态轮询周期（ms） */
#define USB_MSC_SVC_RETRY_COOLDOWN  20u             /**< 接管失败退避（×轮询周期） */

/* ================================================================
 *  静态变量（单实例）
 * ================================================================ */

static uint8_t  s_initialized;
static uint8_t  s_active;           /**< 主机正在使用介质（已接管） */
static uint8_t  s_auto;             /**< 自动接管使能（默认关闭） */
static uint8_t  s_cooldown;         /**< 接管失败退避计数 */
static uint32_t s_attached;         /**< 已接管介质位图（按 LUN 位编号） */
static uint32_t s_suspended;        /**< 已暂停板端卷位图（按 LUN 位编号） */

/* ================================================================
 *  介质交接（策略：让出共享卷 → 接管介质；失败整体回滚）
 * ================================================================ */

/* 归还/回滚（幂等）：detach 已接管介质、resume 已暂停卷 */
static void usb_msc_svc_release(const char *reason)
{
    uint8_t i, n = usb_msc_if_lun_count();

    for (i = 0u; i < n; i++) {
        const usb_medium_t *m = usb_msc_if_lun(i);
        if (!m) continue;

        if (s_attached & BIT(i)) {
            m->detach();
            LOG_I(m->fs_drive ? "%s -> FS" : "%s -> board", m->name);
        }
        if (s_suspended & BIT(i)) {
            fs_vol_svc_resume(m->fs_drive);
        }
    }

    s_attached  = 0u;
    s_suspended = 0u;
    s_active    = 0u;
    LOG_I("MSC released (%s)", reason);
}

/* 接管：探测（无副作用）→ 逐个“让出共享卷 + 接管介质”；任一步失败整体回滚 */
static int usb_msc_svc_takeover(void)
{
    uint8_t i, n = usb_msc_if_lun_count();
    int rc, any = 0;

    for (i = 0u; i < n; i++) {
        const usb_medium_t *m = usb_msc_if_lun(i);
        if (m && m->ready() == ERR_OK) { any = 1; break; }
    }
    if (!any) return ERR_NOT_READY;

    for (i = 0u; i < n; i++) {
        const usb_medium_t *m = usb_msc_if_lun(i);
        if (!m || m->ready() != ERR_OK) continue;

        if (m->fs_drive) {
            rc = fs_vol_svc_suspend(m->fs_drive);
            if (rc != ERR_OK) {
                LOG_E("suspend %s failed: %d", m->fs_drive, rc);
                usb_msc_svc_release("rollback");
                return rc;
            }
            s_suspended |= BIT(i);
        }

        rc = m->attach();
        if (rc != ERR_OK) {
            LOG_E("attach %s failed: %d", m->name, rc);
            usb_msc_svc_release("rollback");
            return rc;
        }
        s_attached |= BIT(i);
        LOG_I("host attached: %s -> USB", m->name);
    }

    s_active = 1u;
    return ERR_OK;
}

/* 单轮状态机：自动接管 / 归还 */
static void usb_msc_svc_poll(void)
{
    int rc;

    if (!s_auto) return;

    if (usb_device_host_on_bus() == ERR_OK) {
        if (usb_msc_if_is_ejected()) {
            /* 主机已弹出介质：立即归还；拔出线缆前保持“无介质” */
            if (s_active) usb_msc_svc_release("ejected");
            return;
        }
        if (s_active) return;
        if (s_cooldown > 0u) {
            s_cooldown--;
            return;
        }
        rc = usb_msc_svc_takeover();
        if (rc != ERR_OK) {
            if (rc != ERR_NOT_READY) LOG_E("takeover failed: %d", rc);
            s_cooldown = USB_MSC_SVC_RETRY_COOLDOWN;
        }
    } else {
        if (s_active) usb_msc_svc_release("detached");
        /* 总线断开：本次会话结束，下次接入重新接管 */
        usb_msc_if_reset_eject();
    }
}

static void usb_msc_svc_task(void *arg)
{
    UNUSED(arg);

    for (;;) {
        os_svc_task_delay(USB_MSC_SVC_POLL_MS);
        usb_msc_svc_poll();
    }
}

/* ================================================================
 *  生命周期
 * ================================================================ */

/* 初始化：启动主机接入监测任务（自动接管默认关闭，经 usb_msc_svc_start 开启） */
int usb_msc_svc_init(void)
{
    os_task_handle_t task;

    if (s_initialized) return ERR_BUSY;

    task = os_svc_task_create("usb_msc_svc", usb_msc_svc_task, NULL,
                              256, OS_PRIO_NORMAL);
    if (!task) {
        LOG_E("usb_msc_svc task create failed");
        return ERR_NO_MEM;
    }

    s_initialized = 1u;
    LOG_I("MSC service started (auto attach off)");
    return ERR_OK;
}

/* 恢复 MSC 自动接管（USB 连接常驻，主机无需重新枚举） */
int usb_msc_svc_start(void)
{
    if (!s_initialized) return ERR_NOT_READY;
    if (s_auto) return ERR_BUSY;

    s_cooldown = 0u;
    usb_msc_if_reset_eject();
    s_auto     = 1u;

    LOG_I("MSC auto mode enabled");
    return ERR_OK;
}

/* 关闭 MSC 自动接管：归还介质（USB 连接保持可用） */
int usb_msc_svc_stop(void)
{
    if (!s_initialized) return ERR_NOT_READY;
    if (!s_auto) return ERR_BUSY;

    s_auto = 0u;

    if (s_active) usb_msc_svc_release("disabled");
    usb_msc_if_reset_eject();

    LOG_I("MSC auto mode disabled");
    return ERR_OK;
}

/* 查询：USB 主机是否正在独占介质 */
int usb_msc_svc_get_active(uint8_t *out_active)
{
    if (!out_active) return ERR_PARAM;

    *out_active = s_active ? 1u : 0u;
    return ERR_OK;
}

/* 查询：自动模式是否开启 */
int usb_msc_svc_get_enabled(uint8_t *out_enabled)
{
    if (!out_enabled) return ERR_PARAM;

    *out_enabled = s_auto ? 1u : 0u;
    return ERR_OK;
}

#endif /* APP_USB_MSC_EN */
