/**
 * @file    app_usb.c
 * @brief   USB 生命周期、模式切换与音频和 SD 设备交接。
 */
#include "app_usb.h"
#include <stddef.h>
#include "error_code.h"

#if APP_USB_EN
#include "os_svc.h"

#define LOG_TAG "app_usb"
#include "log_svc.h"

#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
#include "app_settings_usb.h"
#endif
#if APP_USB_AUDIO_EN
#include "usb_audio_svc.h"
#endif
#if APP_POWER_EN && APP_USB_GATE_BY_POWER
#include "app_power.h"
#endif
#if APP_PLAYER_EN && (APP_USB_AUDIO_EN || APP_USB_MSC_EN)
#include "app_player.h"
#endif
#if APP_USB_MSC_EN
#include "usb_msc_svc.h"
#endif
#include "usb_device.h"
#if APP_USB_VCP_EN
#include "usbd_cdc_if.h"
#endif

#if APP_USB_MSC_EN
static sd_dev_t *s_sd;
static volatile uint8_t s_usb_reader_pending; /* USB 中断也会查询交接状态。 */

/* MSC 工作任务与本地卷交替独占同一个 SD 块设备。 */
static uint8_t sd_usb_handoff_pending(void) { return s_usb_reader_pending; }
static int sd_usb_media_init(void) { return sd_dev_init(s_sd); }
static void sd_usb_media_deinit(void) { sd_dev_deinit(s_sd); }

static int sd_usb_media_capacity(uint32_t *blocks, uint16_t *block_size)
{
    if (blocks == NULL || block_size == NULL) return ERR_PARAM;
    if (s_sd->info.block_count == 0u || s_sd->info.block_size == 0u)
        return ERR_NOT_READY;

    *blocks = s_sd->info.block_count;
    *block_size = (uint16_t)s_sd->info.block_size;
    return ERR_OK;
}

static int sd_usb_media_read(uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return sd_dev_read_blocks(s_sd, buf, lba, blocks);
}

static int sd_usb_media_write(const uint8_t *buf, uint32_t lba, uint32_t blocks)
{
    return sd_dev_write_blocks(s_sd, buf, lba, blocks);
}

static const usb_msc_media_t s_sd_usb_media = {
    .fs_drive = APP_SD0_DRIVE,
    .init     = sd_usb_media_init,
    .deinit   = sd_usb_media_deinit,
    .capacity = sd_usb_media_capacity,
    .read     = sd_usb_media_read,
    .write    = sd_usb_media_write,
    .handoff_pending = sd_usb_handoff_pending,
};
#endif

static volatile uint8_t s_usb_started;

uint8_t app_usb_is_active(void)
{
    return s_usb_started;
}
static uint32_t s_usb_retry_ms;
static os_mutex_handle_t s_usb_lock;
static uint8_t s_usb_stop_warned;
#define APP_USB_RECONNECT_MS     150u
#if APP_USB_AUDIO_EN
#define APP_USB_AUDIO_ENUM_MS    3000u
static audio_dev_base_t *s_audio_dev;
static uint8_t s_usb_audio_requested;
static uint8_t s_audio_checked; /* 本次外供连接已处理过，手动关闭后不抢回 */
static uint32_t s_usb_audio_enum_deadline;
#endif
#if APP_USB_MSC_EN
#define APP_USB_READER_WAIT_MS  3000u
#define APP_USB_FIRST_CMD_MS    1000u   /* USB 启动后的首个存储命令等待上限 */
static uint8_t s_usb_msc_ready;
static uint8_t s_usb_reader_requested;
static uint32_t s_usb_reader_since_ms;
#endif
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
static uint8_t s_usb_external;
#endif

#if APP_USB_MSC_EN || APP_USB_AUDIO_EN
int app_usb_check_enable(app_usb_target_t target)
{
    int rc = ERR_OK;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_usb_lock) return ERR_NOT_READY;
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
    /* 开启前必须拿到有效快照，不能用生命周期轮询缓存的上次外供状态。 */
    app_power_status_t power;
    if (app_power_get_status(&power) != ERR_OK || power.rechecking) return ERR_AGAIN;
    if (power.supply != APP_POWER_SUPPLY_EXTERNAL) return ERR_NO_DEVICE;
