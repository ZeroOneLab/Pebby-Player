/**
 * @file    usb_msc_svc.c
 * @brief   USB MSC 介质服务 —— 读卡器模式状态机与介质交接
 *
 * 并发约定：
 *  - enable/disable 与卷监测回调都通过 fs_vol_svc 的卷锁串行，
 *    因此介质 init/deinit 不会并发执行
 *  - USB 中断提交单批读写，任务完成 DMA 后在临界区推进 USB 命令。
 *    撤销访问后等待工作任务结束，再恢复本地卷。
 */

#include "usb_msc_svc.h"

#if APP_USB_MSC_EN

#define LOG_TAG "usb_msc_svc"

#include "error_code.h"
#include "fs_vol_svc.h"
#include "log_svc.h"
#include "os_svc.h"
#include <string.h>

/* ================================================================
 *  静态状态（单实例）
 * ================================================================ */

typedef enum {
    MEDIA_UNAVAILABLE,
    MEDIA_PROBING,
    MEDIA_READY
} msc_media_state_t;

static const usb_msc_media_t *s_media;
static volatile uint8_t  s_initialized;
static volatile uint8_t  s_enabled;     /**< 读卡器模式已打开（本地卷暂停） */
static volatile msc_media_state_t s_media_state;
static volatile usb_msc_host_progress_t s_host_progress;
static volatile uint8_t  s_present;     /**< 上次确认的卡在位状态           */
static volatile uint8_t  s_ejected;     /**< 主机已弹出，保持到模式关闭     */
static volatile uint32_t s_blocks;      /**< 缓存的介质总块数               */
static volatile uint16_t s_block_size;  /**< 缓存的介质块大小               */

/* BOT 同时只有一条命令。USB 复位可在 DMA 进行时复用类缓冲，
   因此 DMA 只访问工作任务自己的对齐缓冲。 */
typedef struct {
    uint8_t *buf;
    void (*complete)(int);
    uint32_t lba;
    uint32_t media_generation;
    uint16_t blocks;
    uint16_t bytes;
    uint8_t write;
} msc_request_t;

typedef struct {
    msc_request_t request;
    uint32_t usb_generation;   /* BOT 复位后，旧命令不能再回复主机。 */
    uint32_t media_generation; /* 卡更换后，旧请求不能读写新卡。 */
    uint8_t active;
    uint8_t recovering;
    os_mutex_handle_t lock;
    os_semaphore_handle_t wake;
    os_semaphore_handle_t stopped;
} msc_worker_t;

static msc_worker_t * volatile s_worker;

static void media_task(void *arg)
{
    uint32_t scratch[APP_USB_MSC_IO_BYTES / sizeof(uint32_t)];
    uint8_t *data = (uint8_t *)scratch;
    msc_worker_t *worker = arg;

    for (;;) {
        msc_request_t job;
        uint32_t usb_generation;
        int rc = ERR_NOT_READY;
        uint8_t stopping;

        os_svc_semaphore_take(worker->wake, OS_WAIT_FOREVER);
        os_svc_mutex_lock(worker->lock, OS_WAIT_FOREVER);
        os_svc_enter_critical();
        job = worker->request;
        worker->request.buf = NULL;
        usb_generation = worker->usb_generation;
        stopping = !s_enabled;
        worker->active = job.buf && usb_msc_svc_media_ready() &&
                         job.media_generation == worker->media_generation;
        if (worker->active && job.write) memcpy(data, job.buf, job.bytes);
        os_svc_exit_critical();

        if (worker->active) {
            rc = job.write ? s_media->write(data, job.lba, job.blocks) :
                             s_media->read(data, job.lba, job.blocks);
        }

        os_svc_enter_critical();
        worker->active = 0u;
        worker->recovering = 0u;
        if (job.buf && usb_generation == worker->usb_generation) {
            if (s_media_state != MEDIA_READY || job.media_generation != worker->media_generation)
                rc = ERR_NOT_READY;
            if (rc == ERR_OK) {
                if (job.write) {
                    s_host_progress = USB_MSC_HOST_WRITE;
                } else {
                    memcpy(job.buf, data, job.bytes);
                    if (s_host_progress < USB_MSC_HOST_READ) s_host_progress = USB_MSC_HOST_READ;
                }
            }
            job.complete(rc);
        }
        os_svc_exit_critical();
        os_svc_mutex_unlock(worker->lock);
        if (stopping) break;
    }
    os_svc_semaphore_give(worker->stopped);
    os_svc_task_delete(NULL);
}

static void media_worker_free(msc_worker_t *worker)
{
    if (worker->lock) os_svc_mutex_delete(worker->lock);
    if (worker->wake) os_svc_semaphore_delete(worker->wake);
    if (worker->stopped) os_svc_semaphore_delete(worker->stopped);
    os_svc_free(worker);
}

