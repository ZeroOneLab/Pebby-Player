/**
 * @file    app_ui_storage.h
 * @brief   SD 卡浏览、容量与连接电脑菜单回调
 *
 * SD 卡状态取自在位检测和卷挂载状态，查询容量不会触发挂载。
 * 连接电脑页管理读卡器、声卡、声卡自动开启偏好和虚拟串口。
 */

#ifndef APP_UI_STORAGE_H
#define APP_UI_STORAGE_H

#include <stdint.h>

#include "lcd_wegui_ext_fb.h"

/* ================================================================
 *  文件浏览器入口（WEGUI_FB_EN=0 时为空槽，禁止进入）
 * ================================================================ */

#if WEGUI_FB_EN
#define APP_STORAGE_FB_ROOT (&fb_slots[0]) /**< 文件浏览器动态菜单槽位首项 */
#define APP_STORAGE_FB_ICON app_storage_file_icon
#else
#define APP_STORAGE_FB_ROOT (0x00)
#define APP_STORAGE_FB_ICON (0x00)
#endif

/* ================================================================
 *  显示缓冲（wMessage 的 Value_string / Tip_string 指向此处）
 * ================================================================ */

extern char g_app_storage_sd_stat[16];     /**< SD 状态：未插入 / 已插入 / 已挂载 */
extern char g_app_storage_sd_total[16];    /**< SD 总容量（如 "14.5GB"） */
extern char g_app_storage_sd_free[16];     /**< SD 剩余容量（如 "12.1GB"） */
extern char g_app_storage_flash_size[16]; /**< 闪存容量（如 "8MB"） */

/* ================================================================
 *  连接电脑页的开关和回调
 * ================================================================ */

extern uint8_t g_app_storage_usb_on;   /**< 读卡器请求：0=关（默认）/ 1=等待枚举或已开启 */
extern uint8_t g_app_storage_cdc_on;   /**< 虚拟串口通信开关：0=关（默认）/ 1=开 */

/**
 * @brief   保存虚拟串口通信开关并回读状态，不要求 USB 已连接
 * @param   无
 * @retval  无
 */
void app_storage_set_cdc_mode(void);

/**
 * @brief   提交读卡器开关请求并回读；开启后由后台等待枚举并交接介质
 * @param   无
 * @retval  无
 */
void app_storage_set_usb_mode(void);
#if APP_USB_MSC_EN
extern char g_app_storage_reader_label[24];
#endif

#if APP_USB_MSC_EN
void app_storage_enable_reader(void);
#endif
#if APP_USB_AUDIO_EN
extern uint8_t g_app_storage_audio_on;
extern uint8_t g_app_storage_audio_auto;
extern char g_app_storage_audio_label[24];
void app_storage_set_audio_auto(void);
void app_storage_set_audio_mode(void);
void app_storage_enable_audio(void);
#endif

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   刷新 USB 状态，仅在 SD 卡页面定期查询卡状态与容量
 * @param   无
 * @retval  无
 */
void app_storage_loop(void);

/**
 * @brief   进入 SD 卡或连接电脑相关页面时同步设备状态和开关偏好
 * @param   无
 * @retval  无
 */
void app_storage_begin(void);

/** @brief 本地不能访问 SD 卡时可显示的原因；独立提示可加失败标题。 */
char *app_storage_sd_unavailable_text(uint8_t with_heading);

#if WEGUI_FB_EN
/* SD 卡只读浏览，共用文件浏览器的目录窗口。 */
void app_storage_browse_loop(void);
const uint8_t *app_storage_file_icon(const char *dir, const char *name);
void app_storage_browse_quit(void);
#endif

/**
 * @brief   用只读弹窗显示 SD 总容量和剩余容量
 * @param   无
 * @retval  无
 */
void app_storage_show_capacity(void);

#endif /* APP_UI_STORAGE_H */
