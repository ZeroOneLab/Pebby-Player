/**
 * @file    app_ui_ebook.h
 * @brief   多编码 TXT 浏览、分页、SD 阅读进度与导航索引
 *
 * 仅由 UI 任务调用；复用文件浏览器和字形缓存，不控制后台音乐。
 */
#ifndef APP_UI_EBOOK_H
#define APP_UI_EBOOK_H

#include <stdint.h>
#include "wegui_4key_port.h"

enum { BOOK_AUTO, BOOK_UTF8, BOOK_GBK, BOOK_UTF16_LE, BOOK_UTF16_BE, BOOK_ENCODING_COUNT };

extern int16_t g_app_ebook_percent;
extern uint8_t g_app_ebook_encoding_selected[BOOK_ENCODING_COUNT];

/** @brief 显示阅读按键或文本格式说明弹窗。 */
void app_ebook_ui_show_controls(void);
void app_ebook_ui_show_formats(void);
/** @brief 进入或恢复 TXT 文件浏览。 @param 无 @retval 无 */
void app_ebook_ui_browser_begin(void);
/** @brief 检查介质并执行延后的阅读跳转。 @param 无 @retval 无 */
void app_ebook_ui_browser_loop(void);
/** @brief 挂起或退出文件浏览器。 @param 无 @retval 无 */
void app_ebook_ui_browser_quit(void);
void app_ebook_ui_book_begin(void);
void app_ebook_ui_book_loop(void);
void app_ebook_ui_book_quit(void);
void app_ebook_ui_continue(void);
void app_ebook_ui_end(void);
void app_ebook_ui_show_chapters(void);
void app_ebook_ui_chapters_begin(void);
void app_ebook_ui_percent_begin(void);
void app_ebook_ui_percent_confirm(void);
void app_ebook_ui_encoding_begin(void);
void app_ebook_ui_encoding_apply(void);
/** @brief 分段排版、检查介质并低频保存进度。 @param 无 @retval 无 */
void app_ebook_ui_loop(void);
/** @brief 保存已完成页面的页首位置并清理页面。 @param 无 @retval 无 */
void app_ebook_ui_quit(void);
/**
 * @brief 绘制已排版的正文与进度，不访问文件
 * @param [in] frames: 动画帧数
 * @param [in] time_count: 刷新间隔，毫秒
 * @return 非零表示画面有更新。
 */
uint8_t app_ebook_ui_refresh(uint8_t frames, uint16_t time_count);
/**
 * @brief 处理正文阅读的五键事件
 * @param [in] key: 1 上、2 左、3 下、4 右、5 中
 * @param [in] event: 消抖后的按键事件
 * @retval 无
 */
void app_ebook_ui_key(uint8_t key, Key_return_t event);

#endif /* APP_UI_EBOOK_H */
