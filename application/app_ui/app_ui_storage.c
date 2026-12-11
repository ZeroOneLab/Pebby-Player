/**
 * @file    app_ui_storage.c
 * @brief   存储页面实现
 */

#include "app_ui_storage.h"

#include "app_config.h"
#include "app_usb.h"
#include "app_settings_usb.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#if APP_UI_EN && APP_PLAYER_EN
#include "app_ui_player.h"
#endif

#include "board_config.h"

#include "fs_svc.h"
#include "fs_vol_svc.h"

#if APP_FLASH0_DEV_EN
#include "flash_dev.h"
#endif
#include "sd_dev.h"

#if APP_USB_MSC_EN
#include "usb_msc_svc.h"
#endif

#include "os_svc.h"

#define LOG_TAG "app_ui_storage"
#include "log_svc.h"

#include <stdio.h>

/* ================================================================
 *  显示缓冲
 * ================================================================ */

char g_app_storage_sd_stat[16]    = "--";
char g_app_storage_sd_total[16]   = "--";
char g_app_storage_sd_free[16]    = "--";
char g_app_storage_flash_size[16] = "--";

static uint32_t s_tick_ms;     /**< 上次刷新时刻 */
static int s_sd_capacity_result = ERR_NOT_READY;
#if APP_FLASH0_DEV_EN
static uint8_t  s_flash_ready; /**< 闪存信息已填充标志 */
#endif

/* ================================================================
 *  U 盘模式开关（RAM 状态，默认关；不持久化）
 * ================================================================ */

uint8_t g_app_storage_usb_on;   /**< 读卡器请求：0=关 / 1=等待枚举或已开启 */
uint8_t g_app_storage_cdc_on = 1u;

#if APP_USB_AUDIO_EN
uint8_t g_app_storage_audio_on;

static void storage_set_audio_mode(uint8_t desired)
{
    uint8_t actual = !desired;
    uint8_t chinese = wegui.setting.language == zh_CN;
    int ret;

    ret = app_usb_audio_set(desired);
    if (ret == ERR_OK) actual = desired;
    (void)app_usb_audio_get(&actual);
    g_app_storage_audio_on = actual;
    if (ret == ERR_OK) return;

    LOG_W("USB audio set %u failed: %d", (unsigned)desired, ret);
    char *text = chinese ? "设置失败" : "Settings failed";
    if (ret == ERR_LOCKED) text = chinese ? "关USB读卡器" : "Turn off USB reader";
    if (ret == ERR_NOT_READY) text = chinese ? "USB未就绪" : "USB not ready";
    wegui_push_message_tip(0, text, 2000u);
}

void app_storage_enable_audio(void)
{
    storage_set_audio_mode(1u);
}

void app_storage_set_audio_mode(void)
{
#if APP_UI_EN && APP_PLAYER_EN
    if (g_app_storage_audio_on) {
        g_app_storage_audio_on = 0u;
        app_player_ui_stop_then(APP_PLAYER_UI_STOP_FOR_USB_AUDIO);
        return;
    }
#endif
    storage_set_audio_mode(g_app_storage_audio_on);
}

#endif

