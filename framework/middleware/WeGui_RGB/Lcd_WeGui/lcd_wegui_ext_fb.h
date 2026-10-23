/**
 * @file    lcd_wegui_ext_fb.h
 * @brief   WeGui 文件浏览器扩展 —— SD 卡文件浏览/选择
 *
 * @note    由 lcd_wegui_config.h 的 WEGUI_FB_EN 控制：关闭时接口为空实现，
 *          进入本页面的入口应同步拒绝进入。
 */

#ifndef LCD_WEGUI_EXT_FB_H
#define LCD_WEGUI_EXT_FB_H

#include <stdint.h>

#include "lcd_wegui_driver.h"

/* ================================================================
 *  配置常量
 * ================================================================ */

#define FB_SLOT_COUNT   4U          /**< 屏幕同时显示的文件条目数 */
#define FB_MAX_DEPTH    10U         /**< 最大目录嵌套层数           */
#define FB_PATH_LEN     128         /**< 路径字符串缓冲区长度       */
#define FB_NAME_LEN     128U        /**< UTF-8 文件名显示与读取缓冲区 */

/* ================================================================
 *  全局变量（供菜单定义 .subMenu 引用）
 * ================================================================ */

extern menu_t fb_slots[FB_SLOT_COUNT];  /**< 文件浏览器动态菜单槽位 */

/* ================================================================
 *  类型
 * ================================================================ */

/** @brief 文件选中回调：用户确认选择文件时调用，参数为完整路径 */
typedef void (*fb_callback_t)(const char *path);

/* ================================================================
 *  API
 * ================================================================ */

/** @brief 设置根路径（必须在 fb_begin 之前调用） */
void fb_set_path(const char *path);

/** @brief 注册文件选中回调 */
void fb_set_callback(fb_callback_t cb);

/** @brief 进入文件浏览器 */
void fb_begin(void);

/** @brief 每轮准备可见名称字形；在绘制回调之外调用 */
void fb_loop(void);

/** @brief 退出文件浏览器 */
void fb_quit(void);

/** @brief 按键处理（由 WeGui 按键端口调用） */
void fb_key_handler(uint8_t key);

/** @brief 查询当前菜单是否为已激活的文件浏览器 */
uint8_t fb_is_active(void);

/* === 状态挂起 / 恢复 === */

/**
 * @brief   挂起文件浏览器（保存全部状态，标记非活跃）
 * @param   无
 * @retval  无
 * @note    用于临时离开浏览器后恢复现场，如进入播放界面。
 *          挂起后可通过 fb_resume 恢复，或通过 fb_begin 重新初始化。
 */
void fb_suspend(void);

/**
 * @brief   恢复挂起的文件浏览器状态
 * @param   无
 * @retval  无
 * @note    必须在同一菜单实例内调用（wegui.menu == 挂起时的菜单）。
 *          恢复后光标、目录深度、历史栈与挂起时一致。
 */
void fb_resume(void);

/**
 * @brief   在文件浏览器中定位到指定目录下的文件
 * @param   [in] dir:      目标目录路径
 * @param   [in] file_idx: 文件在目录中的索引（1-based）
 * @retval  无
 * @note    若 dir 与当前浏览路径一致，仅移动光标；否则重建目录视图。
 *          用于切歌后光标跟随、外部跳转到指定文件等场景。
 */
void fb_set_cursor(const char *dir, uint16_t file_idx);

#endif /* LCD_WEGUI_EXT_FB_H */
