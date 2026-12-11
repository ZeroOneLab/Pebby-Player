/**
 * @file    fs_vol_svc.c
 * @brief   文件系统卷生命周期服务实现 —— 卷注册表 + 热插拔监测任务
 */

#include "fs_vol_svc.h"

#define LOG_TAG "fs_vol_svc"

#include <string.h>

#include "common.h"
#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"

#include "event_svc.h"
#include "event_types.h"
#include "fs_svc.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define FS_VOL_MAX              2u      /**< 最大卷数（可热插拔 + 固定混合） */
#define FS_VOL_POLL_MS          200u    /**< 热插拔轮询周期（ms）            */
#define FS_VOL_DEBOUNCE         3u      /**< 消抖次数                        */
#define FS_VOL_UNMOUNT_DELAY_MS 500u    /**< 拔卡后等待订阅者清理            */
#define FS_VOL_FIXED_RETRY      5u      /**< 固定卷失败重试间隔（×轮询周期）  */
#define FS_VOL_HOTPLUG_ATTEMPTS 3u      /**< 每轮含首次挂载在内的总尝试次数 */
#define FS_VOL_HOTPLUG_RETRY_FIRST  (1000u / FS_VOL_POLL_MS)
#define FS_VOL_HOTPLUG_RETRY_SECOND (3000u / FS_VOL_POLL_MS)

/* ================================================================
 *  内部结构
 * ================================================================ */

/** @brief 卷运行态条目 */
typedef struct {
    const fs_vol_dev_t *vdev;     /**< 卷描述符（静态，服务仅引用）          */
    fs_vol_t          *vol;       /**< 已挂载卷句柄（NULL=未挂载）           */
    uint8_t            present;   /**< 上次在位状态（热插拔卷）              */
    uint8_t            debounce;  /**< 消抖计数                              */
    uint8_t            retry;     /**< 固定卷累加计数，热插拔卷剩余等待轮数   */
    uint8_t            mount_attempts; /**< 当前热插拔挂载轮次已尝试次数 */
    uint8_t            suspended; /**< 1=已暂停（介质交给 USB 等外部使用者） */
    uint8_t            media_pending; /**< 初次检测或所有权切换后待通知介质状态 */
    uint8_t            init_failed; /**< 最近一次尝试在设备初始化阶段失败 */
    int                mount_error; /**< 最近一次挂载尝试的结果 */
} fs_vol_entry_t;

static fs_vol_entry_t s_vols[FS_VOL_MAX];
static uint8_t        s_vol_cnt;
static os_mutex_handle_t s_mutex;  /* 卷表互斥锁（递归）：保护注册/注销/任务遍历 */

int fs_vol_svc_hold_idle(void)
{
    int rc;

    if (!s_mutex) return ERR_NOT_READY;
    rc = os_svc_mutex_lock_recursive(s_mutex, OS_NO_WAIT);
    if (rc != ERR_OK) return rc;
    rc = fs_svc_hold_idle();
    if (rc != ERR_OK) (void)os_svc_mutex_unlock_recursive(s_mutex);
    return rc;
}

void fs_vol_svc_release_idle(void)
{
    fs_svc_release_idle();
    (void)os_svc_mutex_unlock_recursive(s_mutex);
}

/* ================================================================
 *  内部辅助
 * ================================================================ */

static fs_vol_entry_t *vol_find(const char *drive)
{
    uint8_t i;
    for (i = 0; i < s_vol_cnt; i++) {
        if (strcmp(s_vols[i].vdev->drive, drive) == 0) return &s_vols[i];
    }
    return NULL;
}

/** @brief 发布卷状态事件（data = 盘符字符串，值拷贝） */
static void vol_publish(event_type_t type, const fs_vol_entry_t *e)
{
    event_svc_publish(type, e->vdev->drive,
                      (uint32_t)strlen(e->vdev->drive) + 1u);
}