/* 通信开关可在离线时保存；写入失败回读原状态并提示。 */
void app_storage_set_cdc_mode(void)
{
    int ret = app_settings_usb_set_enabled(g_app_storage_cdc_on);
    g_app_storage_cdc_on = app_settings_usb_get_enabled();
    if (ret != ERR_OK) {
        LOG_W("USB console setting failed: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "保存失败" : "Save failed", 2000u);
    }
}

#if APP_USB_MSC_EN
/* 读卡器请求由后台等待枚举。 */
static void storage_set_usb_mode(uint8_t desired)
{
    uint8_t actual = 0u;
    int rc;

    rc = app_usb_reader_set(desired);
    actual = rc == ERR_OK ? desired : (desired ? 0u : 1u);
    (void)app_usb_reader_get(&actual);
    g_app_storage_usb_on = actual;

    if (rc != ERR_OK) {
        LOG_E("reader set %u failed: %d", (unsigned)desired, rc);
        if (desired) {
            char *text = wegui.setting.language == zh_CN ?
                (rc == ERR_NOT_READY ? "USB未就绪" : "设置失败") :
                (rc == ERR_NOT_READY ? "USB not ready" : "Settings failed");
#if APP_USB_AUDIO_EN
            if (rc == ERR_LOCKED) text = wegui.setting.language == zh_CN ?
                "请先关声卡" : "Turn off USB audio";
#endif
            wegui_push_message_tip(0, text, 2000);
        }
    }
    s_tick_ms = os_svc_get_tick_ms() - 2000u;
}

void app_storage_enable_reader(void)
{
    storage_set_usb_mode(1u);
}
#endif

void app_storage_set_usb_mode(void)
{
#if APP_USB_MSC_EN
#if APP_UI_EN && APP_PLAYER_EN
    if (g_app_storage_usb_on) {
        g_app_storage_usb_on = 0u;
        app_player_ui_stop_then(APP_PLAYER_UI_STOP_FOR_USB_READER);
        return;
    }
#endif
    storage_set_usb_mode(g_app_storage_usb_on);
#else
    g_app_storage_usb_on = 0u;
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                           "暂不支持" : "Not supported", 2000);
#endif
}

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 容量格式化：KB → 自动换算 GB/MB/KB（结果写入 buf） */
static void fmt_size_kb(uint32_t kb, char *buf, uint32_t size)
{
    uint32_t mb = kb / 1024u;

    if (mb >= 1024u) {
        snprintf(buf, size, "%lu.%luGB",
                 (unsigned long)(mb / 1024u),
                 (unsigned long)((mb % 1024u) * 10u / 1024u));
    } else if (mb >= 1u) {
        snprintf(buf, size, "%luMB", (unsigned long)mb);
    } else {
        snprintf(buf, size, "%luKB", (unsigned long)kb);
    }
}

static char *storage_sd_reason(fs_vol_mount_state_t state, int error)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    switch (state) {
    case FS_VOL_ABSENT: return chinese ? "请插入SD卡" : "Insert SD card";
    case FS_VOL_DETECTING: return chinese ? "正在识别SD卡" : "Detecting SD card";
    case FS_VOL_SUSPENDED: return chinese ? "请安全弹出SD卡" : "Safely eject SD";
    case FS_VOL_INIT_FAILED:
        return error == ERR_TIMEOUT ? (chinese ? "SD卡初始化超时" : "SD init timed out") :
                                     (chinese ? "SD卡初始化失败" : "SD init failed");
    case FS_VOL_MOUNT_FAILED:
        if (error == ERR_FS_CORRUPT)
            return chinese ? "文件系统无法识别" : "Unknown filesystem";
        return error == ERR_TIMEOUT ? (chinese ? "SD卡挂载超时" : "SD mount timed out") :
                                     (chinese ? "SD卡挂载失败" : "SD mount failed");
    default: return chinese ? "SD卡状态已变化" : "SD card changed";
    }
}

char *app_storage_sd_unavailable_text(uint8_t with_heading)
{
    fs_vol_mount_state_t state;
    int error;
    uint8_t chinese = wegui.setting.language == zh_CN;
    int rc = fs_vol_svc_get_mount_state(APP_SD0_DRIVE, &state, &error);

    if (rc == ERR_OK) {
        char *reason = storage_sd_reason(state, error);
        if (!with_heading || (state != FS_VOL_INIT_FAILED && state != FS_VOL_MOUNT_FAILED))
            return reason;
        return app_ui_screen_message_text(chinese ? "SD卡无法使用\n%s" : "SD unavailable\n%s", reason);
    }
    if (rc == ERR_BUSY) {
        sd_dev_t *sd = sd_dev_registry_get(APP_SD0_DEV_NAME);
        if (sd) return storage_sd_reason(sd_dev_is_available(sd) == ERR_OK ?
                                        FS_VOL_DETECTING : FS_VOL_ABSENT, ERR_OK);
    }
    return chinese ? "SD卡未就绪" : "SD not ready";
}

