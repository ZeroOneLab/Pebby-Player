/**
 * @file    lcd_wegui_ext_fb.c
 * @brief   WeGui 文件浏览器扩展实现
 *
 * 原理：复用 WeGui mList 菜单框架，将文件夹/文件条目动态注入为菜单项。
 *       每次仅维护 FB_SLOT_COUNT 个菜单槽位，通过 top_index 滑动窗口模拟滚动。
 */

#include "lcd_wegui_ext_fb.h"

#include <string.h>

#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"

#if WEGUI_FB_EN || WEGUI_FONT_CHINESE_EN == 2
#include "fs_svc.h"
#endif

#if WEGUI_FONT_CHINESE_EN == 2

#define FB_FONT_BATCH_SIZE 8u
#define FB_FONT_SLOT_COUNT 0x10000u

typedef struct {
    uint16_t unicode;
    uint8_t bitmap[FB_EXT_FONT_BITMAP_BYTES];
} fb_font_glyph_t;

/* <8sHHI> 文件头，后接 65536 个定长的 12x12 字模槽位。 */
static const uint8_t s_font_header[16] = {
    'P','E','B','B','M','P','1','2', 12,0,12,0, 0,0,1,0
};

/* 字库文件适配：每批校验文件头及末槽位，读取与卸载互斥，无常驻句柄。 */
static int fb_fs_font_read(fb_font_glyph_t *glyphs, uint32_t count)
{
    fs_read_span_t spans[FB_FONT_BATCH_SIZE + 2u];
    uint8_t header[sizeof(s_font_header)], tail[FB_EXT_FONT_BITMAP_BYTES];
    uint32_t i;
    int rc;

    if (count > FB_FONT_BATCH_SIZE || (count && !glyphs)) return ERR_PARAM;
    spans[0].offset = 0u;
    spans[0].buffer = header;
    spans[0].size = sizeof(header);
    spans[1].offset = sizeof(s_font_header) +
                      (FB_FONT_SLOT_COUNT - 1u) * FB_EXT_FONT_BITMAP_BYTES;
    spans[1].buffer = tail;
    spans[1].size = sizeof(tail);
    for (i = 0u; i < count; i++) {
        uint16_t unicode = glyphs[i].unicode;
        if (unicode < 0x80u || (unicode >= 0xD800u && unicode <= 0xDFFFu))
            return ERR_RANGE;
        spans[i + 2u].offset = sizeof(s_font_header) +
                               (uint32_t)unicode * FB_EXT_FONT_BITMAP_BYTES;
        spans[i + 2u].buffer = glyphs[i].bitmap;
        spans[i + 2u].size = FB_EXT_FONT_BITMAP_BYTES;
    }
    rc = fs_svc_read_spans(WEGUI_FONT_FILE_PATH, spans, count + 2u);
    if (rc == ERR_OK && memcmp(header, s_font_header, sizeof(header)) != 0)
        return ERR_FS_CORRUPT;
    return rc;
}

int fb_ext_font_get_bitmap(uint32_t unicode, uint8_t *bitmap, uint32_t size)
{
    fb_font_glyph_t glyph;
    int rc;

    if (!bitmap || size < FB_EXT_FONT_BITMAP_BYTES) return ERR_PARAM;
    if (unicode < 0x80u || unicode >= FB_FONT_SLOT_COUNT ||
        (unicode >= 0xD800u && unicode <= 0xDFFFu)) return ERR_RANGE;
    glyph.unicode = (uint16_t)unicode;
    rc = fb_fs_font_read(&glyph, 1u);
    if (rc == ERR_OK) memcpy(bitmap, glyph.bitmap, FB_EXT_FONT_BITMAP_BYTES);
    return rc;
}

/* 浏览页与普通页面在 UI 任务中串行准备和绘制，共用字模存储。
 * 写入前清除另一用途的有效计数，切换页面后重新准备可见字形。
 * 普通页面只缓存片内基础字库缺少的字形，其余字符回退片内绘制。
 */

