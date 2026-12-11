/**
 * @file    lcd_wegui_ext_fb.c
 * @brief   WeGui 文件浏览器的可见窗口及外置字形缓存
 */

#include "lcd_wegui_ext_fb.h"

#include <string.h>

#include "lcd_wegui_menu_mlist.h"

#if WEGUI_FB_EN || WEGUI_FONT_CHINESE_EN == 2
#include "fs_svc.h"
#endif

#if WEGUI_FONT_CHINESE_EN == 2

/* 限制每次文件系统持锁的读卡量，给音频读取留出机会。 */
#define FB_FONT_BATCH_SIZE 2u
#define FB_FONT_SLOT_COUNT 0x10000u
#define FB_TEXT_GLYPH_COUNT 64u

typedef struct {
    uint16_t unicode;
    uint8_t bitmap[FB_EXT_FONT_BITMAP_BYTES];
} fb_font_glyph_t;

/* <8sHHI> 文件头，后接 65536 个定长的 12x12 字模槽位。 */
static const uint8_t s_font_header[16] = {
    'P','E','B','B','M','P','1','2', 12,0,12,0, 0,0,1,0
};

static fb_font_glyph_t s_glyphs[FB_TEXT_GLYPH_COUNT];
static uint16_t s_requested[FB_TEXT_GLYPH_COUNT];
static uint32_t s_font_revision;
static int s_font_status = ERR_NOT_READY;
static uint8_t s_requested_count;
static uint8_t s_request_at;
static uint8_t s_font_pending;

/* 每个文件系统版本首次读取时校验文件头。 */
static int fb_fs_font_read(fb_font_glyph_t *glyphs, uint32_t count)
{
    fs_read_span_t spans[FB_FONT_BATCH_SIZE + 1u];
    uint8_t header[sizeof(s_font_header)];
    uint32_t size, n = 0u;
    int rc;

    if (count == 2u && glyphs[0].unicode > glyphs[1].unicode) {
        uint16_t first = glyphs[0].unicode;
        glyphs[0].unicode = glyphs[1].unicode;
        glyphs[1].unicode = first;
    }
    if (s_font_status != ERR_OK) {
        spans[n++] = (fs_read_span_t){0u, header, sizeof(header)};
    }
    for (uint32_t i = 0u; i < count; i++) {
        spans[n++] = (fs_read_span_t){
            sizeof(s_font_header) + (uint32_t)glyphs[i].unicode * FB_EXT_FONT_BITMAP_BYTES,
            glyphs[i].bitmap, FB_EXT_FONT_BITMAP_BYTES
        };
    }
    rc = fs_svc_read_spans(WEGUI_FONT_FILE_PATH, s_font_revision, spans, n, &size);
    if (rc == ERR_OK && (size < sizeof(s_font_header) + FB_FONT_SLOT_COUNT * FB_EXT_FONT_BITMAP_BYTES ||
        (s_font_status != ERR_OK && memcmp(header, s_font_header, sizeof(header)) != 0)))
        rc = ERR_FS_CORRUPT;
    if (rc == ERR_OK || rc == ERR_FS_CORRUPT || rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT)
        s_font_status = rc;
    return rc;
}

static int fb_font_check_revision(void)
{
    uint32_t revision;
    int rc = fs_svc_get_revision(WEGUI_FONT_FILE_PATH, &revision);

    if (rc != ERR_OK || revision != s_font_revision) {
        memset(s_glyphs, 0, sizeof(s_glyphs));
        s_font_status = ERR_NOT_READY;
        s_request_at = 0u;
        if (rc == ERR_OK) s_font_revision = revision;
    }
    return rc;
}

/* 脱离页面字形队列读取一个外置点阵。 */
int fb_ext_font_get_bitmap(uint32_t unicode, uint8_t *bitmap, uint32_t size)
{
    fb_font_glyph_t glyph;
    int rc;

    if (!bitmap || size < FB_EXT_FONT_BITMAP_BYTES) return ERR_PARAM;
    if (unicode < 0x80u || unicode >= FB_FONT_SLOT_COUNT ||
        (unicode >= 0xD800u && unicode <= 0xDFFFu)) return ERR_RANGE;
    rc = fb_font_check_revision();
    if (rc != ERR_OK) return rc;
    glyph.unicode = (uint16_t)unicode;
    rc = fb_fs_font_read(&glyph, 1u);
    if (rc == ERR_OK) memcpy(bitmap, glyph.bitmap, FB_EXT_FONT_BITMAP_BYTES);
    return rc;
}