/* 容量仅在已挂载时读取。 */
static void storage_refresh_sd(void)
{
    fs_vol_mount_state_t state;
    int error;
    int rc = fs_vol_svc_get_mount_state(APP_SD0_DRIVE, &state, &error);
    const char *status;
    uint32_t total_kb, free_kb;
    uint8_t chinese = wegui.setting.language == zh_CN;

    s_sd_capacity_result = ERR_NOT_READY;
    snprintf(g_app_storage_sd_total, sizeof(g_app_storage_sd_total), "--");
    snprintf(g_app_storage_sd_free, sizeof(g_app_storage_sd_free), "--");
#if APP_USB_MSC_EN
    if (g_app_storage_usb_on) {
        const char *text = usb_msc_svc_is_ejected() ?
            (chinese ? "已弹出" : "Ejected") : (chinese ? "读卡器" : "USB mode");
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", text);
        s_sd_capacity_result = ERR_LOCKED;
        return;
    }
#endif

    if (rc != ERR_OK) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", chinese ? "未就绪" : "Not ready");
        return;
    }
    switch (state) {
    case FS_VOL_ABSENT: status = chinese ? "未插入" : "No card"; break;
    case FS_VOL_DETECTING: status = chinese ? "识别中" : "Detecting"; break;
    case FS_VOL_MOUNTED: status = chinese ? "已挂载" : "Mounted"; break;
    case FS_VOL_SUSPENDED: status = chinese ? "读卡器" : "USB mode"; break;
    case FS_VOL_INIT_FAILED: status = chinese ? "初始化失败" : "Init failed"; break;
    default: status = error == ERR_FS_CORRUPT ? (chinese ? "格式不识别" : "Unknown format") :
                                               (chinese ? "挂载失败" : "Mount failed"); break;
    }
    snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", status);
    if (state != FS_VOL_MOUNTED) return;

    fs_vol_t *vol = fs_svc_vol_find(APP_SD0_DRIVE);
    s_sd_capacity_result = vol ? fs_svc_disk_free(vol, &total_kb, &free_kb) : ERR_NOT_READY;
    if (s_sd_capacity_result == ERR_OK) {
        fmt_size_kb(total_kb, g_app_storage_sd_total, sizeof(g_app_storage_sd_total));
        fmt_size_kb(free_kb, g_app_storage_sd_free, sizeof(g_app_storage_sd_free));
    } else {
        snprintf(g_app_storage_sd_total, sizeof(g_app_storage_sd_total), "%s", chinese ? "读取失败" : "Read failed");
        snprintf(g_app_storage_sd_free, sizeof(g_app_storage_sd_free), "%s", g_app_storage_sd_total);
    }
}

/* 填充闪存容量（仅首次；显示芯片标称容量，KV 区只占其中 32KB） */
#if APP_FLASH0_DEV_EN
static void storage_fill_flash(void)
{
    if (s_flash_ready) return;
    s_flash_ready = 1;

    if (flash_dev_registry_get(APP_FLASH0_DEV_NAME) == NULL) return;

    fmt_size_kb(BOARD_CHIP_FLASH_TOTAL_SIZE / 1024u,
                g_app_storage_flash_size, sizeof(g_app_storage_flash_size));
}
#endif

/* ================================================================
 *  页面回调
 * ================================================================ */

/* 首次进入页面立即同步状态，后续循环继续节流。 */
void app_storage_begin(void)
{
    g_app_storage_cdc_on = app_settings_usb_get_enabled();
    s_tick_ms = os_svc_get_tick_ms() - 2000u;
    app_storage_loop();
}