#define FB_TEXT_GLYPH_COUNT 64u
/* 浏览缓存包含右边缘可能只显示一部分的字形。 */
#define FB_FONT_GLYPH_COUNT (FB_SLOT_COUNT * ((SCREEN_WIDTH + 11u) / 12u))

static fb_font_glyph_t s_glyphs[
    FB_TEXT_GLYPH_COUNT > FB_FONT_GLYPH_COUNT ? FB_TEXT_GLYPH_COUNT : FB_FONT_GLYPH_COUNT];
static uint16_t s_text_count;
#if WEGUI_FB_EN
static uint16_t s_font_count;
#endif

static uint16_t fb_text_collect_one(const char *text, uint16_t count)
{
    while (text && *text) {
        uint16_t unicode = lcd_utf8_decode(&text);
        uint16_t i;

        if (unicode < 0x80u || lcd_get_builtin_glyph(unicode)) continue;
        for (i = 0u; i < count && s_glyphs[i].unicode != unicode; i++) {}
        if (i < count) continue;
        if (count >= FB_TEXT_GLYPH_COUNT) return count;
        s_glyphs[count++].unicode = unicode;
    }
    return count;
}

int fb_text_prepare_list(const char *const *texts, uint8_t count)
{
    uint16_t glyph_count = 0u;
    uint16_t at = 0u, batch;
    uint8_t i;
    int rc = ERR_OK;

    s_text_count = 0u;
#if WEGUI_FB_EN
    s_font_count = 0u;
#endif
    if (texts) {
        for (i = 0u; i < count; i++)
            glyph_count = fb_text_collect_one(texts[i], glyph_count);
    }
    while (at < glyph_count) {
        batch = glyph_count - at;
        if (batch > FB_FONT_BATCH_SIZE) batch = FB_FONT_BATCH_SIZE;
        rc = fb_fs_font_read(&s_glyphs[at], batch);
        if (rc != ERR_OK) return rc;
        at += batch;
    }
    s_text_count = glyph_count;
    return ERR_OK;
}

int fb_text_prepare(const char *first, const char *second)
{
    const char *texts[2] = {first, second};

    return fb_text_prepare_list(texts, 2u);
}

void fb_text_clear(void)
{
    s_text_count = 0u;
}

void fb_text_draw(int16_t x, int16_t y, const char *text)
{
    if (!text) return;
    while (*text && x < SCREEN_WIDTH) {
        uint16_t unicode = lcd_utf8_decode(&text);
        uint16_t i;

        if (unicode < 0x80u) {
            lcd_draw_ascii(x, y, (uint8_t)unicode);
            x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
            continue;
        }
        for (i = 0u; i < s_text_count && s_glyphs[i].unicode != unicode; i++) {}
        if (i < s_text_count) {
            lcd_draw_bitmap(x, y, 12u, 12u, s_glyphs[i].bitmap);
        } else {
            unicode_t id;
            id.u8[0] = (uint8_t)(unicode >> 8);
            id.u8[1] = (uint8_t)unicode;
            lcd_draw_unicode(x, y, id);
        }
        x += 12u + lcd_driver.fonts_UTF8->scape;
    }
}

#endif

#if WEGUI_FB_EN

#define LOG_TAG "wegui_fb"
#include "log_svc.h"

/* ================================================================
 *  文件系统适配层 —— 移植到其他平台只需替换这组函数
 * ================================================================ */

static uint16_t fb_fs_get_count(const char *path) {
    int c = fs_svc_dir_count(path);
    return c > UINT16_MAX ? UINT16_MAX : c > 0 ? (uint16_t)c : 0;
}
static uint8_t fb_fs_is_dir(const char *path) {
    /* 仅返回值 1 表示目录，负值为查询错误。 */
    return (fs_svc_is_dir(path) == 1) ? 1u : 0u;
}
static uint8_t fb_fs_enter(char *path, uint16_t idx) {
    char name[FB_NAME_LEN];
    if (fs_svc_dir_get_name(path, idx, name, sizeof(name)) != ERR_OK) return 1;
    return (fs_svc_path_join(path, FB_PATH_LEN, name) == ERR_OK) ? 0 : 1;
}
static uint8_t fb_fs_back(char *path) {
    return (fs_svc_path_parent(path) == ERR_OK) ? 0 : 1;
}