/** @brief 挂载：介质初始化 + FS 挂载，并决定下一次自动重试 */
static void vol_try_mount(fs_vol_entry_t *e)
{
    const char *drive = e->vdev->drive;
    const char *stage = "init";
    uint32_t total_kb = 0;
    int rc;

    if (e->vdev->hotplug) {
        ++e->mount_attempts;
        LOG_I("%s mount attempt %u/%u", drive, (unsigned)e->mount_attempts,
              FS_VOL_HOTPLUG_ATTEMPTS);
    }

    rc = e->vdev->init();
    e->init_failed = rc != ERR_OK;
    if (rc == ERR_OK) {
        stage = "mount";
        rc = fs_svc_mount_ex(drive, &e->vol);
        if (rc != ERR_OK) e->vdev->deinit();
    }
    e->mount_error = rc;
    if (rc != ERR_OK) {
        const char *reason = rc == ERR_FS_CORRUPT ? "no valid filesystem" : err_code_name(rc);

        if (!e->vdev->hotplug) {
            LOG_E("%s %s failed: %s (%d)", drive, stage, reason, rc);
        } else if (rc == ERR_FS_CORRUPT || e->mount_attempts >= FS_VOL_HOTPLUG_ATTEMPTS) {
            e->retry = 0u;
            LOG_E("%s %s failed: %s (%d); auto retry stopped after %u attempt(s)",
                  drive, stage, reason, rc, (unsigned)e->mount_attempts);
        } else {
            e->retry = e->mount_attempts == 1u ?
                       FS_VOL_HOTPLUG_RETRY_FIRST : FS_VOL_HOTPLUG_RETRY_SECOND;
            LOG_W("%s %s failed: %s (%d); retry in %u ms", drive, stage, reason, rc,
                  (unsigned)(e->retry * FS_VOL_POLL_MS));
        }
        return;
    }

    /* 挂载后从文件系统侧读取卷总容量（KB → MB）；读失败不显示误导的 0 */
    if (fs_svc_disk_free(e->vol, &total_kb, NULL) == ERR_OK) {
        LOG_I("%s mounted, size=%lu MB", drive, (unsigned long)(total_kb / 1024u));
    } else {
        LOG_I("%s mounted, size=N/A", drive);
    }
    vol_publish(EVENT_VOL_INSERTED, e);
}

/** @brief 卸载：等订阅者清理 → 卸载 FS → 介质去初始化 */
static int vol_unmount(fs_vol_entry_t *e)
{
    int rc = ERR_OK;
    /* 等待事件订阅者完成清理（音频停止、文件关闭等） */
    os_svc_task_delay(FS_VOL_UNMOUNT_DELAY_MS);

    if (e->vol) {
        rc = fs_svc_unmount(e->vol);
        e->vol = NULL;
    }
    e->vdev->deinit();

    LOG_I("%s unmounted", e->vdev->drive);
    return rc;
}

/* 介质在位通知与卷挂载事件独立，回调始终在卷监测任务中执行。 */
static void vol_media_changed(fs_vol_entry_t *e)
{
    e->media_pending = 0u;
    if (e->vdev->media_changed)
        e->vdev->media_changed(e->present, e->suspended);
}

/* ================================================================
 *  监测任务
 * ================================================================ */