static uint8_t fb_font_lookup(uint16_t unicode)
{
    uint8_t i;
    for (i = 0u; i < FB_TEXT_GLYPH_COUNT && s_glyphs[i].unicode != unicode; i++) {}
    return i;
}

static uint8_t fb_font_requested(uint16_t unicode)
{
    uint8_t i;
    for (i = 0u; i < s_requested_count && s_requested[i] != unicode; i++) {}
    return i < s_requested_count;
}

static void fb_font_collect(const char *text, uint16_t width)
{
    uint16_t x = 0u;

    while (text && *text && s_requested_count < FB_TEXT_GLYPH_COUNT && x < width) {
        uint16_t unicode = lcd_utf8_decode(&text);

        if (unicode < 0x80u) {
            x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
            continue;
        }
        x += 12u + lcd_driver.fonts_UTF8->scape;
        if (unicode >= 0xD800u && unicode <= 0xDFFFu) continue;
        if (!lcd_get_builtin_glyph(unicode) && !fb_font_requested(unicode))
            s_requested[s_requested_count++] = unicode;
    }
}

/* 替换待加载字形，复用缓存中的点阵。 */
void fb_text_schedule(const char *const *texts, uint8_t count)
{
    fb_text_clear();
    for (uint8_t i = 0u; texts && i < count; i++)
        fb_font_collect(texts[i], UINT16_MAX);
    s_font_pending = s_requested_count != 0u;
}

/* 至多读一批缺失字形。 */
int fb_text_update(void)
{
    fb_font_glyph_t missing[FB_FONT_BATCH_SIZE];
    uint8_t count = 0u;
    int rc;

    if (!s_font_pending) return ERR_OK;
    rc = fb_font_check_revision();
    if (rc == ERR_OK && s_font_status != ERR_OK && s_font_status != ERR_NOT_READY)
        rc = s_font_status;
    if (rc != ERR_OK) goto failed;
    while (s_request_at < s_requested_count && count < FB_FONT_BATCH_SIZE) {
        uint16_t unicode = s_requested[s_request_at++];
        if (fb_font_lookup(unicode) == FB_TEXT_GLYPH_COUNT) missing[count++].unicode = unicode;
    }
    if (count || s_font_status != ERR_OK) {
        rc = fb_fs_font_read(missing, count);
        if (rc != ERR_OK) goto failed;
        for (uint8_t i = 0u; i < count; i++) {
            uint8_t slot = fb_font_lookup(0u);
            /* 满时淘汰当前文本未请求的字形。 */
            if (slot == FB_TEXT_GLYPH_COUNT) {
                for (slot = 0u; fb_font_requested(s_glyphs[slot].unicode); slot++) {}
            }
            s_glyphs[slot] = missing[i];
        }
    }
    s_font_pending = s_request_at < s_requested_count;
    return ERR_OK;

failed:
    s_font_pending = 0u;
    return rc;
}

/* 同步准备静态页面所需的字形。 */
int fb_text_prepare_list(const char *const *texts, uint8_t count)
{
    int rc = ERR_OK;

    fb_text_schedule(texts, count);
    while (s_font_pending && rc == ERR_OK) rc = fb_text_update();
    if (rc != ERR_OK) fb_text_clear();
    return rc;
}

/* 同步准备两行文本。 */
int fb_text_prepare(const char *first, const char *second)
{
    const char *texts[2] = {first, second};

    return fb_text_prepare_list(texts, 2u);
}

/* 清除当前需求，保留点阵供后续页面复用。 */
void fb_text_clear(void)
{
    s_requested_count = 0u;
    s_request_at = 0u;
    s_font_pending = 0u;
}