#endif
    if (os_svc_mutex_lock(s_usb_lock, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    switch (target) {
#if APP_USB_MSC_EN
    case APP_USB_READER:
#if APP_USB_AUDIO_EN
        if (s_usb_audio_requested) { rc = ERR_LOCKED; break; }
#endif
        if (!s_sd || sd_dev_is_available(s_sd) != ERR_OK) rc = ERR_NODEV;
        break;
#endif
#if APP_USB_AUDIO_EN
    case APP_USB_SOUND:
#if APP_USB_MSC_EN
        if (s_usb_reader_requested) { rc = ERR_LOCKED; break; }
#endif
        if (!s_audio_dev || s_audio_dev->status != AUDIO_DEV_STAT_READY) rc = ERR_NOT_READY;
        break;
#endif
    default: rc = ERR_NOT_SUPPORT; break;
    }
    /* 手机可能忽略串口。读卡器切换为独立 MSC 后，按新会话判断是否枚举成功。 */
    if (rc == ERR_OK && target == APP_USB_SOUND && s_usb_started &&
        usb_device_mode() == USB_DEVICE_MODE_CONSOLE &&
        usb_device_host_configured() != ERR_OK)
        rc = ERR_AGAIN;
    os_svc_mutex_unlock(s_usb_lock);
    return rc;
}
#endif

/* 外供判断：查询失败时保持上次结果，避免电压抖动导致 USB 反复重启。 */
static uint8_t app_usb_external(void)
{
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
    app_power_status_t power;

    if (app_power_get_status(&power) == ERR_OK)
        s_usb_external = power.supply == APP_POWER_SUPPLY_EXTERNAL ? 1u : 0u;
    return s_usb_external;
#else
    return 1u;
#endif
}

/* 持有生命周期锁时查询需求；读卡器枚举等待期间也要保留 USB。 */
static uint8_t app_usb_needed(void)
{
#if APP_USB_AUDIO_EN
    if (s_usb_audio_requested) return 1u;
#endif
#if APP_USB_VCP_EN
    if (usb_cdc_if_is_enabled()) return 1u;
#endif
#if APP_USB_MSC_EN
    if (s_usb_reader_requested) return 1u;
#endif
    return 0u;
}

/* 读卡器只向主机呈现 MSC。退出后按保存的串口开关恢复控制台。 */
static usb_device_mode_t app_usb_requested_mode(void)
{
#if APP_USB_AUDIO_EN
    if (s_usb_audio_requested) return USB_DEVICE_MODE_AUDIO;
#endif
#if APP_USB_MSC_EN
    if (s_usb_reader_requested) return USB_DEVICE_MODE_READER;
#endif
    return USB_DEVICE_MODE_CONSOLE;
}

#if APP_USB_AUDIO_EN
static void app_usb_audio_wait_for_host(void)
{
    s_usb_audio_enum_deadline = os_svc_get_tick_ms() + APP_USB_AUDIO_ENUM_MS;
    if (!s_usb_audio_enum_deadline) s_usb_audio_enum_deadline = 1u;
}

/* 播放服务先撤下 IRQ 使用的会话，再等 DMA 停止并交还耳机输出。 */
static int app_usb_audio_disable(void)
{
    int ret;

    if (!s_usb_audio_requested) return ERR_OK;
    s_usb_audio_requested = 0u;
    s_usb_audio_enum_deadline = 0u;
    ret = usb_audio_svc_stop();
#if APP_PLAYER_EN
    (void)app_player_reserve_usb_audio(0u);
#endif
    return ret;
}

/* 调用方持有生命周期锁。手动/自动开启共用设备检查、播放器预约和失败回滚。 */
static int app_usb_audio_enable(void)
{
    int ret;
    if (s_usb_audio_requested) return ERR_OK;
    if (!app_usb_external() || !s_audio_dev || s_audio_dev->status != AUDIO_DEV_STAT_READY)
        return ERR_NOT_READY;
#if APP_USB_MSC_EN
    if (s_usb_reader_requested) return ERR_LOCKED;
#endif
#if APP_PLAYER_EN
    ret = app_player_reserve_usb_audio(1u);
    if (ret != ERR_OK) return ret;
#endif
    ret = usb_audio_svc_start(s_audio_dev);
    if (ret != ERR_OK) {
#if APP_PLAYER_EN
        (void)app_player_reserve_usb_audio(0u);
#endif
        return ret;
    }
    s_usb_audio_requested = 1u;
    if (s_usb_started && usb_device_mode() == USB_DEVICE_MODE_AUDIO)
        app_usb_audio_wait_for_host();
    return ERR_OK;
}

int app_usb_audio_set(uint8_t enabled)
{
    int ret;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_usb_lock) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_usb_lock, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;
    s_audio_checked = 1u;
    ret = enabled ? app_usb_audio_enable() : app_usb_audio_disable();
    os_svc_mutex_unlock(s_usb_lock);
    return ret;
}