static void fs_vol_svc_task(void *arg)
{
    UNUSED(arg);
    uint8_t i;

    /* 启动：固定卷立即挂载；热插拔卷若在位立即挂载 */
    os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);
    for (i = 0; i < s_vol_cnt; i++) {
        fs_vol_entry_t *e = &s_vols[i];

        e->present = (e->vdev->is_available() == ERR_OK) ? 1u : 0u;
        if (e->vdev->hotplug)
            LOG_I("%s media %s at startup", e->vdev->drive, e->present ? "present" : "absent");
        vol_media_changed(e);
        if (!e->suspended && (!e->vdev->hotplug || e->present))
            vol_try_mount(e);
    }

    os_svc_mutex_unlock_recursive(s_mutex);

    while (1) {
        os_svc_task_delay(FS_VOL_POLL_MS);

        os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);
        for (i = 0; i < s_vol_cnt; i++) {
            fs_vol_entry_t *e = &s_vols[i];

            /* 固定卷：失败退避重试 */
            if (!e->vdev->hotplug) {
                if (e->media_pending) {
                    e->present = (e->vdev->is_available() == ERR_OK) ? 1u : 0u;
                    vol_media_changed(e);
                }
                if (!e->suspended && !e->vol && (++e->retry >= FS_VOL_FIXED_RETRY)) {
                    e->retry = 0;
                    vol_try_mount(e);
                }
                continue;
            }

            /* 热插拔卷：轮询在位状态 + 消抖 */
            uint8_t present = (e->vdev->is_available() == ERR_OK) ? 1 : 0;
            if (present == e->present) {
                e->debounce = 0;
                if (e->media_pending) vol_media_changed(e);
                /* 首次尝试立即执行；已尝试且等待轮数为零表示自动重试停止。 */
                if (!e->suspended && present && !e->vol &&
                    (!e->mount_attempts || (e->retry && --e->retry == 0u)))
                    vol_try_mount(e);
                continue;
            }
            if (++e->debounce < FS_VOL_DEBOUNCE) continue;

            e->debounce = 0;
            e->present  = present;
            e->retry    = 0;
            e->mount_attempts = 0u;

            LOG_I("%s media %s", e->vdev->drive, present ? "inserted" : "removed");
            vol_media_changed(e);
            if (e->suspended) continue;

            if (present) {
                vol_try_mount(e);
            } else {
                /* 拔卡 → 先发事件让订阅者清理 → 再卸载 */
                vol_publish(EVENT_VOL_REMOVED, e);
                if (e->vol) vol_unmount(e);
                else e->vdev->deinit();
            }
        }
        os_svc_mutex_unlock_recursive(s_mutex);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int fs_vol_svc_init(void)
{
    os_task_handle_t task;

    if (!s_mutex) {
        s_mutex = os_svc_mutex_create_recursive();
        if (!s_mutex) {
            LOG_E("fs_vol_svc mutex create failed");
            return ERR_NO_MEM;
        }
    }

    task = os_svc_task_create("fs_vol_svc", fs_vol_svc_task, NULL,
                              192, OS_PRIO_NORMAL);
    if (!task) {
        LOG_E("fs_vol_svc task create failed");
        return ERR_NO_MEM;
    }
    return ERR_OK;
}

int fs_vol_svc_register(const fs_vol_dev_t *vdev)
{
    fs_vol_entry_t *e;
    int rc = ERR_OK;

    if (!vdev || !vdev->drive || !vdev->init || !vdev->deinit || !vdev->is_available)
        return ERR_PARAM;

    if (s_mutex) os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);

    if (s_vol_cnt >= FS_VOL_MAX) {
        rc = ERR_FULL;
    } else if (vol_find(vdev->drive)) {
        rc = ERR_EXIST;
    } else {
        e        = &s_vols[s_vol_cnt++];
        e->vdev  = vdev;
        e->vol   = NULL;
        e->present  = 0;
        e->debounce = 0;
        e->retry    = 0;
        e->mount_attempts = 0u;
        e->suspended = 0;
        e->media_pending = 1u;
        e->init_failed = 0u;
        e->mount_error = ERR_OK;
    }

    if (s_mutex) os_svc_mutex_unlock_recursive(s_mutex);
    return rc;
}

int fs_vol_svc_unregister(const char *drive)
{
    const fs_vol_dev_t *vdev = NULL;
    fs_vol_t *vol = NULL;
    uint8_t i;

    if (!drive) return ERR_PARAM;

    /* 锁内查找并移除（后续条目前移，保持顺序） */
    if (s_mutex) os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);

    for (i = 0; i < s_vol_cnt; i++) {
        if (strcmp(s_vols[i].vdev->drive, drive) == 0) {
            vdev = s_vols[i].vdev;
            vol  = s_vols[i].vol;
            for (; i + 1 < s_vol_cnt; i++) {
                s_vols[i] = s_vols[i + 1];
            }
            s_vol_cnt--;
            break;
        }
    }

    if (s_mutex) os_svc_mutex_unlock_recursive(s_mutex);

    if (!vdev) return ERR_NOT_FOUND;

    /* 已挂载：在卷表外完成卸载（等订阅者清理 + FS 卸载 + 介质去初始化） */
    if (vol) {
        fs_vol_entry_t tmp = { .vdev = vdev, .vol = vol };
        vol_unmount(&tmp);
    }

    LOG_I("%s unregistered", drive);
    return ERR_OK;
}