#if WEGUI_FB_EN
static uint32_t s_browse_generation;
static uint8_t s_browsing;

/* 只读浏览中，确认文件行无需执行操作。 */
static void storage_file_selected(const char *path)
{
    (void)path;
}

/* 检查本地卷归属和代次，避免拔卡或交接后继续沿用旧目录。 */
void app_storage_browse_loop(void)
{
    uint32_t generation;
    uint8_t usb_on = 0u;
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *tip = NULL;

#if APP_USB_MSC_EN
    (void)app_usb_reader_get(&usb_on);
#endif
    if (usb_on) {
        tip = chinese ? "请从电脑\n安全弹出SD卡" : "Safely eject SD\non the computer";
    } else {
        int rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);

        if (rc == ERR_OK && (!s_browsing || s_browse_generation == generation)) {
            if (!s_browsing) {
                fb_set_path(APP_SD0_DRIVE);
                fb_set_callback(storage_file_selected);
                fb_begin();
                s_browse_generation = generation;
                s_browsing = 1u;
            }
            return;
        }
        tip = app_storage_sd_unavailable_text(1u);
    }

    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
    wegui_push_message_tip(0, tip, 2000);
}

void app_storage_browse_quit(void)
{
    if (s_browsing) fb_quit();
    s_browsing = 0u;
}
#endif

/* 循环回调：闪存容量首刷 + SD 信息 2s 节流刷新 */
void app_storage_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();
#if APP_USB_AUDIO_EN
    if (wegui.menu == &m_usb) {
        uint8_t audio_on;

        if (app_usb_audio_get(&audio_on) == ERR_OK) {
            if (g_app_storage_audio_on && !audio_on)
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "USB未就绪" : "USB not ready", 2000u);
            g_app_storage_audio_on = audio_on;
        }
    }
#endif
#if APP_FLASH0_DEV_EN
    storage_fill_flash();
#endif

    /* 2s 节流：容量/挂载状态变化缓慢，刷新频率只影响显示滞后 */
    if ((now - s_tick_ms) < 2000u) return;
    s_tick_ms = now;

#if APP_USB_MSC_EN
    {
        uint8_t usb_on = 0u;

        /* 枚举失败或失去外供时后台取消请求，提示一次并取消勾选。 */
        if (app_usb_reader_get(&usb_on) == ERR_OK) {
            if (g_app_storage_usb_on && !usb_on)
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "USB未就绪" : "USB not ready", 2000u);
            g_app_storage_usb_on = usb_on;
        }
    }
#endif
    storage_refresh_sd();
}

/* 一个弹窗同时显示总容量与剩余容量；缓冲在提示关闭前保持有效。 */
void app_storage_show_capacity(void)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *capacity;
    const char *reason;

    app_storage_begin();
    if (s_sd_capacity_result == ERR_OK) {
        capacity = app_ui_screen_message_text(chinese ? "总容量:%s\n剩余容量:%s" : "Total:%s\nFree:%s",
                                              g_app_storage_sd_total, g_app_storage_sd_free);
    } else {
        switch (s_sd_capacity_result) {
        case ERR_IO: reason = chinese ? "SD卡读取异常" : "SD read error"; break;
        case ERR_TIMEOUT: reason = chinese ? "SD卡读取超时" : "SD read timed out"; break;
        case ERR_NOT_READY: reason = app_storage_sd_unavailable_text(0u); break;
        case ERR_LOCKED: reason = chinese ? "读卡器已开启" : "Card reader active"; break;
        case ERR_FS_CORRUPT: reason = chinese ? "文件系统异常" : "Filesystem error"; break;
        default: reason = chinese ? "无法查询文件系统" : "Filesystem error"; break;
        }
        capacity = app_ui_screen_message_text(chinese ? "容量读取失败\n%s" : "Capacity failed\n%s", reason);
    }
    wegui_push_message_tip(0, capacity, 3000u);
}