/* 每次外供连接最多自动尝试一次。已有数据通道时等主机配置完成，避免电源适配器
 * 占住耳机。无其他 USB 需求时直接枚举 UAC，超时由原有流程释放音频。 */
static void app_usb_audio_auto_connect(void)
{
    int ret;
    if (s_audio_checked) return;
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
    app_power_status_t power;
    if (app_power_get_status(&power) != ERR_OK || power.rechecking ||
        power.supply != APP_POWER_SUPPLY_EXTERNAL) return;
#endif
    if (!app_settings_usb_audio_auto() || s_usb_audio_requested
#if APP_USB_MSC_EN
        || s_usb_reader_requested
#endif
#if APP_PLAYER_EN
        || app_player_is_busy()
#endif
    ) {
        s_audio_checked = 1u;
        return;
    }
    if (app_usb_needed() && (!s_usb_started || usb_device_host_configured() != ERR_OK)) return;
    s_audio_checked = 1u;
    ret = app_usb_audio_enable();
    if (ret != ERR_OK) LOG_W("[USB] auto audio skipped: %d", ret);
}

int app_usb_audio_get(uint8_t *enabled)
{
    if (!enabled) return ERR_PARAM;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_usb_lock) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_usb_lock, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    *enabled = s_usb_audio_requested;
    os_svc_mutex_unlock(s_usb_lock);
    return ERR_OK;
}

uint8_t app_usb_audio_is_ready(void)
{
    uint8_t ready;

    os_svc_enter_critical();
    ready = s_usb_audio_requested && s_usb_started &&
            usb_device_mode() == USB_DEVICE_MODE_AUDIO &&
            usb_device_host_configured() == ERR_OK;
    os_svc_exit_critical();
    return ready;
}
#endif

#if APP_USB_MSC_EN
static int app_usb_msc_start(void)
{
    int ret;

    if (!s_sd) return ERR_NOT_READY;
    if (s_usb_msc_ready) return ERR_OK;

    ret = usb_msc_svc_init(&s_sd_usb_media);
    if (ret == ERR_OK || ret == ERR_BUSY) s_usb_msc_ready = 1u;
    return ret == ERR_BUSY ? ERR_OK : ret;
}

/* 持有生命周期锁；即使恢复本地卷失败，也撤销读卡器请求。 */
static int app_usb_reader_close(void)
{
    int ret;

    ret = s_usb_msc_ready ? usb_msc_svc_set_enabled(0u) : ERR_OK;
    s_usb_reader_requested = 0u;
    s_usb_reader_pending = 0u;
    return ret;
}

/* 持有生命周期锁，在任务中处理弹出或枚举后的介质交接。 */
static int app_usb_reader_update(void)
{
    int ret;

    if (!s_usb_reader_requested || !s_usb_started ||
        usb_device_mode() != USB_DEVICE_MODE_READER) return 0u;
    if (!s_usb_reader_pending) {
        if (!usb_msc_svc_is_ejected()) return 0u;
        ret = app_usb_reader_close();
        return ret == ERR_OK ? 1 : ret;
    }
    ret = usb_device_host_configured();
    if (ret == ERR_OK) {
#if APP_PLAYER_EN
        /* 导出前再次确认播放会话已释放。 */
        if (app_player_is_busy()) ret = ERR_BUSY;
        else
#endif
        {
            usb_device_msc_rearm();
            ret = usb_msc_svc_set_enabled(1u);
        }
    } else if (ret == ERR_NOT_READY &&
               (uint32_t)(os_svc_get_tick_ms() - s_usb_reader_since_ms) < APP_USB_READER_WAIT_MS) {
        return 0u;
    } else if (ret == ERR_NOT_READY) {
        ret = ERR_TIMEOUT;
    }
    s_usb_reader_pending = 0u;
    if (ret != ERR_OK) {
        s_usb_reader_requested = 0u;
        LOG_W("[USB] reader enable failed: %d", ret);
    }
    return 0u;
}
#endif

