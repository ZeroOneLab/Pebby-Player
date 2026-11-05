/**
 * @file    app_ui_storage.c
 * @brief   存储页面实现
 */

#include "app_ui_storage.h"

#include "app_config.h"
#include "app_main.h"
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
#include "usb_device.h"
#include "usb_msc_svc.h"
#endif

#include "os_svc.h"

#define LOG_TAG "app_ui_storage"
#include "log_svc.h"

#include <stdio.h>

/* ================================================================
 *  显示缓冲
 * ================================================================ */

char g_app_storage_sd_stat[16]    = "未就绪";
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

uint8_t g_app_storage_usb_on;   /**< 0=U盘模式关（默认）/ 1=开 */

/* 读卡器需独占介质；播放仍占用时只提示，不代用户停止。 */
void app_storage_set_usb_mode(void)
{
#if APP_USB_MSC_EN
    uint8_t desired = g_app_storage_usb_on ? 1u : 0u;
    uint8_t actual = 0u;
    int rc;

    if (desired && usb_device_host_on_bus() != ERR_OK) {
        g_app_storage_usb_on = 0u;
        wegui_push_message_tip(0, "USB未就绪", 2000);
        return;
    }

#if APP_UI_EN && APP_PLAYER_EN
    if (desired && !app_player_ui_require_stopped()) {
        (void)usb_msc_svc_get_enabled(&actual);
        g_app_storage_usb_on = actual;
        return;
    }
#endif
    rc = app_usb_reader_set(desired);
    (void)usb_msc_svc_get_enabled(&actual);
    g_app_storage_usb_on = actual;

    if (rc != ERR_OK) {
        LOG_E("reader set %u failed: %d", (unsigned)desired, rc);
        if (desired)
            wegui_push_message_tip(0, rc == ERR_NOT_READY ? "USB未就绪" : "设置失败", 2000);
    }
    s_tick_ms = os_svc_get_tick_ms() - 2000u;
#else
    g_app_storage_usb_on = 0u;
    wegui_push_message_tip(0, "暂不支持", 2000);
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
#if APP_USB_MSC_EN
    if (g_app_storage_usb_on) {
        const char *text = usb_msc_svc_is_ejected() ? "Ejected" : "读卡器";
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", text);
        snprintf(g_app_storage_sd_total, sizeof(g_app_storage_sd_total), "--");
        snprintf(g_app_storage_sd_free, sizeof(g_app_storage_sd_free), "--");
        return;
    }
#endif

    sd = sd_dev_registry_get(APP_SD0_DEV_NAME);

    if (sd == NULL) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "未就绪");
    } else if (sd_dev_is_available(sd) != ERR_OK) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "未插入");
    } else if (fs_vol_svc_status(APP_SD0_DRIVE) != ERR_OK) {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "已插入");
    } else {
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "已挂载");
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

/* 循环回调：闪存容量首刷 + SD 信息 2s 节流刷新 */
void app_storage_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();
#if APP_FLASH0_DEV_EN
    storage_fill_flash();
#endif

    /* 2s 节流：容量/挂载状态变化缓慢，刷新频率只影响显示滞后 */
    if ((now - s_tick_ms) < 2000u) return;
    s_tick_ms = now;

#if APP_USB_MSC_EN
    {
        uint8_t usb_on = 0u;

        /* USB 拔掉时后台会强制关读卡器，界面状态跟随实际值。 */
        if (usb_msc_svc_get_enabled(&usb_on) == ERR_OK)
            g_app_storage_usb_on = usb_on;
    }
#endif
    storage_refresh_sd();
}

/* ================================================================
 *  文件浏览器
 * ================================================================ */

/* 浏览器里选中普通文件的回调。
 * 播放器/文件打开通路尚未移植，这里只给出明确提示，不做任何打开动作 */
static void storage_file_selected(const char *path)
{
    LOG_I("file selected: %s", path);

    wegui_push_message_tip(0, "暂不支持播放", 2000);
}

/* 进入文件浏览器：注册文件选中回调 + 确认 SD 卷挂载状态 */
void app_storage_browse_begin(void)
{
    uint8_t mounted = (fs_vol_svc_status(APP_SD0_DRIVE) == ERR_OK) ? 1u : 0u;
#if APP_USB_MSC_EN
    uint8_t usb_on = 0u;

    if (usb_msc_svc_get_enabled(&usb_on) == ERR_OK)
        g_app_storage_usb_on = usb_on;
#endif

    fb_set_path(APP_SD0_DRIVE);
    fb_set_callback(storage_file_selected);
    fb_begin();

    if (g_app_storage_usb_on) {
        wegui_push_message_tip(0, "关USB读卡器", 2000);
    } else if (!mounted) {
        /* 未挂载时目录项为 0，明确提示原因。 */
        wegui_push_message_tip(0, "SD卡未就绪", 2000);
    }
}

/* 退出文件浏览器：清理浏览状态 */
void app_storage_browse_quit(void)
{
    fb_quit();
}