/* 绘制时优先使用已加载的点阵。 */
void fb_text_draw(int16_t x, int16_t y, const char *text)
{
    if (!text) return;
    while (*text && x < SCREEN_WIDTH) {
        uint16_t unicode = lcd_utf8_decode(&text);
        uint8_t i;

        if (unicode < 0x80u) {
            lcd_draw_ascii(x, y, (uint8_t)unicode);
            x += lcd_driver.fonts_ASCII->width + lcd_driver.fonts_ASCII->scape;
            continue;
        }
        i = s_requested_count ? fb_font_lookup(unicode) : FB_TEXT_GLYPH_COUNT;
        if (i < FB_TEXT_GLYPH_COUNT) {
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

static int fb_fs_enter(char *path, uint16_t idx)
{
    char name[FB_NAME_LEN];
    int rc = fs_svc_dir_get_name(path, idx, name, sizeof(name));
    return rc == ERR_OK ? fs_svc_path_join(path, FB_PATH_LEN, name) : rc;
}

static uint8_t fb_fs_back(char *path)
{
    return (fs_svc_path_parent(path) == ERR_OK) ? 0 : 1;
}

#define FB_NAME_WIDTH       (SCREEN_WIDTH - FB_NAME_X - 4u)
#define FB_NAME_SCROLL_MS   40u   /**< 滚动一像素所需时间 */
#define FB_NAME_START_MS    400u  /**< 首次选中文件名的起动等待 */
#define FB_NAME_HEAD_MS     2000u /**< 回到文件名开头后的停留 */
#define FB_NAME_TAIL_MS     2000u /**< 文件名末尾停留 */
#define FB_NAME_MOVE_MIN_MS 600u  /**< 轻微溢出时的最短滑动时间 */

struct menu_t fb_slots[FB_SLOT_COUNT];
static char s_name_buf[FB_SLOT_COUNT][FB_NAME_LEN];
static uint32_t s_name_scroll_ms;
static uint16_t s_name_scroll_offset;
static uint8_t s_name_scroll_cursor;
#if WEGUI_FONT_CHINESE_EN == 2
static uint8_t s_font_notice;
#endif
static char s_path[FB_PATH_LEN] = "0:";
static uint32_t s_file_total;
static uint32_t s_current_idx; /**< 序号从 1 起，0 表示标题 */
static uint32_t s_top_idx;
static uint32_t s_dir_revision;
static int s_dir_error;
static uint8_t s_dir_cached;
static uint8_t s_dir_slots;    /**< 位图中置位的可见槽位是目录 */
static uint8_t s_depth;

static uint16_t s_hist_idx[FB_MAX_DEPTH];
static uint16_t s_hist_top[FB_MAX_DEPTH];

static uint8_t s_active;
static fb_callback_t s_callback;
static const fb_list_source_t *s_list_source; /**< 借用调用方持有的回调表 */
static menu_t *s_owner;
static uint8_t s_suspended;
static const fb_text_list_source_t *s_text_list;
static menu_t *s_saved_owner;
static uint16_t s_saved_total, s_saved_cursor, s_saved_top;

static uint8_t fb_directory_current(void)
{
    uint32_t revision;
    return s_dir_cached && fs_svc_get_revision(s_path, &revision) == ERR_OK &&
           revision == s_dir_revision;
}

static int fb_count_directory(void)
{
    int count;

    /* 先记版本，扫描过程中发生的修改也会使缓存失效。 */
    s_dir_cached = fs_svc_get_revision(s_path, &s_dir_revision) == ERR_OK;
    count = fs_svc_dir_count(s_path);
    s_dir_error = count < 0 ? count : ERR_OK;
    if (count < 0) s_dir_cached = 0u;
    s_file_total = count > UINT16_MAX ? UINT16_MAX : count > 0 ? (uint16_t)count : 0u;
    return count;
}

static void fb_show_directory_error(int error)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *text;

    switch (error) {
    case ERR_RANGE:
        text = chinese ? "打开失败\n文件路径过长" : "Cannot open\nPath too long";
        break;
    case ERR_NOT_FOUND:
    case ERR_FS_NOENT:
    case ERR_EMPTY:
        text = chinese ? "打开失败\n项目已不存在" : "Cannot open\nItem missing";
        break;
    case ERR_NOT_READY:
        text = chinese ? "打开失败\n存储未就绪" : "Cannot open\nStorage not ready";
        break;
    case ERR_TIMEOUT:
        text = chinese ? "目录读取失败\n读取超时" : "Folder read failed\nRead timed out";
        break;
    default:
        text = chinese ? "打开文件夹失败\n目录读取异常" : "Cannot open folder\nFolder read error";
        break;
    }
    wegui_push_message_tip(0, text, 2000u);
}

#if WEGUI_FONT_CHINESE_EN == 2
static void fb_font_schedule(void)
{
    uint8_t cursor = wegui_mlist_get_cursor_id();

    fb_text_clear();
    /* 优先补齐可见字符，再补当前文件名右侧的字形。 */
    for (uint8_t i = 0u; i < FB_SLOT_COUNT; i++)
        fb_font_collect(s_name_buf[i], FB_NAME_WIDTH);
    if (cursor && cursor <= FB_SLOT_COUNT)
        fb_font_collect(s_name_buf[cursor - 1u], UINT16_MAX);
    s_font_pending = 1u; /* 空目录也校验字库，以便报告缺失。 */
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
    if (entry->is_dir) s_dir_slots |= (uint8_t)(1u << slot);
    return slot + 1u == window->count ? 1 : 0;
}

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
        uint32_t left = s_file_total - s_top_idx + 1u;
        valid = (left > FB_SLOT_COUNT) ? FB_SLOT_COUNT : (uint8_t)left;
    }

    memset(s_name_buf, 0, sizeof(s_name_buf));
    s_dir_slots = 0u;
    window.first = s_top_idx;
    window.count = valid;
    if (s_text_list) {
        for (uint8_t i = 0u; i < valid; i++) {
            if (s_text_list->label(s_top_idx + i, s_name_buf[i], FB_NAME_LEN) != ERR_OK)
                s_name_buf[i][0] = '\0';
        }
    } else if (s_list_source) {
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
    } else {
        if (valid) s_dir_error = fs_svc_dir_walk(s_path, fb_fill_names, &window);
        if (s_dir_error != ERR_OK) {
            memset(s_name_buf, 0, sizeof(s_name_buf));
            s_dir_cached = 0u;
            fb_show_directory_error(s_dir_error);
        }
    }
    for (uint8_t i = 0; i < FB_SLOT_COUNT; i++) {
        if (i < valid) {
            char *name = s_name_buf[i];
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

    /* 滚动条按完整列表定位，菜单链表只含可见槽位。 */
    /* 极长的文本列表按比例映射滚动条，实际条目序号仍保留 32 位。 */
    if (s_file_total > UINT16_MAX) {
        mList_par.ext_item_count = UINT16_MAX;
        mList_par.ext_offset = (int32_t)(((uint64_t)(s_top_idx - 1u) * UINT16_MAX) / s_file_total)
                              * mList_par.list_y_scape;
    } else {
        mList_par.ext_item_count = (uint16_t)s_file_total;
        mList_par.ext_offset = (int32_t)(s_top_idx - 1u) * mList_par.list_y_scape;
    }

    mList_par.scrool_timer = 0;
}

static void sync_cursor(void)
{
    uint8_t cursor;

    if (s_current_idx >= s_top_idx && s_current_idx - s_top_idx < FB_SLOT_COUNT) {
        cursor = (uint8_t)(s_current_idx - s_top_idx + 1);
    } else if (s_current_idx == 0) {
        cursor = 0;
    } else {
        cursor = 1;
    }
    wegui_mlist_set_cursor_id(cursor);
#if WEGUI_FONT_CHINESE_EN == 2
    if (fb_is_active()) fb_font_schedule();
#endif
}

void fb_set_path(const char *path)
{
    if (path == NULL) return;

    strncpy(s_path, path, sizeof(s_path) - 1);
    s_path[sizeof(s_path) - 1] = '\0';
    s_dir_cached = 0u;
}

void fb_set_callback(fb_callback_t cb)
{
    s_callback = cb;
}

uint8_t fb_is_active(void)
{
    return s_active && s_owner && wegui.menu == s_owner;
}

/* 在 WeGui 绘制前推进横滚并补读一批字形。 */
void fb_tick(uint16_t ms)
{
    uint8_t cursor;
    uint16_t length;

    if (!fb_is_active()) return;
    cursor = wegui_mlist_get_cursor_id();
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
    int rc = fb_text_update();
    if (rc == ERR_OK && s_font_status == ERR_OK) s_font_notice = 0u;
    else if (rc != ERR_OK && !s_font_notice) {
        s_font_notice = 1u;
        LOG_W("font unavailable: %d", rc);
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               (rc == ERR_FS_CORRUPT ? "字库损坏" : "无字库") :
                               (rc == ERR_FS_CORRUPT ? "Font damaged" : "Font missing"), 2000);
    }
#endif
}

/* 初始化目录及首屏窗口。 */
void fb_begin(void)
{
    s_list_source = NULL;
    s_owner = wegui.menu;
    memset(s_hist_idx, 0, sizeof(s_hist_idx));
    memset(fb_slots, 0, sizeof(fb_slots));

    s_top_idx     = 1;
    fb_count_directory();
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
    return fb_is_active() && !s_text_list ? (uint16_t)s_current_idx : 0u;
}

int fb_text_list_begin(const fb_text_list_source_t *source, uint32_t count)
{
    if (!source || !source->label || !source->select || !count) return ERR_PARAM;
    if (s_active || s_text_list) return ERR_BUSY;

    s_saved_owner = s_owner;
    s_saved_total = (uint16_t)s_file_total;
    s_saved_cursor = (uint16_t)s_current_idx;
    s_saved_top = (uint16_t)s_top_idx;
    s_text_list = source;
    s_owner = wegui.menu;
    s_file_total = count;
    s_current_idx = s_top_idx = 1u;
    s_active = 1u;
    /* 窗口即将被章节标题覆盖，恢复目录时重新读取。 */
    s_dir_cached = 0u;
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_notice = 0u;
#endif
    refresh_slots();
    sync_cursor();
    return ERR_OK;
}

void fb_text_list_end(void)
{
    if (!s_text_list) return;
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_clear();
#endif
    s_text_list = NULL;
    s_active = 0u;
    s_owner = s_saved_owner;
    s_file_total = s_saved_total;
    s_current_idx = s_saved_cursor;
    s_top_idx = s_saved_top;
    mList_par.ext_item_count = 0u;
}

static void fb_draw_name(int16_t x, int16_t y, char *text)
{
#if WEGUI_FONT_CHINESE_EN == 2
    uint8_t slot;

    for (slot = 0u; slot < FB_SLOT_COUNT && text != s_name_buf[slot]; slot++) {}
    if (slot < FB_SLOT_COUNT) {
        fb_text_draw(x, y, text);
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

/* 释放浏览状态，本页字形仍可在缓存中复用。 */
void fb_quit(void)
{
    fb_text_list_end();
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_clear();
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

/* 保留目录和光标供返回时复用。 */
void fb_suspend(void)
{
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_clear();
#endif
    s_active    = 0;
    s_suspended = 1;
    mList_par.ext_item_count = 0u;
}

/* 目录版本相同时复用可见窗口。 */
void fb_resume(void)
{
    if (!s_suspended || s_owner != wegui.menu) return;

    s_owner     = wegui.menu;
    s_active    = 1;
    s_suspended = 0;
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_notice = 0u;
#endif

    if (!s_list_source && fb_directory_current()) {
        mList_par.ext_item_count = s_file_total;
        mList_par.ext_offset = (int32_t)(s_top_idx - 1u) * mList_par.list_y_scape;
        sync_cursor();
        return;
    }

    if (s_list_source) {
        uint16_t count;
        s_file_total = s_list_source->count(&count) == ERR_OK ? count : 0u;
    } else fb_count_directory();

    if (s_current_idx > s_file_total) s_current_idx = s_file_total;
    if (s_current_idx < 1 && s_file_total > 0) s_current_idx = 1;
    if (s_top_idx > s_file_total)
        s_top_idx = (s_file_total >= FB_SLOT_COUNT) ? s_file_total - FB_SLOT_COUNT + 1 : 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* 定位文件并让光标落在可见窗口内。 */
void fb_set_cursor(const char *dir, uint16_t file_idx)
{
    if (!dir && !s_list_source) return;

    if (!s_list_source && strcmp(s_path, dir) != 0) {
        strncpy(s_path, dir, sizeof(s_path) - 1);
        s_path[sizeof(s_path) - 1] = '\0';
        fb_count_directory();
        s_depth = 0;
        memset(s_hist_idx, 0, sizeof(s_hist_idx));
        memset(s_hist_top, 0, sizeof(s_hist_top));
    }

    if (file_idx > s_file_total) file_idx = s_file_total;
    if (file_idx < 1 && s_file_total > 0) file_idx = 1;
    s_current_idx = file_idx;

    if (s_current_idx < s_top_idx || s_top_idx == 0)
        s_top_idx = s_current_idx;
    if (s_current_idx >= s_top_idx + FB_SLOT_COUNT)
        s_top_idx = s_current_idx - FB_SLOT_COUNT + 1;
    if (s_top_idx < 1) s_top_idx = 1;

    refresh_slots();
    sync_cursor();
}

/* 返回当前曲目时优先使用有效窗口中的目录序号。 */
uint8_t fb_select_visible_file(const char *dir, const char *name)
{
    if (!name[0] || !fb_is_active() || s_list_source ||
        strcmp(s_path, dir) != 0 || !fb_directory_current())
        return 0u;
    for (uint8_t slot = 0u; slot < FB_SLOT_COUNT; slot++) {
        if (!(s_dir_slots & (1u << slot)) && strcmp(s_name_buf[slot], name) == 0) {
            s_current_idx = (uint16_t)(s_top_idx + slot);
            sync_cursor();
            return 1u;
        }
    }
    return 0u;
}

/* 跨目录定位后，返回时再查各级父目录的光标位置。 */
int fb_reveal_file(const char *root, const char *path)
{
    char directory[FB_PATH_LEN];
    const char *separator;
    size_t root_len, dir_len;
    uint8_t depth = 0u;
    int index;

    if (!root || !root[0] || !path) return ERR_PARAM;
    if (!fb_is_active() || s_list_source || s_text_list) return ERR_NOT_READY;
    root_len = strlen(root);
    if (strncmp(path, root, root_len) != 0 || path[root_len] != '/') return ERR_PARAM;
    separator = strrchr(path, '/');
    if (!separator[1]) return ERR_PARAM;
    dir_len = (size_t)(separator - path);
    if (dir_len >= sizeof(directory)) return ERR_RANGE;
    memcpy(directory, path, dir_len);
    directory[dir_len] = '\0';

    if (fb_select_visible_file(directory, separator + 1)) return ERR_OK;
    for (size_t i = root_len; i < dir_len; i++) {
        if (directory[i] == '/' && ++depth > FB_MAX_DEPTH) return ERR_RANGE;
    }
    index = fs_svc_dir_get_index(directory, separator + 1);
    if (index < 0) return index;
    if (index > UINT16_MAX) return ERR_RANGE;

    fb_set_cursor(directory, (uint16_t)index);
    s_depth = depth;
    return index ? ERR_OK : ERR_NOT_FOUND;
}

/* 将按键作用于实际目录序号。 */
uint8_t fb_key_handler(uint8_t key, uint8_t allow_loop)
{
    uint8_t cursor;

    if (!fb_is_active()) return 0u;

    cursor = wegui_mlist_get_cursor_id();

    /* 标题确认与左键返回共用目录历史，保持标题/返回行语义一致。 */
    if (key == 4 && cursor == 0) key = 2;

    if (key == 1 || key == 3) {
        uint32_t previous = s_current_idx;
        uint32_t previous_top = s_top_idx;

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
        } else if (s_current_idx - s_top_idx >= FB_SLOT_COUNT) {
            s_top_idx = s_current_idx - FB_SLOT_COUNT + 1;
        }
        if (s_top_idx != previous_top) refresh_slots();
        sync_cursor();
        return 1u;
    } else if (key == 2) {
        const char *name;

        if (s_text_list || s_list_source || s_depth == 0) {
            return wegui_mlist_Back_menu();
        }

        /* 截断路径后，末级目录名仍保存在终止符后方。 */
        name = fs_svc_path_name(s_path);
        if (fb_fs_back(s_path) != 0) return 0u;

        fb_count_directory();
        s_depth--;
        s_current_idx  = s_hist_idx[s_depth];
        s_top_idx      = s_hist_top[s_depth];
        if (!s_current_idx) {
            int index = fs_svc_dir_get_index(s_path, name);

            s_current_idx = index > 0 && (uint32_t)index <= s_file_total ?
                            (uint32_t)index : (s_file_total ? 1u : 0u);
            s_top_idx = s_current_idx >= FB_SLOT_COUNT ? s_current_idx - FB_SLOT_COUNT + 1u : 1u;
        }
        refresh_slots();
        sync_cursor();

        /* 重置 mList 动画变量 → 产生与 wegui_enter_menu 一致的扇出效果 */
        mList_par.list_animation_temp_y = 0;
        mList_par.list_y_offset_cur     = 0;
        mList_par.list_y_offset_target  = 0;
    } else if (key == 4) {
        if (s_text_list) {
            s_text_list->select(s_current_idx);
            return 1u;
        }
        if (s_list_source) {
            char path[FB_PATH_LEN];
            if (s_current_idx && s_callback &&
                s_list_source->path((uint16_t)s_current_idx, path, sizeof(path)) == ERR_OK)
                s_callback(path);
            return 1u;
        }
        int is_dir, rc;
        if (s_dir_error != ERR_OK || (s_dir_cached && !fb_directory_current())) {
            /* 目录顺序可能已变，先让屏幕和光标反映新内容。 */
            fb_suspend();
            fb_resume();
            return 1u;
        }
        if (!s_current_idx) return 0u;
        if (cursor && cursor <= FB_SLOT_COUNT && s_name_buf[cursor - 1u][0] &&
            s_dir_cached) {
            rc = fs_svc_path_join(s_path, sizeof(s_path), s_name_buf[cursor - 1u]);
            is_dir = (s_dir_slots & (1u << (cursor - 1u))) != 0u;
        } else {
            rc = fb_fs_enter(s_path, s_current_idx);
            is_dir = rc == ERR_OK ? fs_svc_is_dir(s_path) : 0;
        }
        if (rc != ERR_OK || is_dir < 0) {
            if (rc == ERR_OK) fb_fs_back(s_path);
            fb_show_directory_error(rc != ERR_OK ? rc : is_dir);
            return 0u;
        }

        /* 普通文件交给已注册的选中回调。 */
        if (!is_dir) {
            if (s_callback) {
                s_callback(s_path);
            } else {
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "暂不支持播放" : "Cannot play", 2000);
            }
            fb_fs_back(s_path);              /* 回到父目录 */
            return 1u;
        }

        /* 进入子目录前检查深度和条目数。 */
        if (s_depth >= FB_MAX_DEPTH) {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "目录层数过深" : "Folder depth limit", 2000);
            fb_fs_back(s_path);
            return 0u;
        }

        rc = fb_count_directory();
        if (rc <= 0) {
            if (rc < 0) fb_show_directory_error(rc);
            else wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                        "文件夹为空" : "Folder is empty", 2000);
            fb_fs_back(s_path);
            fb_count_directory();
            return 0u;
        }

        /* 进入子目录 */
        s_hist_idx[s_depth] = s_current_idx;
        s_hist_top[s_depth] = s_top_idx;
        s_depth++;
        s_current_idx = 1;
        s_top_idx     = 1;
        refresh_slots();

        sync_cursor();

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

int fb_text_list_begin(const fb_text_list_source_t *source, uint32_t count)
{
    (void)source;
    (void)count;
    return ERR_NOT_SUPPORT;
}

void fb_text_list_end(void)
{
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

uint8_t fb_select_visible_file(const char *dir, const char *name)
{
    (void)dir;
    (void)name;
    return 0u;
}

int fb_reveal_file(const char *root, const char *path)
{
    (void)root;
    (void)path;
    return ERR_NOT_SUPPORT;
}

#endif /* WEGUI_FB_EN */
