/**
 * @file    usb_msc_svc.c
 * @brief   USB MSC 介质服务 —— 读卡器模式状态机与介质交接
 *
 * 并发约定：
 *  - enable/disable 与卷监测回调都通过 fs_vol_svc 的卷锁串行，
 *    因此介质 init/deinit 不会并发执行
 *  - USB 中断只读取 s_ready / s_ejected / 缓存的几何；状态切换在
 *    短临界区内完成，保证中断看到一致的“可访问/不可访问”
 */

#include "usb_msc_svc.h"

#if APP_USB_MSC_EN

#define LOG_TAG "usb_msc_svc"

#include "error_code.h"
#include "fs_vol_svc.h"
#include "log_svc.h"
#include "os_svc.h"

/* ================================================================
 *  静态状态（单实例）
 * ================================================================ */

static const usb_msc_media_t *s_media;
static volatile uint8_t  s_initialized;
static volatile uint8_t  s_enabled;     /**< 读卡器模式已打开（本地卷暂停） */
static volatile uint8_t  s_ready;       /**< USB 可访问（介质已识别）       */
static volatile uint8_t  s_present;     /**< 上次确认的卡在位状态           */
static volatile uint8_t  s_ejected;     /**< 主机已弹出，保持到模式关闭     */
static volatile uint32_t s_blocks;      /**< 缓存的介质总块数               */
static volatile uint16_t s_block_size;  /**< 缓存的介质块大小               */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 发布/撤销 USB 可访问状态；关中断保证与 MSC 回调互斥 */
static void media_ready_set(uint8_t ready)
{
    os_svc_enter_critical();
    s_ready = ready ? 1u : 0u;
    os_svc_exit_critical();
}

/* 识别介质并缓存几何；失败时释放已取得的介质资源 */
static int media_start(void)
{
    uint32_t blocks = 0u;
    uint16_t block_size = 0u;
    int rc;

    rc = s_media->init();
    if (rc != ERR_OK) return rc;

    rc = s_media->capacity(&blocks, &block_size);
    if (rc != ERR_OK || blocks == 0u || block_size == 0u) {
        s_media->deinit();
        return (rc != ERR_OK) ? rc : ERR_NOT_READY;
    }

    os_svc_enter_critical();
    s_blocks = blocks;
    s_block_size = block_size;
    os_svc_exit_critical();
    return ERR_OK;
}

static void media_stop(void)
{
    s_media->deinit();
}

/* 介质就绪发布：若期间已被关闭，则不发布并返回 0 */
static uint8_t media_ready_publish(void)
{
    uint8_t enabled;

    os_svc_enter_critical();
    enabled = s_enabled;
    if (enabled) s_ready = 1u;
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
    s_ready = 0u;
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
        /* 先进入读卡器模式；卷任务随后通过 media_changed 识别并发布介质。
           主机在识别完成前看到“无介质”，不会与本地挂载并发访问。 */
        os_svc_enter_critical();
        s_enabled = 1u;
        s_ready = 0u;
        s_present = 0u;
        s_ejected = 0u;
        os_svc_exit_critical();

        /* 归一化卷状态：若上次恢复失败导致卷仍暂停，先恢复一次，
           保证随后的 suspend 一定会产生 media_changed 回调。 */
        (void)fs_vol_svc_resume(s_media->fs_drive);

        rc = fs_vol_svc_suspend(s_media->fs_drive);
        if (rc != ERR_OK) {
            os_svc_enter_critical();
            s_enabled = 0u;
            os_svc_exit_critical();
            LOG_E("suspend %s failed: %d", s_media->fs_drive, rc);
            return rc;
        }

        LOG_I("reader enabled; waiting for media");
        return ERR_OK;
    }

    /* 先撤销 USB 访问，再恢复本地卷；卷恢复过程会 deinit 介质。 */
    os_svc_enter_critical();
    s_enabled = 0u;
    s_ready = 0u;
    s_present = 0u;
    s_ejected = 0u;
    os_svc_exit_critical();

    rc = fs_vol_svc_resume(s_media->fs_drive);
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
    if (present == s_present) return;

    s_present = present;
    media_ready_set(0u);

    if (!present) {
        media_stop();
        LOG_I("media removed; USB reports no medium");
        return;
    }

    rc = media_start();
    if (rc != ERR_OK) {
        media_stop();
        LOG_E("media init failed: %d", rc);
        return;
    }

    if (media_ready_publish()) {
        LOG_I("media inserted; USB media ready");
    } else {
        /* 识别期间用户已关闭读卡器：撤销刚识别的介质，卷恢复会再次 deinit。 */
        media_stop();
        LOG_I("reader disabled during media init");
    }
}

/* ================================================================
 *  USB 存储适配层查询（USB 中断上下文）
 * ================================================================ */

int usb_msc_svc_media_ready(void)
{
    return (s_initialized && s_ready && !s_ejected) ? 1 : 0;
}

int usb_msc_svc_media_capacity(uint32_t *blocks, uint16_t *block_size)
{
    if (!blocks || !block_size || !usb_msc_svc_media_ready()) return -1;

    *blocks = s_blocks;
    *block_size = s_block_size;
    return 0;
}

int usb_msc_svc_media_read(uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    if (!buf || !usb_msc_svc_media_ready()) return -1;
    if (blocks == 0u) return 0;
    if (lba >= s_blocks || blocks > s_blocks - lba) return -1;

    return (s_media->read(buf, lba, blocks) == ERR_OK) ? 0 : -1;
}

int usb_msc_svc_media_write(const uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    if (!buf || !usb_msc_svc_media_ready()) return -1;
    if (blocks == 0u) return 0;
    if (lba >= s_blocks || blocks > s_blocks - lba) return -1;

    return (s_media->write(buf, lba, blocks) == ERR_OK) ? 0 : -1;
}

/* ================================================================
 *  MSC 类弱回调（USB 中断上下文）
 * ================================================================ */

/* 对应 usbd_msc.h 中的弱声明；此处提供强定义。 */
void USBD_MSC_MediaEjectCallback(uint8_t lun);

/* 主机弹出：只锁存状态，不在中断内操作 SD/卷/日志。 */
void USBD_MSC_MediaEjectCallback(uint8_t lun)
{
    if (lun == 0u && s_enabled) s_ejected = 1u;
}

#endif /* APP_USB_MSC_EN */
