/**
 * @file    app_ui_storage.c
 * @brief   存储页面实现
 */

#include "app_ui_storage.h"

#include "app_config.h"
#include "app_media.h"
#include "app_usb.h"
#include "app_settings_usb.h"
#include "lcd_wegui_menu_mlist.h"
#include "wegui_4key_port.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#if APP_UI_EN && APP_PLAYER_EN
#include "app_player.h"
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
#include <string.h>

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
uint8_t g_app_storage_cdc_on = APP_USB_CDC_DEFAULT;

#if APP_USB_MSC_EN || APP_USB_AUDIO_EN
static uint8_t storage_can_enable(app_usb_target_t target)
{
    const int rc = app_usb_check_enable(target);
    const uint8_t zh = wegui.setting.language == zh_CN;
    char *message;

    switch (rc) {
    case ERR_OK: return 1u;
    case ERR_NO_DEVICE:
        message = target == APP_USB_READER ? (zh ? "请连接电脑或手机" : "Connect PC or phone") :
                                             (zh ? "请先连接电脑" : "Connect to a PC");
        break;
    case ERR_NODEV: message = zh ? "请先插入SD卡" : "Insert an SD card"; break;
    case ERR_AGAIN: message = zh ? "连接未就绪\n请确认连接后重试" : "Check USB connection\nand try again"; break;
    case ERR_BUSY: message = zh ? "请稍后重试" : "Try again shortly"; break;
    case ERR_LOCKED:
        message = target == APP_USB_READER ? (zh ? "请先关声卡" : "Turn off USB audio") :
                                             (zh ? "请先关读卡器" : "Turn off USB reader");
        break;
    default: message = zh ? "USB未就绪" : "USB not ready"; break;
    }
    wegui_push_message_tip(0, message, 1800u);
    return 0u;
}

#if APP_UI_EN && APP_PLAYER_EN
static app_usb_target_t s_usb_target;

static void storage_cancel_enable(void)
{
    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
}

static app_player_ui_stop_action_t storage_stop_action(app_usb_target_t target)
{
    return target == APP_USB_READER ? APP_PLAYER_UI_STOP_FOR_USB_READER :
                                     APP_PLAYER_UI_STOP_FOR_USB_AUDIO;
}

static void storage_confirm_enable(void)
{
    storage_cancel_enable();
    /* 用户可能在确认页拔线、拔卡或切换供电。 */
    if (!storage_can_enable(s_usb_target)) return;
    app_player_ui_stop_then(storage_stop_action(s_usb_target));
}

static menu_t s_enable = {
    .discribe = { .str_zh_CN = "停止播放并开启", .str_en_US = "Stop and enable" },
    .menuType = wMessage,
    .menuPar.wMessage_Par.Press_func = storage_confirm_enable,
};

static menu_t s_cancel = {
    .nextMenu = &s_enable,
    .discribe = { .str_zh_CN = "取消", .str_en_US = "Cancel" },
    .menuType = wMessage,
    .menuPar.wMessage_Par.Press_func = storage_cancel_enable,
};

/* 多个只读父节点共享选项，确认和取消都回到原入口。 */
#if APP_USB_MSC_EN
static menu_t s_sd_confirm = {
    .fatherMenu = &m_storage,
    .subMenu = &s_cancel,
    .titel = { .str_zh_CN = "将停止播放", .str_en_US = "Stop music?" },
    .menuType = mList,
};
static menu_t s_usb_confirm = {
    .fatherMenu = &m_usb,
    .subMenu = &s_cancel,
    .titel = { .str_zh_CN = "将停止播放", .str_en_US = "Stop music?" },
    .menuType = mList,
};
#endif
#if APP_USB_AUDIO_EN
static menu_t s_audio_confirm = {
    .fatherMenu = &m_usb_audio,
    .subMenu = &s_cancel,
    .titel = { .str_zh_CN = "将停止播放", .str_en_US = "Stop music?" },
    .menuType = mList,
};
#endif