/* 启停调用方持有 s_usb_lock；仅冷启动允许等待终端。 */
static int app_usb_start(usb_device_mode_t mode, uint8_t wait)
{
    int ret;

    if (s_usb_started) return ERR_OK;

#if APP_USB_MSC_EN
    if (mode == USB_DEVICE_MODE_READER && s_sd) {
        ret = app_usb_msc_start();
        if (ret != ERR_OK) return ret;
    }
#endif

    ret = usb_device_init(mode);
    if (ret != ERR_OK && ret != ERR_BUSY) return ret;

    s_usb_started = 1u;
    if (ret == ERR_BUSY) return ERR_OK;
#if APP_USB_AUDIO_EN
    if (mode == USB_DEVICE_MODE_AUDIO && s_usb_audio_requested)
        app_usb_audio_wait_for_host();
#endif
#if APP_USB_MSC_EN
    /* 切换模式的断开间隔不计入读卡器的枚举和首命令等待时间。 */
    if (mode == USB_DEVICE_MODE_READER && s_usb_reader_pending)
        s_usb_reader_since_ms = os_svc_get_tick_ms();
#endif
#if APP_LOG_USB_CDC_EN
    if (wait && APP_USB_BOOT_WAIT_MS && usb_cdc_if_is_enabled()) {
        int wait_ret = usb_cdc_if_wait_open(APP_USB_BOOT_WAIT_MS);

        if (wait_ret == ERR_TIMEOUT)
            LOG_I("[USB] console wait expired; continue");
        else if (wait_ret != ERR_OK)
            LOG_W("[USB] console wait failed: %d", wait_ret);
    }
#else
    (void)wait;
#endif
    return ERR_OK;
}

static int app_usb_stop(void)
{
    int ret;

#if APP_USB_MSC_EN
    uint8_t enabled = 0u;

    if (usb_device_mode() == USB_DEVICE_MODE_READER && s_usb_msc_ready) {
        if (usb_msc_svc_get_enabled(&enabled) != ERR_OK) return ERR_NOT_READY;
        if (enabled) {
            ret = usb_msc_svc_set_enabled(0u);
            if (ret != ERR_OK) return ret;
        }
    }
#endif

    ret = usb_device_deinit();
    s_usb_started = 0u;
    return ret;
}

/* 开启只提交请求，主任务在枚举成功后交接 SD；取消不等待枚举。 */
int app_usb_reader_set(uint8_t enabled)
{
#if APP_USB_MSC_EN
    int ret;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_usb_lock) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_usb_lock, OS_WAIT_FOREVER) != ERR_OK) return ERR_BUSY;

    if (enabled) {
#if APP_USB_AUDIO_EN
        /* 声卡关闭后可先排队，介质交接等读卡器枚举完成。 */
        if (s_usb_audio_requested) {
            ret = ERR_LOCKED;
            goto done;
        }
#endif
        if (!app_usb_external()) {
            ret = ERR_NOT_READY;
            goto done;
        }
        ret = app_usb_msc_start();
        if (ret != ERR_OK || s_usb_reader_requested) goto done;
        s_usb_reader_requested = 1u;
#if APP_USB_AUDIO_EN
        s_audio_checked = 1u;
#endif
        s_usb_reader_pending = 1u;
        s_usb_reader_since_ms = os_svc_get_tick_ms();
        ret = ERR_OK;
    } else {
        ret = app_usb_reader_close();
        if (!app_usb_needed() && s_usb_started) {
            int stop_ret = app_usb_stop();
            if (ret == ERR_OK) ret = stop_ret;
        }
    }

done:
    os_svc_mutex_unlock(s_usb_lock);
    return ret;
#else
    (void)enabled;
    return ERR_NOT_SUPPORT;
#endif
}

/* 菜单反映请求状态；后台开启失败、失去外供或主机弹出时清零。 */
int app_usb_reader_get(uint8_t *enabled)
{
    if (!enabled) return ERR_PARAM;
#if APP_USB_MSC_EN
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_usb_lock) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_usb_lock, 0u) != ERR_OK) return ERR_BUSY;
    *enabled = s_usb_reader_requested;
    os_svc_mutex_unlock(s_usb_lock);
    return ERR_OK;