/* ================================================================
 *  静态变量
 * ================================================================ */

#define FB_NAME_WIDTH       (SCREEN_WIDTH - FB_NAME_X - 4u)
#define FB_NAME_SCROLL_MS   40u   /**< 滚动一像素所需时间 */
#define FB_NAME_START_MS    400u  /**< 首次选中文件名的起动等待 */
#define FB_NAME_HEAD_MS     2000u /**< 回到文件名开头后的停留 */
#define FB_NAME_TAIL_MS     2000u /**< 文件名末尾停留 */
#define FB_NAME_MOVE_MIN_MS 600u  /**< 轻微溢出时的最短滑动时间 */

struct menu_t fb_slots[FB_SLOT_COUNT];           /**< 动态菜单槽位（供菜单定义 .subMenu 引用），运行时填写，不能是 const */
static char   s_name_buf[FB_SLOT_COUNT][FB_NAME_LEN];    /**< 文件名显示缓冲区          */
static uint32_t s_name_scroll_ms;
static uint16_t s_name_scroll_offset;
static uint8_t s_name_scroll_cursor;
#if WEGUI_FONT_CHINESE_EN == 2
static uint8_t s_font_notice;
#endif
static char   s_path[FB_PATH_LEN] = "0:";       /**< 当前浏览路径              */

static uint16_t s_file_total;                   /**< 当前目录文件总数          */
static uint16_t s_current_idx;                  /**< 当前选中文件下标（1=首个）*/
static uint16_t s_top_idx;                      /**< 窗口顶部文件下标          */
static uint8_t  s_depth;                        /**< 当前目录深度              */

static uint16_t s_hist_idx[FB_MAX_DEPTH];   /**< 每层离开时的选中下标      */
static uint16_t s_hist_top[FB_MAX_DEPTH];   /**< 每层离开时的顶部下标      */

static uint8_t          s_active;               /**< 文件浏览器是否激活中      */
static fb_callback_t    s_callback;             /**< 文件选中回调              */
static const fb_list_source_t *s_list_source;   /**< 可选平铺列表，静态借用 */
static menu_t          *s_owner;                /**< 当前拥有者菜单            */

static uint8_t   s_suspended;             /**< 挂起标志：1=状态保留中，0=正常/已销毁 */

/* ================================================================
 *  内部函数
 * ================================================================ */

#if WEGUI_FONT_CHINESE_EN == 2
static void fb_font_clear(void)
{
    s_font_count = 0u;
}

/* 只收集各行可见窗口内的字形，选中行计入横向滚动偏移。 */
static uint16_t fb_font_collect(uint16_t *codes)
{
    uint16_t count = 0u;

    for (uint8_t i = 0u; i < FB_SLOT_COUNT; i++) {
        const char *text = s_name_buf[i];
        int16_t x = i + 1u == s_name_scroll_cursor ? -(int16_t)s_name_scroll_offset : 0;

        while (*text && x < (int16_t)FB_NAME_WIDTH) {
            uint16_t unicode = lcd_utf8_decode(&text);
            uint16_t j;

            if (unicode < 0x80u) {
                x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
                continue;
            }
            x += 12u + lcd_driver.fonts_UTF8->scape;
            if (x <= lcd_driver.fonts_UTF8->scape) continue;
            for (j = 0u; j < count && codes[j] != unicode; j++) {}
            if (j < count) continue;
            if (count >= FB_FONT_GLYPH_COUNT) return count;
            codes[count++] = unicode;
        }
    }
    return count;
}