static void storage_request_enable(app_usb_target_t target)
{
    if (!storage_can_enable(target)) return;
    if (!app_player_is_busy()) {
        app_player_ui_stop_then(storage_stop_action(target));
        return;
    }
    menu_history_t history = {wegui_mlist_get_cursor_id(), mList_par.list_y_offset_target};
    s_usb_target = target;
    Push_menu_historyPar(history);
#if APP_USB_AUDIO_EN
    if (target == APP_USB_SOUND) wegui_enter_menu(&s_audio_confirm);
#endif
#if APP_USB_MSC_EN
    if (target == APP_USB_READER)
        wegui_enter_menu(wegui.menu == &m_storage ? &s_sd_confirm : &s_usb_confirm);
#endif
    wegui_mlist_set_cursor_id(1u);
    wegui_wait_key_release();
}
#endif
#endif

#if APP_USB_AUDIO_EN
uint8_t g_app_storage_audio_on;
uint8_t g_app_storage_audio_auto;
char g_app_storage_audio_label[24] = "USB audio";
static uint8_t s_audio_waiting;

void app_storage_set_audio_auto(void)
{
    int rc = app_settings_usb_set_audio_auto(g_app_storage_audio_auto);
    uint8_t zh = wegui.setting.language == zh_CN;
    g_app_storage_audio_auto = app_settings_usb_audio_auto();
    if (rc != ERR_OK) {
        wegui_push_message_tip(0, zh ? "保存失败" : "Save failed", 1800u);
    } else {
        wegui_push_message_tip(0, g_app_storage_audio_auto ?
            (zh ? "下次连接电脑\n自动开启声卡" : "Auto on next\nPC connection") :
            (zh ? "下次手动开启\n本次状态不变" : "Manual next time\nSession unchanged"), 1500u);
    }
}

static void storage_set_audio_mode(uint8_t desired)
{
    uint8_t actual = !desired;
    uint8_t chinese = wegui.setting.language == zh_CN;
    int ret;

    ret = app_usb_audio_set(desired);
    if (ret == ERR_OK) actual = desired;
    (void)app_usb_audio_get(&actual);
    g_app_storage_audio_on = actual;
    s_audio_waiting = ret == ERR_OK && desired;
    if (ret == ERR_OK) {
        if (desired) wegui_push_message_tip(0, chinese ? "等待电脑连接" : "Waiting for host", 1000u);
        return;
    }

    LOG_W("USB audio set %u failed: %d", (unsigned)desired, ret);
    char *text = chinese ? "设置失败" : "Settings failed";
    if (ret == ERR_LOCKED) text = chinese ? "关USB读卡器" : "Turn off USB reader";
    if (ret == ERR_NOT_READY) text = chinese ? "USB未就绪" : "USB not ready";
    wegui_push_message_tip(0, text, 2000u);
}

void app_storage_enable_audio(void)
{
    if (storage_can_enable(APP_USB_SOUND)) storage_set_audio_mode(1u);
}

void app_storage_set_audio_mode(void)
{
    if (g_app_storage_audio_on) {
        g_app_storage_audio_on = 0u;
#if APP_UI_EN && APP_PLAYER_EN
        storage_request_enable(APP_USB_SOUND);
#else
        app_storage_enable_audio();
#endif
    } else storage_set_audio_mode(0u);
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
    } else if (g_app_storage_cdc_on && g_app_storage_usb_on) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "关闭读卡器后生效" : "Close reader to\nuse serial", 1800u);
    }
}

#if APP_USB_MSC_EN
static uint8_t s_reader_waiting;
char g_app_storage_reader_label[24] = "Card Reader";

/* 即使手机未弹出磁盘，也能在菜单里确认是否已经查询容量、读卡或写卡。 */
static const char *storage_reader_ready_label(uint8_t zh)
{
    switch (usb_msc_svc_host_progress()) {
    case USB_MSC_HOST_WRITE:    return zh ? "读卡器 已写" : "Reader: written";
    case USB_MSC_HOST_READ:     return zh ? "读卡器 已读" : "Reader: read";
    case USB_MSC_HOST_CAPACITY: return zh ? "读卡器 查容量" : "Reader: capacity";
    default:                    return zh ? "读卡器 就绪" : "Reader ready";
    }
}

/* 读卡器请求由后台等待枚举。 */
static void storage_set_usb_mode(uint8_t desired)
{
    uint8_t actual = 0u;
    int rc;

    rc = app_usb_reader_set(desired);
    actual = rc == ERR_OK ? desired : (desired ? 0u : 1u);
    (void)app_usb_reader_get(&actual);
    g_app_storage_usb_on = actual;
    s_reader_waiting = rc == ERR_OK && desired;
    if (s_reader_waiting) wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                                "等待USB连接" : "Waiting for host", 1000u);

    if (rc != ERR_OK) {
        LOG_E("reader set %u failed: %d", (unsigned)desired, rc);
        if (!desired) {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                "SD卡未恢复\n请重新插卡" : "SD unavailable\nReinsert card", 2200u);
        } else {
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
    if (storage_can_enable(APP_USB_READER)) storage_set_usb_mode(1u);
}