static int media_task_start(void)
{
    msc_worker_t *worker = os_svc_malloc(sizeof(*worker));
    if (!worker) return ERR_NO_MEM;
    memset(worker, 0, sizeof(*worker));
    worker->lock = os_svc_mutex_create();
    worker->wake = os_svc_semaphore_create(1u, 0u);
    worker->stopped = os_svc_semaphore_create(1u, 0u);
    if (!worker->lock || !worker->wake || !worker->stopped ||
        !os_svc_task_create("usb_msc", media_task, worker,
                            APP_USB_MSC_IO_BYTES / sizeof(uint32_t) + 384u, OS_PRIO_NORMAL)) {
        media_worker_free(worker);
        return ERR_NO_MEM;
    }
    s_worker = worker;
    return ERR_OK;
}

static void media_task_stop(void)
{
    os_svc_semaphore_give(s_worker->wake);
    os_svc_semaphore_take(s_worker->stopped, OS_WAIT_FOREVER);
}

static void media_task_release(void)
{
    msc_worker_t *worker = s_worker;
    s_worker = NULL;
    media_worker_free(worker);
}

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 识别介质并缓存几何；调用方统一处理初始化失败。 */
static int media_start(void)
{
    uint32_t blocks = 0u;
    uint16_t block_size = 0u;
    int rc;

    rc = s_media->init();
    if (rc != ERR_OK) return rc;

    rc = s_media->capacity(&blocks, &block_size);
    if (rc != ERR_OK || blocks == 0u || block_size == 0u) {
        return (rc != ERR_OK) ? rc : ERR_NOT_READY;
    }

    os_svc_enter_critical();
    s_blocks = blocks;
    s_block_size = block_size;
    os_svc_exit_critical();
    return ERR_OK;
}

/* 介质就绪发布：若期间已被关闭，则不发布并返回 0 */
static uint8_t media_ready_publish(void)
{
    uint8_t enabled;

    os_svc_enter_critical();
    enabled = s_enabled;
    if (enabled) s_media_state = MEDIA_READY;
    os_svc_exit_critical();
    return enabled;
}

/* ================================================================
 *  生命周期与模式
 * ================================================================ */

int usb_msc_svc_init(const usb_msc_media_t *media)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!media || !media->fs_drive || !media->init || !media->deinit ||
        !media->capacity || !media->read || !media->write)
        return ERR_PARAM;
    if (s_initialized) return ERR_BUSY;

    s_media = media;
    s_enabled = 0u;
    s_media_state = MEDIA_UNAVAILABLE;
    s_present = 0u;
    s_ejected = 0u;
    s_blocks = 0u;
    s_block_size = 0u;
    s_initialized = 1u;

    LOG_I("MSC service ready (drive=%s)", media->fs_drive);
    return ERR_OK;
}

int usb_msc_svc_set_enabled(uint8_t enabled)
{
    uint8_t target = enabled ? 1u : 0u;
    int rc;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_initialized) return ERR_NOT_READY;
    if (target == s_enabled) return ERR_OK;

    if (target) {
        /* 上次恢复失败时先重试。关闭状态下旧卷回调不会发布就绪。 */
        rc = fs_vol_svc_resume(s_media->fs_drive);
        if (rc != ERR_OK) return rc;
        /* 播放时不占用读卡任务的栈与 DMA 缓冲。 */
        rc = media_task_start();
        if (rc != ERR_OK) return rc;
        /* 卷任务首次确认卡状态之前，只提示主机稍后重试，仍不放行读写。 */
        os_svc_enter_critical();
        s_enabled = 1u;
        s_media_state = MEDIA_PROBING;
        s_present = 0u;
        s_ejected = 0u;
        os_svc_exit_critical();

        rc = fs_vol_svc_suspend(s_media->fs_drive);
        if (rc != ERR_OK) {
            os_svc_enter_critical();
            s_enabled = 0u;
            s_media_state = MEDIA_UNAVAILABLE;
            os_svc_exit_critical();
            media_task_stop();
            media_task_release();
            LOG_E("suspend %s failed: %d", s_media->fs_drive, rc);
            return rc;
        }

        LOG_I("reader enabled; waiting for media");
        return ERR_OK;
    }

    /* 先撤销 USB 访问，再恢复本地卷；卷恢复过程会 deinit 介质。 */
    os_svc_enter_critical();
    s_enabled = 0u;
    s_media_state = MEDIA_UNAVAILABLE;
    s_present = 0u;
    s_ejected = 0u;
    os_svc_exit_critical();

    media_task_stop();
    rc = fs_vol_svc_resume(s_media->fs_drive);
    media_task_release();
    if (rc != ERR_OK) {
        LOG_E("resume %s failed: %d", s_media->fs_drive, rc);
    } else {
        LOG_I("reader disabled; local volume resumed");
    }
    return rc;
}

int usb_msc_svc_get_enabled(uint8_t *enabled)
{
    if (!enabled) return ERR_PARAM;

    *enabled = s_enabled ? 1u : 0u;
    return ERR_OK;
}