/* 可见字形变化时读取字模；全部成功才发布缓存，绘制阶段不访问文件。 */
static void fb_font_prepare(uint8_t force)
{
    uint16_t codes[FB_FONT_GLYPH_COUNT];
    uint16_t count = fb_font_collect(codes);
    uint16_t first = 0u, batch;
    int rc;

    if (!force) {
        if (s_font_notice) return;
        for (first = 0u; first < count && first < s_font_count &&
             codes[first] == s_glyphs[first].unicode; first++) {}
        if (first == count && count == s_font_count) return;
    }
    s_text_count = 0u;
    for (first = 0u; first < count; first++) s_glyphs[first].unicode = codes[first];
    first = 0u;
    fb_font_clear();
    /* 纯 ASCII 名称或空目录也校验字库，缺失时仍能给出提示。 */
    do {
        batch = count - first;
        if (batch > FB_FONT_BATCH_SIZE) batch = FB_FONT_BATCH_SIZE;
        rc = fb_fs_font_read(&s_glyphs[first], batch);
        if (rc != ERR_OK) break;
        first += batch;
    } while (first < count);

    if (rc == ERR_OK) {
        s_font_count = count;
        s_font_notice = 0u;
    } else if (!s_font_notice) {
        char *message = wegui.setting.language == zh_CN ?
            (rc == ERR_FS_CORRUPT ? "字库损坏" : "无字库") :
            (rc == ERR_FS_CORRUPT ? "Font damaged" : "Font missing");
        LOG_W("font unavailable: %d", rc);
        wegui_push_message_tip(0, message, 2000);
        s_font_notice = 1u;
    }
}
#endif

typedef struct {
    uint32_t first;
    uint8_t count;
} fb_window_t;

/* 一次遍历只复制可见窗口内的完整名称。 */
static int fb_fill_names(const fs_dir_entry_t *entry, void *user_data)
{
    const fb_window_t *window = user_data;
    uint32_t slot;

    if (entry->index < window->first) return 0;
    slot = entry->index - window->first;
    if (slot >= window->count) return 1;
    if (strlen(entry->name) < FB_NAME_LEN) strcpy(s_name_buf[slot], entry->name);
    return slot + 1u == window->count ? 1 : 0;
}

/* 刷新可见名称、菜单链表和滚动位置。 */
static void refresh_slots(void)
{
    uint8_t valid;
    fb_window_t window;

    s_name_scroll_ms = 0u;
    s_name_scroll_offset = 0u;
    s_name_scroll_cursor = 0u;

    if (s_file_total == 0 || s_top_idx > s_file_total) {
        valid = 0;
    } else {
        uint16_t left = s_file_total - s_top_idx + 1;
        valid = (left > FB_SLOT_COUNT) ? FB_SLOT_COUNT : (uint8_t)left;
    }

    memset(s_name_buf, 0, sizeof(s_name_buf));
    window.first = s_top_idx;
    window.count = valid;
    if (s_list_source) {
        for (uint8_t i = 0u; i < valid; i++) {
            char *name = s_name_buf[i];
            const char *leaf;
            if (s_list_source->path((uint16_t)(s_top_idx + i), name, FB_NAME_LEN) != ERR_OK) {
                name[0] = '\0';
                continue;
            }
            leaf = fs_svc_path_name(name);
            memmove(name, leaf, strlen(leaf) + 1u);
        }
    } else if (valid && fs_svc_dir_walk(s_path, fb_fill_names, &window) != ERR_OK) {
        memset(s_name_buf, 0, sizeof(s_name_buf));
    }
    for (uint8_t i = 0; i < FB_SLOT_COUNT; i++) {
        if (i < valid) {
            char *name = s_name_buf[i];
            /* 两种界面语言共用同一文件名。 */
            fb_slots[i].titel.str_zh_CN    = name[0] ? name : "名称不可用";
            fb_slots[i].titel.str_en_US    = name[0] ? name : "Name unavailable";
            fb_slots[i].discribe = fb_slots[i].titel;
        } else {
            fb_slots[i].titel.str_zh_CN    = "";
            fb_slots[i].titel.str_en_US    = "";
            fb_slots[i].discribe.str_zh_CN = "";
            fb_slots[i].discribe.str_en_US = "";
        }
        fb_slots[i].subMenu    = 0x00;
        fb_slots[i].fatherMenu = s_owner;
        fb_slots[i].nextMenu   = (i + 1 < valid) ? &fb_slots[i + 1] : 0x00;
    }

    /* 目录遍历已释放文件系统锁，字形读取在绘制之前完成。 */
#if WEGUI_FONT_CHINESE_EN == 2
    if (fb_is_active()) fb_font_prepare(1u);
#endif

    /* 同步滚动条：告知 mList 真实条目数和虚拟偏移 */
    mList_par.ext_item_count = s_file_total;
    mList_par.ext_offset     = (int32_t)(s_top_idx - 1u) * mList_par.list_y_scape;

    /* 重置滚动条显示计时。 */
    mList_par.scrool_timer = 0;
}