/* 某些系统安全移除后不会发 SCSI 弹出。保留明确确认的手动收回入口。 */
static void reader_close_cancel(void)
{
    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
}

static void reader_close_confirm(void)
{
    reader_close_cancel();
    storage_set_usb_mode(0u);
}

/* 等待确认时电脑可能已弹出或拔线，及时退出失效的确认页。 */
static void reader_close_loop(void)
{
    uint8_t enabled;
    if (app_usb_reader_get(&enabled) == ERR_OK && !enabled) reader_close_cancel();
}

static menu_t s_reader_close = {
    .menuType = wMessage,
    .discribe = { .str_zh_CN = "已弹出，关闭", .str_en_US = "Ejected, close" },
    .menuPar.wMessage_Par.Press_func = reader_close_confirm,
};
static menu_t s_reader_cancel = {
    .nextMenu = &s_reader_close,
    .menuType = wMessage,
    .discribe = { .str_zh_CN = "取消", .str_en_US = "Cancel" },
    .menuPar.wMessage_Par.Press_func = reader_close_cancel,
};
static menu_t s_reader_pc = {
    .fatherMenu = &m_usb, .subMenu = &s_reader_cancel, .menuType = mList,
    .titel = { .str_zh_CN = "先安全弹出", .str_en_US = "Eject first" },
    .menuPar.mList_Par = { .loop_fun = reader_close_loop },
};
static menu_t s_reader_sd = {
    .fatherMenu = &m_storage, .subMenu = &s_reader_cancel, .menuType = mList,
    .titel = { .str_zh_CN = "先安全弹出", .str_en_US = "Eject first" },
    .menuPar.mList_Par = { .loop_fun = reader_close_loop },
};
#endif

void app_storage_set_usb_mode(void)
{
#if APP_USB_MSC_EN
    if (g_app_storage_usb_on) {
        g_app_storage_usb_on = 0u;
#if APP_UI_EN && APP_PLAYER_EN
        storage_request_enable(APP_USB_READER);
#else
        app_storage_enable_reader();
#endif
    } else {
        uint8_t enabled = 0u;
        if (usb_msc_svc_get_enabled(&enabled) != ERR_OK || (enabled && !usb_msc_svc_is_ejected())) {
            menu_history_t history = {wegui_mlist_get_cursor_id(), mList_par.list_y_offset_target};
            g_app_storage_usb_on = 1u;
            Push_menu_historyPar(history);
            wegui_enter_menu(wegui.menu == &m_storage ? &s_reader_sd : &s_reader_pc);
            wegui_mlist_set_cursor_id(1u);
            wegui_wait_key_release();
        } else storage_set_usb_mode(0u);
    }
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
        uint8_t enabled = 0u;
        (void)usb_msc_svc_get_enabled(&enabled);
        if (usb_msc_svc_is_ejected()) status = chinese ? "已弹出" : "Ejected";
        else if (!enabled) status = chinese ? "连接中" : "Connecting";
        else if (!usb_msc_svc_media_ready()) status = chinese ? "等待SD" : "Wait for SD";
        else status = chinese ? "USB占用" : "USB in use";
        snprintf(g_app_storage_sd_stat, sizeof(g_app_storage_sd_stat), "%s", status);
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
    default: status = error == ERR_FS_CORRUPT ? (chinese ? "格式不识别" : "Bad format") :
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
#if APP_USB_AUDIO_EN
    g_app_storage_audio_auto = app_settings_usb_audio_auto();
#endif
    s_tick_ms = os_svc_get_tick_ms() - 2000u;
    app_storage_loop();
}

#if WEGUI_FB_EN
static uint32_t s_browse_generation;
static uint8_t s_browsing;

/* 文件夹由浏览器处理。普通文件只给出提示，不切换页面或启动播放器。 */
static void storage_file_selected(const char *path)
{
    uint8_t zh = wegui.setting.language == zh_CN;
    char *text = zh ? "当前仅浏览" : "Browse only";
#if APP_PLAYER_EN
    if (path && app_player_path_playable(path))
        text = zh ? "播放请到\n音乐>浏览音乐" : "Play from\nMusic > Browse Music";
#endif
    if (path && app_media_text(path))
        text = zh ? "阅读请到\n电子书>浏览书籍" : "Read from\nE-books > Browse";
    wegui_push_message_tip(0, text, 2200u);
}