int usb_msc_svc_is_ejected(void)
{
    return s_ejected ? 1 : 0;
}

/* ================================================================
 *  介质状态回调（卷任务，持有卷表锁）
 * ================================================================ */

void usb_msc_svc_on_media_changed(uint8_t present, uint8_t suspended)
{
    int rc;

    if (!s_initialized || !s_enabled || !suspended) return;

    present = present ? 1u : 0u;
    if (present == s_present) {
        /* 首次轮询就没有卡时，结束交接等待。 */
        if (!present) s_media_state = MEDIA_UNAVAILABLE;
        return;
    }

    os_svc_enter_critical();
    s_present = present;
    s_media_state = present ? MEDIA_PROBING : MEDIA_UNAVAILABLE;
    s_host_progress = USB_MSC_HOST_WAIT;
    ++s_worker->media_generation;
    os_svc_exit_critical();

    if (!present) {
        /* 拔卡先撤销访问，等正在进行的读写结束后再释放介质。 */
        os_svc_mutex_lock(s_worker->lock, OS_WAIT_FOREVER);
        s_media->deinit();
        os_svc_mutex_unlock(s_worker->lock);
        LOG_I("media removed; USB reports no medium");
        return;
    }

    rc = media_start();
    if (rc != ERR_OK) {
        s_media_state = MEDIA_UNAVAILABLE;
        s_media->deinit();
        LOG_E("media init failed: %d", rc);
        return;
    }

    if (media_ready_publish()) {
        LOG_I("media inserted; USB media ready");
    } else {
        /* 识别期间用户已关闭读卡器：撤销刚识别的介质，卷恢复会再次 deinit。 */
        s_media->deinit();
        LOG_I("reader disabled during media init");
    }
}

/* ================================================================
 *  USB 存储适配层查询（USB 中断上下文）
 * ================================================================ */

int usb_msc_svc_media_ready(void)
{
    return (s_media_state == MEDIA_READY && !s_ejected && !s_worker->recovering) ? 1 : 0;
}

usb_msc_host_progress_t usb_msc_svc_host_progress(void)
{
    return usb_msc_svc_media_ready() ? s_host_progress : USB_MSC_HOST_WAIT;
}

int usb_msc_svc_media_capacity(uint32_t *blocks, uint16_t *block_size)
{
    if (!blocks || !block_size || !usb_msc_svc_media_ready()) return -1;

    *blocks = s_blocks;
    *block_size = s_block_size;
    if (s_host_progress == USB_MSC_HOST_WAIT) s_host_progress = USB_MSC_HOST_CAPACITY;
    return 0;
}

int usb_msc_svc_submit(uint8_t write, uint8_t *buf, uint32_t lba, uint16_t blocks,
                       void (*complete)(int))
{
    uint32_t bytes = (uint32_t)blocks * s_block_size;
    msc_worker_t *worker = s_worker;
    if (!usb_msc_svc_media_ready() || !buf || !complete || worker->request.buf ||
        !bytes || bytes > APP_USB_MSC_IO_BYTES || lba >= s_blocks ||
        blocks > s_blocks - lba) return -1;

    worker->request = (msc_request_t){
        .buf = buf, .complete = complete, .lba = lba,
        .media_generation = worker->media_generation,
        .blocks = blocks, .bytes = (uint16_t)bytes, .write = write,
    };
    /* 二值信号量已满也表示任务已有唤醒，任务总是读取当前请求。 */
    os_svc_semaphore_give_isr(worker->wake);
    return 0;
}

void usb_msc_svc_cancel(void)
{
    msc_worker_t *worker = s_worker;
    s_host_progress = USB_MSC_HOST_WAIT;
    if (worker) {
        ++worker->usb_generation;
        worker->request.buf = NULL;
        worker->recovering = worker->active;
    }
}

/* ================================================================
 *  MSC 类弱回调（USB 中断上下文）
 * ================================================================ */

/* 对应 usbd_msc.h 中的弱声明；此处提供强定义。 */
void USBD_MSC_MediaEjectCallback(uint8_t lun);
uint8_t USBD_MSC_MediaPreparing(uint8_t lun);

/* 主机可能在 UI 交接前就查询介质。只在请求已受理或卷任务识卡期间提示重试。 */
uint8_t USBD_MSC_MediaPreparing(uint8_t lun)
{
    if (lun != 0u || !s_initialized || s_ejected) return 0u;
    if (s_enabled) return s_media_state == MEDIA_PROBING;
    return s_media->handoff_pending && s_media->handoff_pending();
}

/* 主机弹出：只锁存状态，不在中断内操作 SD/卷/日志。 */
void USBD_MSC_MediaEjectCallback(uint8_t lun)
{
    if (lun == 0u && s_enabled) s_ejected = 1u;
}

#endif /* APP_USB_MSC_EN */