/* 同步菜单光标 */
static void sync_cursor(void)
{
    uint8_t cursor;

    if (s_current_idx >= s_top_idx && s_current_idx < s_top_idx + FB_SLOT_COUNT) {
        cursor = (uint8_t)(s_current_idx - s_top_idx + 1);
    } else if (s_current_idx == 0) {
        cursor = 0;
    } else {
        cursor = 1;
    }
    wegui_mlist_set_cursor_id(cursor);
}

/* 获取光标 ID */
static uint8_t get_cursor(void)
{
    extern uint8_t wegui_mlist_get_cursor_id(void);
    return wegui_mlist_get_cursor_id();
}

/* ================================================================
 *  公开 API
 * ================================================================ */

void fb_set_path(const char *path)
{
    if (path == NULL) return;

    strncpy(s_path, path, sizeof(s_path) - 1);
    s_path[sizeof(s_path) - 1] = '\0';
}

void fb_set_callback(fb_callback_t cb)
{
    s_callback = cb;
}

uint8_t fb_is_active(void)
{
    return s_active && s_owner && wegui.menu == s_owner;
}

/* 滚动使用 WeGui 毫秒时间基准，字形准备与绘制分离。 */
void fb_tick(uint16_t ms)
{
    uint8_t cursor;
    uint16_t length;
    uint16_t previous_offset = s_name_scroll_offset;

    if (!fb_is_active()) return;
    cursor = get_cursor();
    if (cursor != s_name_scroll_cursor) {
        s_name_scroll_cursor = cursor;
        /* 首次从句首停留的末段开始，循环返回时保留完整停留。 */
        s_name_scroll_ms = FB_NAME_HEAD_MS - FB_NAME_START_MS;
    } else {
        s_name_scroll_ms += ms;
    }
    s_name_scroll_offset = 0u;
    length = cursor > 0u && cursor <= FB_SLOT_COUNT ?
             lcd_get_utf8_string_xlen(s_name_buf[cursor - 1u]) : 0u;
    if (length > FB_NAME_WIDTH) {
        uint32_t distance = length - FB_NAME_WIDTH;
        uint32_t move = distance * FB_NAME_SCROLL_MS;
        uint32_t elapsed;

        if (move < FB_NAME_MOVE_MIN_MS) move = FB_NAME_MOVE_MIN_MS;
        s_name_scroll_ms %= FB_NAME_HEAD_MS + move * 2u + FB_NAME_TAIL_MS;
        elapsed = s_name_scroll_ms;
        if (elapsed > FB_NAME_HEAD_MS) {
            elapsed -= FB_NAME_HEAD_MS;
            if (elapsed < move) {
                s_name_scroll_offset = (uint16_t)(distance * elapsed / move);
            } else if (elapsed <= move + FB_NAME_TAIL_MS) {
                s_name_scroll_offset = (uint16_t)distance;
            } else {
                elapsed -= move + FB_NAME_TAIL_MS;
                s_name_scroll_offset = (uint16_t)(distance - distance * elapsed / move);
            }
        }
    }
#if WEGUI_FONT_CHINESE_EN == 2
    if (previous_offset != s_name_scroll_offset) fb_font_prepare(0u);
#else
    (void)previous_offset;
#endif
}