#else
    return ERR_NOT_SUPPORT;
#endif
}

/* UI 任务负责卷交接，避免既有卸载清理等待阻塞主任务的按键扫描。 */
int app_usb_reader_poll(void)
{
    int ejected = 0;

#if APP_USB_MSC_EN
    if (os_svc_in_isr() || !s_usb_lock) return 0u;
    if (os_svc_mutex_lock(s_usb_lock, 0u) != ERR_OK) return 0u;
    if (app_usb_external()) ejected = app_usb_reader_update();
    os_svc_mutex_unlock(s_usb_lock);
#endif
    return ejected;
}

static void app_usb_gate_init(void)
{
    int ret;
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
    uint8_t external = 0u;
#endif

    if (!s_usb_lock) return;
    if (os_svc_mutex_lock(s_usb_lock, OS_WAIT_FOREVER) != ERR_OK) return;
    if (!app_usb_needed()) goto done;
#if APP_USB_GATE_BY_POWER && APP_POWER_EN
    if (app_power_probe_external(&external) != ERR_OK) {
        LOG_W("[USB] SYS probe failed; defer USB init");
        goto done;
    }
    s_usb_external = external;
    if (!external) goto done;
#endif

    ret = app_usb_start(app_usb_requested_mode(), 1u);
    if (ret != ERR_OK) {
        s_usb_retry_ms = os_svc_get_tick_ms() + 5000u;
        LOG_W("[USB] init failed: %d; retry later", ret);
    }
done:
    os_svc_mutex_unlock(s_usb_lock);
}

void app_usb_init(void)
{
#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
    int ret = app_settings_usb_init();
    if (ret != ERR_OK) LOG_E("[BOOT] USB settings load failed: %d", ret);
#endif
    s_usb_lock = os_svc_mutex_create();
    if (!s_usb_lock) LOG_E("[USB] lifecycle lock create failed");
    app_usb_gate_init();
}

#if APP_USB_AUDIO_EN
void app_usb_set_audio_device(audio_dev_base_t *dev)
{
    s_audio_dev = dev;
}
#endif

#if APP_USB_MSC_EN
int app_usb_set_sd_device(sd_dev_t *dev)
{
    if (!dev) return ERR_PARAM;
    s_sd = dev;
    return s_usb_started && usb_device_mode() == USB_DEVICE_MODE_READER ?
           app_usb_msc_start() : ERR_OK;
}
#endif