int fs_vol_svc_suspend(const char *drive)
{
    fs_vol_entry_t *e;
    int rc = ERR_OK;

    if (!drive) return ERR_PARAM;

    if (s_mutex) os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);

    e = vol_find(drive);
    if (!e) {
        rc = ERR_NOT_FOUND;
    } else if (!e->suspended) {
        if (e->vol) {
            vol_publish(EVENT_VOL_REMOVED, e);   /* 通知订阅者释放文件 */
            rc = vol_unmount(e);                 /* 关闭失败时拒绝交给外部使用者 */
        }
        if (rc == ERR_OK) {
            e->suspended = 1u;
            e->media_pending = 1u;
            e->retry     = 0u;
            e->mount_attempts = 0u;
            LOG_I("%s suspended", drive);
        }
    }

    if (s_mutex) os_svc_mutex_unlock_recursive(s_mutex);
    return rc;
}

int fs_vol_svc_resume(const char *drive)
{
    fs_vol_entry_t *e;
    int rc = ERR_OK;

    if (!drive) return ERR_PARAM;

    if (s_mutex) os_svc_mutex_lock_recursive(s_mutex, OS_WAIT_FOREVER);

    e = vol_find(drive);
    if (!e) {
        rc = ERR_NOT_FOUND;
    } else if (e->suspended) {
        /* 与监测回调串行：外部使用者释放介质后才重新允许本地挂载。 */
        e->vdev->deinit();
        e->suspended = 0u;
        e->media_pending = 1u;
        /* 保留物理在位状态，只重开本地挂载轮次。 */
        e->retry     = 0u;
        e->mount_attempts = 0u;
        LOG_I("%s resumed", drive);
    }

    if (s_mutex) os_svc_mutex_unlock_recursive(s_mutex);
    return rc;
}

int fs_vol_svc_status(const char *drive)
{
    fs_vol_entry_t *e = vol_find(drive);
    if (!e) return ERR_NOT_FOUND;
    return (e->vol) ? ERR_OK : ERR_NOT_READY;
}

/* 从同一次快照读取物理在位、可访问状态和是否仍会自动挂载。 */
static int vol_get_state(const char *drive, uint8_t *present, uint8_t *ready,
                         uint8_t *mount_pending, fs_vol_mount_state_t *state, int *error)
{
    fs_vol_entry_t *e;
    int rc = ERR_NOT_FOUND;

    if (!drive || !present || !ready) return ERR_PARAM;
    *present = 0u;
    *ready = 0u;
    if (mount_pending) *mount_pending = 0u;
    if (!s_mutex) return ERR_NOT_READY;
    if (os_svc_mutex_lock_recursive(s_mutex, OS_NO_WAIT) != ERR_OK)
        return ERR_BUSY;
    e = vol_find(drive);
    if (e) {
        uint8_t pending = 0u;
        *present = (e->vdev->is_available() == ERR_OK) ? 1u : 0u;
        *ready = (*present && e->vol && !e->suspended) ? 1u : 0u;
        if (*present && !e->vol && !e->suspended)
            pending = !e->vdev->hotplug || !e->present || !e->mount_attempts || e->retry;
        if (mount_pending) *mount_pending = pending;
        if (state) {
            *error = ERR_OK;
            if (!*present) *state = FS_VOL_ABSENT;
            else if (*ready) *state = FS_VOL_MOUNTED;
            else if (e->suspended) *state = FS_VOL_SUSPENDED;
            else if (pending) *state = FS_VOL_DETECTING;
            else {
                *state = e->init_failed ? FS_VOL_INIT_FAILED : FS_VOL_MOUNT_FAILED;
                *error = e->mount_error;
            }
        }
        rc = ERR_OK;
    }
    os_svc_mutex_unlock_recursive(s_mutex);
    return rc;
}

int fs_vol_svc_get_state_ex(const char *drive, uint8_t *present, uint8_t *ready,
                           uint8_t *mount_pending)
{
    return vol_get_state(drive, present, ready, mount_pending, NULL, NULL);
}

int fs_vol_svc_get_mount_state(const char *drive, fs_vol_mount_state_t *state, int *error)
{
    uint8_t present, ready;

    if (!state || !error) return ERR_PARAM;
    return vol_get_state(drive, &present, &ready, NULL, state, error);
}

int fs_vol_svc_get_state(const char *drive, uint8_t *present, uint8_t *ready)
{
    return fs_vol_svc_get_state_ex(drive, present, ready, NULL);
}