void fb_begin(void)
{
    s_list_source = NULL;
    s_owner = wegui.menu;
    memset(s_hist_idx, 0, sizeof(s_hist_idx));
    memset(fb_slots, 0, sizeof(fb_slots));

    s_top_idx     = 1;
    s_file_total  = fb_fs_get_count(s_path);
    s_current_idx = s_file_total > 0 ? 1 : 0;
    s_active = 1;
    s_suspended = 0;
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_notice = 0u;
#endif
    s_depth       = 0;

    refresh_slots();
    mList_par.ext_item_count = s_file_total;

    sync_cursor();
}

/* 平铺列表仅替换数据读取，共用窗口、字形和菜单绘制。 */
int fb_list_begin(const fb_list_source_t *source)
{
    uint16_t count;
    int rc;

    if (!source || !source->count || !source->path) return ERR_PARAM;
    rc = source->count(&count);
    if (rc != ERR_OK) return rc;
    s_list_source = source;
    s_owner = wegui.menu;
    s_top_idx = 1u;
    s_file_total = count;
    s_current_idx = count ? 1u : 0u;
    s_active = 1u;
    s_suspended = 0u;
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_notice = 0u;
#endif
    refresh_slots();
    sync_cursor();
    return ERR_OK;
}

/* 返回真实列表序号，显示槽位序号只用于绘制。 */
uint16_t fb_get_index(void)
{
    return fb_is_active() ? s_current_idx : 0u;
}

/* 浏览器行优先使用外置字形；未命中时逐字回退片内字库（含基础菜单字）。 */
static void fb_draw_name(int16_t x, int16_t y, char *text)
{
#if WEGUI_FONT_CHINESE_EN == 2
    uint8_t slot;

    for (slot = 0u; slot < FB_SLOT_COUNT && text != s_name_buf[slot]; slot++) {}
    if (slot < FB_SLOT_COUNT) {
        const char *p = text;

        while (*p && x < SCREEN_WIDTH) {
            uint16_t unicode = lcd_utf8_decode(&p);
            uint16_t i;

            if (unicode < 0x80u) {
                lcd_draw_ascii(x, y, (uint8_t)unicode);
                x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
                continue;
            }
            for (i = 0u; i < s_font_count && s_glyphs[i].unicode != unicode; i++) {}
            if (i < s_font_count) {
                lcd_draw_bitmap(x, y, 12u, 12u, s_glyphs[i].bitmap);
            } else {
                /* 外置字库缺字或未加载时，回退片内基础字库。 */
                unicode_t id;
                id.u8[0] = (uint8_t)(unicode >> 8);
                id.u8[1] = (uint8_t)unicode;
                lcd_draw_unicode(x, y, id);
            }
            x += 12u + lcd_driver.fonts_UTF8->scape;
        }
        return;
    }
#endif
    lcd_draw_utf8_string(x, y, text);
}

/* 只裁剪文件名文字区域，保留左侧标记和右侧滚动条。 */
void fb_draw_utf8_string(int16_t x, int16_t y, char *text)
{
    int16_t offset = 0;

    if (fb_is_active() && s_name_scroll_cursor > 0u &&
        s_name_scroll_cursor <= FB_SLOT_COUNT &&
        text == s_name_buf[s_name_scroll_cursor - 1u])
        offset = (int16_t)s_name_scroll_offset;
    lcd_set_driver_box((uint16_t)x, 0u, (uint16_t)(x + FB_NAME_WIDTH - 1u), SCREEN_HIGH - 1u);
    lcd_set_driver_mode((lcd_driver_mode_t)(COLOUR_MLIST_NORMAL_TEXT | 0x10));
    fb_draw_name((int16_t)(x - offset), y, text);
    lcd_set_driver_mode((lcd_driver_mode_t)COLOUR_MLIST_NORMAL_TEXT);
    lcd_set_driver_box(0u, 0u, SCREEN_WIDTH - 1u, SCREEN_HIGH - 1u);
}