#if APP_UI_EN && APP_POWER_EN && APP_IDLE_LOW_POWER_EN
int app_usb_idle_acquire(void)
{
    uint8_t busy;

    /* 调用方已持有播放器和卷的空闲锁，尝试获取 USB 锁时不能阻塞。 */
    if (!s_usb_lock || os_svc_mutex_lock(s_usb_lock, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    busy = s_usb_started;
#if APP_USB_AUDIO_EN
    busy |= s_usb_audio_requested;
#endif
#if APP_USB_MSC_EN
    busy |= s_usb_reader_requested;
#endif
    if (!busy) return ERR_OK;
    os_svc_mutex_unlock(s_usb_lock);
    return ERR_BUSY;
}

void app_usb_idle_release(void)
{
    os_svc_mutex_unlock(s_usb_lock);
}
#endif

/* 非阻塞轮询需求与枚举，不在菜单回调或按键扫描中等待主机。 */
void app_usb_update(void)
{
    usb_device_mode_t mode;
    uint32_t now;
    int ret;
    uint8_t reconnect = 0u;

    if (!s_usb_lock) return;
    if (os_svc_mutex_lock(s_usb_lock, 0u) != ERR_OK) return;
    now = os_svc_get_tick_ms();
    if (!app_usb_external()) {
#if APP_USB_AUDIO_EN
        s_audio_checked = 0u;
        ret = app_usb_audio_disable();
        if (ret != ERR_OK) LOG_W("[USB] audio stop: %d", ret);
#endif
#if APP_USB_MSC_EN
        s_usb_reader_requested = 0u;
        s_usb_reader_pending = 0u;
#endif
        goto stop;
    }
#if APP_USB_AUDIO_EN
    app_usb_audio_auto_connect();
#endif
    if (!app_usb_needed()) goto stop;
    mode = app_usb_requested_mode();
    if (s_usb_started && usb_device_mode() != mode) {
        reconnect = 1u;
        goto stop;
    }

    if (!s_usb_started) {
        if (s_usb_retry_ms != 0u && (int32_t)(now - s_usb_retry_ms) < 0) goto done;
        ret = app_usb_start(mode, 0u);
        if (ret != ERR_OK) {
            s_usb_retry_ms = now + 5000u;
#if APP_USB_AUDIO_EN
            if (s_usb_audio_requested) {
                (void)app_usb_audio_disable();
                s_usb_retry_ms = now + APP_USB_RECONNECT_MS;
            }
#endif
#if APP_USB_MSC_EN
            s_usb_reader_requested = 0u;
            s_usb_reader_pending = 0u;
#endif
            LOG_W("[USB] init failed: %d; retry later if needed", ret);
            goto done;
        }
        s_usb_retry_ms = 0u;
        LOG_I("[USB] connected");
        /* 启动时会重置枚举计时起点，需重新取时以免无符号时间差下溢。 */
        now = os_svc_get_tick_ms();
    }

#if APP_USB_AUDIO_EN
    /* 主机复位给重新枚举留出时间。已配置的挂起状态仍视为连接。 */
    if (s_usb_audio_requested && !s_usb_audio_enum_deadline &&
        usb_device_host_configured() != ERR_OK) app_usb_audio_wait_for_host();
    if (s_usb_audio_enum_deadline) {
        ret = usb_device_host_configured();
        if (ret == ERR_OK) {
            s_usb_audio_enum_deadline = 0u;
        } else if (ret == ERR_HW || (int32_t)(now - s_usb_audio_enum_deadline) >= 0) {
            LOG_W("[USB] audio enumeration failed: %d", ret == ERR_HW ? ret : ERR_TIMEOUT);
            (void)app_usb_audio_disable();
            if (ret == ERR_HW) {
                reconnect = app_usb_needed();
                goto stop;
            }
        }
    }
#endif

#if APP_USB_MSC_EN
#if APP_UI_EN
    /* UI 任务交接介质。主任务只撤销超过期限仍未完成枚举的请求。 */
    if (s_usb_reader_pending && usb_device_mode() == USB_DEVICE_MODE_READER &&
        usb_device_host_configured() != ERR_OK &&
        (uint32_t)(now - s_usb_reader_since_ms) >= APP_USB_READER_WAIT_MS) {
        uint8_t state = USB_DEVICE_STATE_DISCONNECTED;
        int status = usb_device_get_state(&state);

        s_usb_reader_pending = 0u;
        s_usb_reader_requested = 0u;
        LOG_W("[USB] reader enumeration timed out: state=%u rc=%d",
              (unsigned)state, status);
    }
#else
    (void)app_usb_reader_update();
#endif
#if USBD_MSC_DEFER_FIRST_CBW
    if (s_usb_reader_requested && usb_device_mode() == USB_DEVICE_MODE_READER)
        usb_device_msc_poll((uint32_t)(now - s_usb_reader_since_ms) >= APP_USB_FIRST_CMD_MS);
#endif
#endif
    if (app_usb_needed()) goto done;

stop:
    s_usb_retry_ms = 0u;
    if (s_usb_started) {
        ret = app_usb_stop();
        if (!s_usb_started) {
            if (reconnect) s_usb_retry_ms = os_svc_get_tick_ms() + APP_USB_RECONNECT_MS;
            s_usb_stop_warned = 0u;
            if (ret == ERR_OK) LOG_I("[USB] stopped");
            else LOG_W("[USB] stop: %d", ret);
        } else if (!s_usb_stop_warned) {
            LOG_W("[USB] stop deferred: %d", ret);
            s_usb_stop_warned = 1u;
        }
    }
done:
    os_svc_mutex_unlock(s_usb_lock);
}
#else

/* 未编译 USB 时保留公共入口，避免调用方依赖链接裁剪细节。 */
int app_usb_reader_set(uint8_t enabled)
{
    (void)enabled;
    return ERR_NOT_SUPPORT;
}

/* 无 USB 时不改写输出。 */
int app_usb_reader_get(uint8_t *enabled)
{
    return enabled ? ERR_NOT_SUPPORT : ERR_PARAM;
}

/* 未编译 USB 时无介质交接需要处理。 */
int app_usb_reader_poll(void)
{
    return 0u;
}
#endif /* APP_USB_EN */
