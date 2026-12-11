/**
 * @file    app_ui_storage.h
 * @brief   SD 卡状态/容量与 USB 读卡器菜单回调
 *
 * 设计模式：
 *   - SD 卡状态/容量为只读展示：状态来自 SD 驱动在位检测 + 卷服务挂载状态，
 *     容量在页面循环里节流查询（不触发挂载动作）
 *   - 闪存容量取自 Flash 设备注册表，首次进入时填充一次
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
#else
#define APP_STORAGE_FB_ROOT (0x00)
#endif

/* ================================================================
 *  显示缓冲（wMessage 的 Value_string / Tip_string 指向此处）
 * ================================================================ */

extern char g_app_storage_sd_stat[16];     /**< SD 状态：未插入 / 已插入 / 已挂载 */
extern char g_app_storage_sd_total[16];    /**< SD 总容量（如 "14.5GB"） */
extern char g_app_storage_sd_free[16];     /**< SD 剩余容量（如 "12.1GB"） */
extern char g_app_storage_flash_size[16]; /**< 闪存容量（如 "8MB"） */

/* ================================================================
 *  U 盘模式开关（USB 页菜单项的数据源与回调）
 * ================================================================ */

extern uint8_t g_app_storage_usb_on;   /**< 读卡器请求：0=关（默认）/ 1=等待枚举或已开启 */
extern uint8_t g_app_storage_cdc_on;   /**< 虚拟串口通信开关：0=关 / 1=开（默认） */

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
void app_storage_enable_reader(void);
#endif
#if APP_USB_AUDIO_EN
extern uint8_t g_app_storage_audio_on;
void app_storage_set_audio_mode(void);
void app_storage_enable_audio(void);
#endif

/* ================================================================
 *  回调（供菜单表取地址）
 * ================================================================ */

/**
 * @brief   存储页循环回调——节流刷新 SD 状态/容量，首次填充闪存容量
 * @param   无
 * @retval  无
 */
void app_storage_loop(void);

/**
 * @brief   进入存储或 USB 页面时刷新 SD、读卡器及虚拟串口状态
 * @param   无
 * @retval  无
 */
void app_storage_begin(void);

/** @brief 本地不能访问 SD 卡时可显示的原因；独立提示可加失败标题。 */
char *app_storage_sd_unavailable_text(uint8_t with_heading);

#if WEGUI_FB_EN
/* SD 卡只读浏览，共用文件浏览器的目录窗口。 */
void app_storage_browse_loop(void);
void app_storage_browse_quit(void);
#endif

/**
 * @brief   用只读弹窗显示 SD 总容量和剩余容量
 * @param   无
 * @retval  无
 */
void app_storage_show_capacity(void);

#endif /* APP_UI_STORAGE_H */