void fb_quit(void)
{
#if WEGUI_FONT_CHINESE_EN == 2
    fb_font_clear();
#endif
    s_active    = 0;
    s_depth     = 0;
    s_callback  = 0x00;
    s_list_source = NULL;
    s_owner     = 0x00;
    s_suspended = 0;
    mList_par.ext_item_count = 0;
    memset(s_hist_idx, 0, sizeof(s_hist_idx));
}

/* ================================================================
 *  状态挂起 / 恢复
 * ================================================================ */

/* 挂起：仅清除活跃标记，保留全部浏览状态 */
void fb_suspend(void)
{
#if WEGUI_FONT_CHINESE_EN == 2
    fb_font_clear();
#endif
    s_active    = 0;
    s_owner     = 0x00;
    s_suspended = 1;
}

/* 恢复：重新激活，刷新目录视图，跳过入场动画 */
void fb_resume(void)
{
    if (!s_suspended) return;

    s_owner     = wegui.menu;
    s_active    = 1;
    s_suspended = 0;
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_notice = 0u;
#endif

    /* 重新扫描目录（文件可能增减） */
    if (s_list_source) {
        if (s_list_source->count(&s_file_total) != ERR_OK) s_file_total = 0u;
    } else s_file_total = fb_fs_get_count(s_path);

    /* 边界修正：文件数减少时防止越界 */
    if (s_current_idx > s_file_total) s_current_idx = s_file_total;
    if (s_current_idx < 1 && s_file_total > 0) s_current_idx = 1;
    if (s_top_idx > s_file_total)
        s_top_idx = (s_file_total >= FB_SLOT_COUNT) ? s_file_total - FB_SLOT_COUNT + 1 : 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* 定位光标到指定目录下的文件（用于切歌跟随、外部跳转等场景） */
void fb_set_cursor(const char *dir, uint16_t file_idx)
{
    if (!dir && !s_list_source) return;

    /* 目录变更则重新定位 */
    if (!s_list_source && strcmp(s_path, dir) != 0) {
        strncpy(s_path, dir, sizeof(s_path) - 1);
        s_path[sizeof(s_path) - 1] = '\0';
        s_file_total = fb_fs_get_count(s_path);
        s_depth = 0;
        memset(s_hist_idx, 0, sizeof(s_hist_idx));
        memset(s_hist_top, 0, sizeof(s_hist_top));
    }

    /* 边界修正 */
    if (file_idx > s_file_total) file_idx = s_file_total;
    if (file_idx < 1 && s_file_total > 0) file_idx = 1;
    s_current_idx = file_idx;

    /* 调整窗口使光标可见 */
    if (s_current_idx < s_top_idx || s_top_idx == 0)
        s_top_idx = s_current_idx;
    if (s_current_idx >= s_top_idx + FB_SLOT_COUNT)
        s_top_idx = s_current_idx - FB_SLOT_COUNT + 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* ================================================================
 *  按键处理（1=上 2=返回 3=下 4=确认）
 * ================================================================ */

uint8_t fb_key_handler(uint8_t key, uint8_t allow_loop)
{
    uint8_t cursor;

    /* 只处理已初始化且属于当前菜单的浏览器 */
    if (!fb_is_active()) return 0u;

    cursor = get_cursor();

    /* 标题确认与左键返回共用目录历史，保持标题/返回行语义一致。 */
    if (key == 4 && cursor == 0) key = 2;

    if (key == 1 || key == 3) {
        uint16_t previous = s_current_idx;
        uint16_t previous_top = s_top_idx;

        /* 0 是标题行；使用真实目录索引，不让四个显示槽位独立循环。 */
        if (key == 1 && s_current_idx > 0) {
            s_current_idx--;
        } else if (key == 1 && allow_loop && wegui.setting.menu_loop_en) {
            s_current_idx = s_file_total;
        } else if (key == 3 && s_current_idx < s_file_total) {
            s_current_idx++;
        } else if (key == 3 && allow_loop && wegui.setting.menu_loop_en) {
            s_current_idx = 0;
        }
        if (s_current_idx == previous) return 0u;

        if (s_current_idx == 0) {
            s_top_idx = 1;
        } else if (s_current_idx < s_top_idx) {
            s_top_idx = s_current_idx;
        } else if (s_current_idx >= s_top_idx + FB_SLOT_COUNT) {
            s_top_idx = s_current_idx - FB_SLOT_COUNT + 1;
        }
        if (s_top_idx != previous_top) refresh_slots();
        sync_cursor();
        return 1u;
    } else if (key == 2) { /* 返回 */
        if (s_list_source || s_depth == 0) {
            return wegui_mlist_Back_menu();
        }

        if (fb_fs_back(s_path) != 0) return 0u;

        s_file_total   = fb_fs_get_count(s_path);
        s_depth--;
        s_current_idx  = s_hist_idx[s_depth];
        s_top_idx      = s_hist_top[s_depth];
        refresh_slots();
        sync_cursor();

        /* 重置 mList 动画变量 → 产生与 wegui_enter_menu 一致的扇出效果 */
        mList_par.list_animation_temp_y = 0;
        mList_par.list_y_offset_cur     = 0;
        mList_par.list_y_offset_target  = 0;
    } else if (key == 4) { /* 确认 */
        if (s_list_source) {
            char path[FB_PATH_LEN];
            if (s_current_idx && s_callback &&
                s_list_source->path(s_current_idx, path, sizeof(path)) == ERR_OK)
                s_callback(path);
            return 1u;
        }
        /* 拼接选中项，路径过长时保留当前目录。 */
        if (fb_fs_enter(s_path, s_current_idx) != 0) return 0u;

        uint8_t is_dir = fb_fs_is_dir(s_path);

        /* 普通文件交给已注册的选中回调。 */
        if (!is_dir) {
            if (s_callback) {
                s_callback(s_path);
            } else {
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "暂不支持播放" : "Cannot play", 2000);
            }
            fb_fs_back(s_path);              /* 回到父目录 */
            s_file_total = fb_fs_get_count(s_path);
            return 1u;
        }

        /* 进入子目录前检查深度和条目数。 */
        s_file_total = fb_fs_get_count(s_path);

        if (s_depth >= FB_MAX_DEPTH) {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "目录层数过深" : "Folder depth limit", 2000);
            fb_fs_back(s_path);
            s_file_total = fb_fs_get_count(s_path);
            return 0u;
        }

        if (s_file_total == 0) {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "文件夹为空" : "Folder is empty", 2000);
            fb_fs_back(s_path);
            s_file_total = fb_fs_get_count(s_path);
            return 0u;
        }

        /* 进入子目录 */
        s_hist_idx[s_depth] = s_current_idx;
        s_hist_top[s_depth] = s_top_idx;
        s_depth++;
        s_current_idx = 1;
        s_top_idx     = 1;
        refresh_slots();

        wegui_mlist_set_cursor_id(1);

        /* 重置 mList 动画变量 → 产生与 wegui_enter_menu 一致的扇出效果 */
        mList_par.list_animation_temp_y = 0;
        mList_par.list_y_offset_cur     = 0;
        mList_par.list_y_offset_target  = 0;
    } else {
        return 0u;
    }
    return 1u;
}

#else /* !WEGUI_FB_EN */

/* 文件浏览器关闭时提供空实现。 */

void fb_set_path(const char *path)
{
    (void)path;
}

void fb_set_callback(fb_callback_t cb)
{
    (void)cb;
}

void fb_begin(void)
{
}

int fb_list_begin(const fb_list_source_t *source)
{
    (void)source;
    return ERR_NOT_SUPPORT;
}

uint16_t fb_get_index(void)
{
    return 0u;
}

void fb_quit(void)
{
}

uint8_t fb_key_handler(uint8_t key, uint8_t allow_loop)
{
    (void)key;
    (void)allow_loop;
    return 0u;
}

uint8_t fb_is_active(void)
{
    return 0;
}

void fb_suspend(void)
{
}

void fb_resume(void)
{
}

void fb_set_cursor(const char *dir, uint16_t file_idx)
{
    (void)dir;
    (void)file_idx;
}

#endif /* WEGUI_FB_EN */
