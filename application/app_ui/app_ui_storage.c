/**
 * @file    app_ui_storage.c
 * @brief   存储页面实现
 */

#include "app_ui_storage.h"

#include "app_config.h"
#include "app_main.h"
#include "app_settings_usb.h"
#include "app_ui_menu.h"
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
int16_t g_app_storage_audio_volume = APP_USB_AUDIO_VOLUME_DEFAULT;
static uint8_t s_audio_volume_dirty;

void app_storage_set_audio_mode(void)
{
    uint8_t desired = g_app_storage_audio_on;
    uint8_t actual = !desired;
    uint8_t chinese = wegui.setting.language == zh_CN;
    int ret;

#if APP_UI_EN && APP_PLAYER_EN
    if (desired && !app_player_ui_require_stopped()) {
        g_app_storage_audio_on = 0u;
        return;
    }
#endif
    ret = app_usb_audio_set(desired);
    if (ret == ERR_OK) actual = desired;
    (void)app_usb_audio_get(&actual);
    g_app_storage_audio_on = actual;
    if (ret == ERR_OK) return;

#if APP_UI_EN && APP_PLAYER_EN
    if (ret == ERR_BUSY && desired && !app_player_ui_require_stopped()) return;
#endif
    LOG_W("USB audio set %u failed: %d", (unsigned)desired, ret);
    char *text = chinese ? "设置失败" : "Settings failed";
    if (ret == ERR_LOCKED) text = chinese ? "关USB读卡器" : "Turn off USB reader";
    if (ret == ERR_NOT_READY) text = chinese ? "USB未就绪" : "USB not ready";
    wegui_push_message_tip(0, text, 2000u);
}

void app_storage_audio_volume_change(void)
{
    app_settings_usb_set_audio_volume((uint8_t)g_app_storage_audio_volume);
    s_audio_volume_dirty = 1u;
}

void app_storage_audio_volume_save(void)
{
    int ret;

    if (!s_audio_volume_dirty) return;
    ret = app_settings_usb_save_audio_volume();
    if (ret == ERR_OK) {
        s_audio_volume_dirty = 0u;
    } else {
        LOG_W("USB audio volume save failed: %d", ret);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "保存失败" : "Save failed", 2000u);
    }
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

/* 读卡器请求由后台等待枚举；播放占用时只提示，不代用户停止。 */
void app_storage_set_usb_mode(void)
{
#if APP_USB_MSC_EN
    uint8_t desired = g_app_storage_usb_on ? 1u : 0u;
    uint8_t actual = 0u;
    int rc;

#if APP_UI_EN && APP_PLAYER_EN
    if (desired && !app_player_ui_require_stopped()) {
        (void)app_usb_reader_get(&actual);
        g_app_storage_usb_on = actual;
        return;
    }
#endif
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

/* 刷新 SD 状态/容量（只读查询：在位检测 + 卷挂载状态，容量仅在已挂载时读取） */
static void storage_refresh_sd(void)
{
    sd_dev_t *sd;
    fs_vol_t *vol;
    uint8_t   mounted = 0;
    uint32_t  total_kb = 0;
    uint32_t  free_kb  = 0;
    uint8_t chinese = wegui.setting.language == zh_CN;
#if APP_USB_MSC_EN
    if (g_app_storage_usb_on) {
        const char *text = usb_msc_svc_is_ejected() ?
            (chinese ? "已弹出" : "Ejected") : (chinese ? "读卡器" : "USB mode");
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", text);
        snprintf(g_app_storage_sd_total, sizeof(g_app_storage_sd_total), "--");
        snprintf(g_app_storage_sd_free, sizeof(g_app_storage_sd_free), "--");
        return;
    }
#endif

    sd = sd_dev_registry_get(APP_SD0_DEV_NAME);

    if (sd == NULL) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", chinese ? "未就绪" : "Not ready");
    } else if (sd_dev_is_available(sd) != ERR_OK) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", chinese ? "未插入" : "No card");
    } else if (fs_vol_svc_status(APP_SD0_DRIVE) != ERR_OK) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", chinese ? "已插入" : "Inserted");
    } else {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", chinese ? "已挂载" : "Mounted");
        mounted = 1;
    }

    vol = mounted ? fs_svc_vol_find(APP_SD0_DRIVE) : NULL;
    if ((vol != NULL) && (fs_svc_disk_free(vol, &total_kb, &free_kb) == ERR_OK)) {
        fmt_size_kb(total_kb, g_app_storage_sd_total, sizeof(g_app_storage_sd_total));
        fmt_size_kb(free_kb, g_app_storage_sd_free, sizeof(g_app_storage_sd_free));
    } else {
        snprintf(g_app_storage_sd_total, sizeof(g_app_storage_sd_total), "--");
        snprintf(g_app_storage_sd_free, sizeof(g_app_storage_sd_free), "--");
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
#if APP_USB_AUDIO_EN
    g_app_storage_audio_volume = app_settings_usb_get_audio_volume();
#endif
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
        uint8_t present, ready;
        if (fs_vol_svc_get_state(APP_SD0_DRIVE, &present, &ready) == ERR_OK && !present)
            tip = chinese ? "请插入SD卡" : "Insert SD card";
        else
            tip = chinese ? "SD卡未就绪" : "SD not ready";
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
    static char capacity[64];

    app_storage_begin();
    snprintf(capacity, sizeof(capacity), wegui.setting.language == zh_CN ?
             "总容量:%s\n剩余容量:%s" : "Total:%s\nFree:%s",
             g_app_storage_sd_total, g_app_storage_sd_free);
    wegui_push_message_tip(0, capacity, 3000u);
}