/* 各文件列表共用类型图标。平铺列表用完整路径，歌单管理操作只有文字。 */
const uint8_t *app_storage_file_icon(const char *dir, const char *name)
{
    static const uint8_t book[14] = {0x7E, 0x81, 0x81, 0x7E, 0x81, 0x81, 0x7E, 0, 0, 0, 1};
    static const uint8_t file[14] = {0xFF, 0x01, 0x51, 0x57, 0x06, 0xFC, 0, 1, 1, 1, 1, 1, 1};
#if APP_PLAYER_EN
    static const uint8_t note[14] = {0xC0, 0xC0, 0xFF, 0x06, 0x0C, 0x18, 0, 0, 1};
    if (!dir && !strchr(name, '/')) return NULL;
    if (app_player_path_playable(name)) {
        const uint8_t *current = app_player_ui_track_icon(dir, name);
        return current ? current : note;
    }
#else
    (void)dir;
#endif
    return app_media_text(name) ? book : file;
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
#if APP_PLAYER_EN
            app_player_ui_sync_marker(!s_browsing);
#endif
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

/* USB 状态随页面循环刷新，SD 卡状态和容量仅在 SD 卡页每两秒更新。 */
void app_storage_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();
#if APP_USB_AUDIO_EN
    if (wegui.menu == &m_usb || wegui.menu == &m_usb_audio) {
        uint8_t audio_on;
        uint8_t zh = wegui.setting.language == zh_CN;

        if (app_usb_audio_get(&audio_on) == ERR_OK) {
            uint8_t ready = audio_on && app_usb_audio_is_ready();
            strcpy(g_app_storage_audio_label, !audio_on ? (zh ? "启用声卡" : "USB audio") :
                   ready ? (zh ? "声卡 已连接" : "Audio ready") : (zh ? "声卡 连接中" : "Audio waiting"));
            if (s_audio_waiting && !audio_on)
                wegui_push_message_tip(0, zh ? "声卡未连接\n请检查数据线" : "Audio not ready\nCheck USB cable", 2000u);
            if (!audio_on) s_audio_waiting = 0u;
            if (s_audio_waiting && ready && wegui.tip.state == FREE) {
                s_audio_waiting = 0u;
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "声卡已开启" : "USB audio ready", 1000u);
            }
            g_app_storage_audio_on = audio_on;
        }
    }
#endif
#if APP_USB_MSC_EN
    {
        uint8_t usb_on = 0u;
        uint8_t zh = wegui.setting.language == zh_CN;
        if (app_usb_reader_get(&usb_on) == ERR_OK) {
            uint8_t ready = usb_on && usb_msc_svc_media_ready();
            uint8_t enabled = 0u;
            if (usb_on && !ready) (void)usb_msc_svc_get_enabled(&enabled);
            strcpy(g_app_storage_reader_label, !usb_on ? (zh ? "读卡器" : "Card Reader") :
                   ready ? storage_reader_ready_label(zh) :
                   enabled ? (zh ? "读卡器 等待SD" : "Reader: wait SD") :
                             (zh ? "读卡器 连接中" : "Reader waiting"));
            if (s_reader_waiting && !usb_on && g_app_storage_usb_on)
                wegui_push_message_tip(0, zh ? "读卡器未连接\n请检查数据线" :
                                                "Reader not ready\nCheck USB cable", 2000u);
            if (!usb_on) s_reader_waiting = 0u;
            if (s_reader_waiting && ready && wegui.tip.state == FREE) {
                s_reader_waiting = 0u;
                wegui_push_message_tip(0, zh ? "读卡器已就绪\n用完请安全弹出" : "Reader ready\nEject before exit", 1500u);
            }
            if (usb_on != g_app_storage_usb_on) s_tick_ms = now - 2000u;
            g_app_storage_usb_on = usb_on;
        }
    }
#endif
    if (wegui.menu != &m_storage) return;
#if APP_FLASH0_DEV_EN
    storage_fill_flash();
#endif
    if ((now - s_tick_ms) < 2000u) return;
    s_tick_ms = now;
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
