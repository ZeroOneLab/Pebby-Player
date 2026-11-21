/**
 * @file    app_ui_ebook.c
 * @brief   固定缓存的 TXT 多编码阅读、历史与 SD 导航索引
 */
#include "app_ui_ebook.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "fs_svc.h"
#include "os_svc.h"
#include "lcd_driver.h"
#include "lcd_wegui_ext_fb.h"

#define LOG_TAG "app_ebook"
#include "log_svc.h"

#define EBOOK_ROWS          4u
#define EBOOK_ROW_BYTES     32u
#define EBOOK_READ_BYTES    256u
#define EBOOK_HISTORY       32u
#define EBOOK_RECORD_BYTES  156u
#define EBOOK_SAVE_MS       30000u
#define EBOOK_DIR           APP_SD_SYSTEM_DIR "/BOOKS"
#define EBOOK_INDEX_DIR     EBOOK_DIR "/INDEX"
#define EBOOK_RECENT_MAX    32u
#define EBOOK_RECENT_BYTES  140u
#define EBOOK_INDEX_HEADER  168u
#define EBOOK_INDEX_RECORD  12u
#define EBOOK_INDEX_PAGES   32u

enum { BOOK_READ, BOOK_MENU, BOOK_PERCENT, BOOK_CHAPTERS, BOOK_ENCODING, BOOK_INDEXING };
enum { BOOK_AUTO, BOOK_UTF8, BOOK_GBK, BOOK_UTF16_LE, BOOK_UTF16_BE, BOOK_ENCODING_COUNT };
enum { BOOK_GO_PERCENT, BOOK_GO_CHAPTERS, BOOK_GO_PREVIOUS };
enum { BOOK_MENU_CONTINUE, BOOK_MENU_CHAPTERS, BOOK_MENU_PERCENT, BOOK_MENU_ENCODING,
       BOOK_MENU_END, BOOK_MENU_COUNT };
enum { BOOK_PROGRESS_READ = 1u, BOOK_PROGRESS_REFLOW = 2u };

typedef struct {
    char path[FB_PATH_LEN];
    uint8_t buffer[EBOOK_READ_BYTES]; /* 正文读缓存与进度记录共用，使用前使读缓存失效。 */
    char rows[EBOOK_ROWS][EBOOK_ROW_BYTES];
    uint32_t history[EBOOK_HISTORY];
    uint32_t generation;
    uint32_t size;
    uint32_t head_crc;
    uint32_t path_crc;
    uint32_t sequence;
    uint32_t saved_offset;
    uint32_t bookmark;
    uint32_t data_start;
    uint32_t page_start;
    uint32_t next_start;
    uint32_t position;
    uint32_t scan_target;
    uint32_t save_tick;
    uint32_t media_tick;
    uint32_t stamp;
    uint32_t tail_crc;
    uint32_t recent_generation;
    uint32_t recent_sequence;
    uint32_t recent_files;
    uint32_t page_index_count;
    uint32_t chapter_count;
    uint32_t chapter_selected;
    uint32_t scan_position;
    uint32_t scan_page;
    uint32_t scan_page_number;
    uint32_t scan_line_start;
    uint32_t scan_line_page;
    char scan_line[64];
    uint8_t recent_order[EBOOK_RECENT_MAX];
    int16_t jump_percent;
    uint16_t scan_line_chars;
    uint16_t read_pos;
    uint16_t read_len;
    int error;
    uint8_t history_count;
    uint8_t row;
    uint8_t x;
    uint8_t building;
    uint8_t valid_page;
    uint8_t dirty;
    uint8_t have_saved;
    uint8_t save_slot;
    uint8_t browser_started;
    uint8_t resume_browser;
    uint8_t open_pending;
    uint8_t font_error;
    uint8_t view;
    uint8_t action;
    uint8_t encoding;
    uint8_t auto_encoding;
    uint8_t encoding_request;
    uint8_t saved_encoding;
    uint8_t saved_effective;
    uint8_t progress_flags;
    uint8_t saved_flags;
    uint8_t encoding_selected;
    uint8_t recent_count;
    uint8_t recent_loaded;
    uint8_t recent_pending;
    uint8_t from_recent;
    uint8_t browser_recent;
    uint8_t index_ready;
    uint8_t index_purpose;
    uint8_t scan_row;
    uint8_t scan_x;
    uint8_t scan_line_len;
} ebook_ui_t;

static ebook_ui_t s_book;
typedef char ebook_static_budget[(sizeof(ebook_ui_t) <= 1024u) ? 1 : -1];

static void ebook_prepare_rows(void);
static int ebook_recent_load(void);
static int ebook_recent_promote(void);
static void ebook_index_load(void);
static int ebook_index_start(uint8_t purpose);
static void ebook_index_step(void);
static int ebook_chapters_prepare(void);
static void ebook_navigate(uint8_t purpose);
static void ebook_enter_read(void);

static uint32_t ebook_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ebook_put_u32(uint8_t *p, uint32_t value)
{
    for (uint8_t i = 0u; i < 4u; i++) p[i] = (uint8_t)(value >> (i * 8u));
}

static uint32_t ebook_crc(const uint8_t *p, uint32_t size)
{
    uint32_t crc = UINT32_MAX;
    while (size--) {
        crc ^= *p++;
        for (uint8_t i = 0u; i < 8u; i++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

static void ebook_tip(char *zh, char *en)
{
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ? zh : en, 2000u);
}

void app_ebook_ui_show_controls(void)
{
    wegui_push_message_tip(4, wegui.setting.language == zh_CN ?
                          "方向键翻页\n短按中键保存\n长按中键回书籍菜单\n菜单左退右进" :
                          "Arrows: turn page\nTap OK: save\nHold OK: book menu\nMenu: L back R OK", 8000u);
}

void app_ebook_ui_show_formats(void)
{
    wegui_push_message_tip(4, wegui.setting.language == zh_CN ?
                          "TXT: UTF-8 / GBK\nGB2312及UTF-16 BOM\n书籍菜单可选编码\nEPUB/PDF请转TXT" :
                          "TXT: UTF-8 / GBK\nGB2312, UTF-16 BOM\nEncoding: book menu\nEPUB/PDF: to TXT", 8000u);
}

static void ebook_seek(uint32_t offset)
{
    uint32_t start = s_book.position - s_book.read_pos;
    if (s_book.read_len && offset >= start && offset - start <= s_book.read_len) {
        s_book.read_pos = (uint16_t)(offset - start);
        s_book.position = offset;
        return;
    }
    s_book.position = offset;
    s_book.read_pos = 0u;
    s_book.read_len = 0u;
}

/* 短事务带挂载编号，无常驻句柄；拔卡后的请求不能落到新卡。 */
static int ebook_peek(uint8_t *byte)
{
    uint32_t actual;
    int rc;
    if (s_book.position >= s_book.size) return ERR_EMPTY;
    if (s_book.read_pos == s_book.read_len) {
        uint32_t count = s_book.size - s_book.position;
        if (count > sizeof(s_book.buffer)) count = sizeof(s_book.buffer);
        rc = fs_svc_read_at(s_book.path, s_book.generation, s_book.position,
                            s_book.buffer, count, &actual);
        if (rc != ERR_OK) return rc;
        if (actual != count) return ERR_IO;
        s_book.read_pos = 0u;
        s_book.read_len = (uint16_t)actual;
    }
    *byte = s_book.buffer[s_book.read_pos];
    return ERR_OK;
}

static int ebook_byte(uint8_t *byte)
{
    int rc = ebook_peek(byte);
    if (rc == ERR_OK) { s_book.read_pos++; s_book.position++; }
    return rc;
}

/* 严格验证字符边界，不允许 GBK 转码函数静默跳过坏字节。 */
static int ebook_raw_character(uint32_t *code)
{
    uint8_t first, byte, count;
    uint32_t value, minimum;
    int rc = ebook_byte(&first);
    if (rc != ERR_OK) return rc;
    if (s_book.encoding == BOOK_UTF16_LE || s_book.encoding == BOOK_UTF16_BE) {
        rc = ebook_byte(&byte);
        if (rc != ERR_OK) return rc == ERR_EMPTY ? ERR_FRAME : rc;
        value = s_book.encoding == BOOK_UTF16_LE ? (uint32_t)first | (uint32_t)byte << 8 :
                                                  (uint32_t)first << 8 | byte;
        if (value >= 0xD800u && value <= 0xDBFFu) {
            uint32_t high = value;
            rc = ebook_byte(&first);
            if (rc == ERR_OK) rc = ebook_byte(&byte);
            if (rc != ERR_OK) return rc == ERR_EMPTY ? ERR_FRAME : rc;
            value = s_book.encoding == BOOK_UTF16_LE ? (uint32_t)first | (uint32_t)byte << 8 :
                                                      (uint32_t)first << 8 | byte;
            if (value < 0xDC00u || value > 0xDFFFu) return ERR_FRAME;
            value = 0x10000u + ((high - 0xD800u) << 10) + value - 0xDC00u;
        } else if (value >= 0xDC00u && value <= 0xDFFFu) return ERR_FRAME;
        *code = value > 0xFFFFu ? '?' : value;
        return value ? ERR_OK : ERR_FRAME;
    }
    if (first < 0x80u) {
        *code = first;
        return first == 0u ? ERR_FRAME : ERR_OK;
    }
    if (s_book.encoding == BOOK_GBK) {
        uint8_t gbk[2];
        char utf8[4];
        int length;
        rc = ebook_byte(&byte);
        if (rc != ERR_OK) return rc == ERR_EMPTY ? ERR_FRAME : rc;
        if (first < 0x81u || first > 0xFEu || byte < 0x40u || byte > 0xFEu || byte == 0x7Fu)
            return ERR_FRAME;
        gbk[0] = first; gbk[1] = byte;
        length = fs_svc_gbk_to_utf8(gbk, 2u, utf8, sizeof(utf8));
        if (length < 1 || length > 3) return ERR_FRAME;
        value = (uint8_t)utf8[0] & (length == 3 ? 0x0Fu : (length == 2 ? 0x1Fu : 0x7Fu));
        for (int i = 1; i < length; i++) value = (value << 6) | ((uint8_t)utf8[i] & 0x3Fu);
        *code = value;
        return ERR_OK;
    }
    if (first >= 0xC2u && first <= 0xDFu) {
        count = 1u; value = first & 0x1Fu; minimum = 0x80u;
    } else if (first >= 0xE0u && first <= 0xEFu) {
        count = 2u; value = first & 0x0Fu; minimum = 0x800u;
    } else if (first >= 0xF0u && first <= 0xF4u) {
        count = 3u; value = first & 0x07u; minimum = 0x10000u;
    } else return ERR_FRAME;
    while (count--) {
        rc = ebook_byte(&byte);
        if (rc != ERR_OK) return rc == ERR_EMPTY ? ERR_FRAME : rc;
        if ((byte & 0xC0u) != 0x80u) return ERR_FRAME;
        value = (value << 6) | (byte & 0x3Fu);
    }
    if (value < minimum || value > 0x10FFFFu ||
        (value >= 0xD800u && value <= 0xDFFFu)) return ERR_FRAME;
    *code = value > 0xFFFFu ? '?' : value;
    return ERR_OK;
}

/* CRLF、CR 和 LF 在所有输入编码中都按一次换行处理。 */
static int ebook_character(uint32_t *code)
{
    int rc = ebook_raw_character(code);
    if (rc == ERR_OK && *code == '\r') {
        uint32_t position = s_book.position, next;
        rc = ebook_raw_character(&next);
        if (rc != ERR_OK && rc != ERR_EMPTY) return rc;
        if (rc == ERR_OK && next != '\n') ebook_seek(position);
        *code = '\n';
        return ERR_OK;
    }
    return rc;
}

static uint8_t ebook_utf8_sample(const uint8_t *p, uint32_t size)
{
    uint32_t at = 0u;
    while (at < size) {
        uint8_t first = p[at++], count;
        uint32_t value, minimum;
        if (first < 0x80u) { if (!first) return 0u; continue; }
        if (first >= 0xC2u && first <= 0xDFu) { count = 1u; value = first & 31u; minimum = 0x80u; }
        else if (first >= 0xE0u && first <= 0xEFu) { count = 2u; value = first & 15u; minimum = 0x800u; }
        else if (first >= 0xF0u && first <= 0xF4u) { count = 3u; value = first & 7u; minimum = 0x10000u; }
        else return 0u;
        if (count > size - at) return 1u; /* 样本末尾可落在字符中间。 */
        while (count--) {
            uint8_t byte = p[at++];
            if ((byte & 0xC0u) != 0x80u) return 0u;
            value = (value << 6) | (byte & 63u);
        }
        if (value < minimum || value > 0x10FFFFu || (value >= 0xD800u && value <= 0xDFFFu)) return 0u;
    }
    return 1u;
}

static uint8_t ebook_encode(uint32_t code, char *bytes)
{
    if (code < 0x80u) { bytes[0] = (char)code; return 1u; }
    if (code < 0x800u) {
        bytes[0] = (char)(0xC0u | (code >> 6)); bytes[1] = (char)(0x80u | (code & 63u));
        return 2u;
    }
    bytes[0] = (char)(0xE0u | (code >> 12));
    bytes[1] = (char)(0x80u | ((code >> 6) & 63u)); bytes[2] = (char)(0x80u | (code & 63u));
    return 3u;
}

static void ebook_record_path(char *path, uint32_t size)
{
    snprintf(path, size, EBOOK_DIR "/%08lX.DAT", (unsigned long)s_book.path_crc);
}

/* 路径哈希只用于定位；完整路径、文件长度与头部指纹共同校验身份。 */
static uint8_t ebook_record_valid(void)
{
    const uint8_t *p = s_book.buffer;
    uint32_t offset = ebook_u32(p + 20u);
    uint8_t format = memcmp(p, "PBTXT01", 8u) == 0 ||
        (memcmp(p, "PBTX2", 5u) == 0 && p[5] <= BOOK_UTF16_BE &&
         p[6] >= BOOK_UTF8 && p[6] <= BOOK_UTF16_BE &&
         (p[7] == 0u || p[7] == BOOK_PROGRESS_READ ||
          p[7] == (BOOK_PROGRESS_READ | BOOK_PROGRESS_REFLOW)));
    return format &&
           ebook_u32(p + 12u) == s_book.size &&
           ebook_u32(p + 16u) == s_book.head_crc &&
           offset >= s_book.data_start &&
           (offset < s_book.size || offset == s_book.data_start) &&
           memcmp(p + 24u, s_book.path, FB_PATH_LEN) == 0 &&
           ebook_u32(p + 152u) == ebook_crc(p, 152u);
}

static void ebook_load_progress(void)
{
    char path[64];
    uint32_t actual, sequence;
    int rc;
    ebook_record_path(path, sizeof(path));
    for (uint8_t slot = 0u; slot < 2u; slot++) {
        uint8_t current_format;
        rc = fs_svc_read_at(path, s_book.generation, slot * EBOOK_RECORD_BYTES,
                            s_book.buffer, EBOOK_RECORD_BYTES, &actual);
        if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) break;
        if (rc != ERR_OK) { LOG_W("progress read failed: %d", rc); break; }
        if (actual != EBOOK_RECORD_BYTES || !ebook_record_valid()) continue;
        sequence = ebook_u32(s_book.buffer + 8u);
        if (s_book.have_saved && (int32_t)(sequence - s_book.sequence) <= 0) continue;
        s_book.have_saved = 1u;
        s_book.save_slot = slot;
        s_book.sequence = sequence;
        s_book.saved_offset = ebook_u32(s_book.buffer + 20u);
        current_format = memcmp(s_book.buffer, "PBTX2", 5u) == 0;
        s_book.encoding_request = current_format ? s_book.buffer[5] : BOOK_AUTO;
        s_book.encoding = current_format ? s_book.buffer[6] : BOOK_UTF8;
        s_book.progress_flags = current_format ? s_book.buffer[7] : BOOK_PROGRESS_READ;
        s_book.saved_encoding = s_book.encoding_request;
        s_book.saved_effective = s_book.encoding;
        s_book.saved_flags = s_book.progress_flags;
    }
    s_book.read_len = s_book.read_pos = 0u;
}

static int ebook_save_progress(void)
{
    char path[64];
    uint8_t slot = s_book.have_saved ? (uint8_t)(1u - s_book.save_slot) : 0u;
    int rc;
    if (s_book.error) return ERR_NOT_READY;
    if (!s_book.have_saved && !s_book.progress_flags && s_book.encoding_request == BOOK_AUTO)
        return ERR_OK;
    if (s_book.have_saved && s_book.saved_offset == s_book.bookmark &&
        s_book.saved_encoding == s_book.encoding_request &&
        s_book.saved_effective == s_book.encoding && s_book.saved_flags == s_book.progress_flags)
        return ERR_OK;
    rc = fs_svc_mkdir(APP_SD_SYSTEM_DIR, s_book.generation);
    if (rc == ERR_OK) rc = fs_svc_mkdir(EBOOK_DIR, s_book.generation);
    if (rc != ERR_OK) return rc;
    /* 正文缓存失效，但 position 保持在下一个尚未消费的字节。 */
    s_book.read_len = s_book.read_pos = 0u;
    memset(s_book.buffer, 0, EBOOK_RECORD_BYTES);
    memcpy(s_book.buffer, "PBTX2", 5u);
    s_book.buffer[5] = s_book.encoding_request;
    s_book.buffer[6] = s_book.encoding;
    s_book.buffer[7] = s_book.progress_flags;
    ebook_put_u32(s_book.buffer + 8u, s_book.sequence + 1u);
    ebook_put_u32(s_book.buffer + 12u, s_book.size);
    ebook_put_u32(s_book.buffer + 16u, s_book.head_crc);
    ebook_put_u32(s_book.buffer + 20u, s_book.bookmark);
    memcpy(s_book.buffer + 24u, s_book.path, FB_PATH_LEN);
    ebook_put_u32(s_book.buffer + 152u, ebook_crc(s_book.buffer, 152u));
    ebook_record_path(path, sizeof(path));
    rc = fs_svc_write_at(path, s_book.generation, slot * EBOOK_RECORD_BYTES,
                         s_book.buffer, EBOOK_RECORD_BYTES, 0u);
    if (rc == ERR_OK) {
        s_book.have_saved = 1u;
        s_book.save_slot = slot;
        s_book.sequence++;
        s_book.saved_offset = s_book.bookmark;
        s_book.saved_encoding = s_book.encoding_request;
        s_book.saved_effective = s_book.encoding;
        s_book.saved_flags = s_book.progress_flags;
    }
    return rc;
}

static void ebook_start_page(uint32_t offset)
{
    ebook_seek(offset);
    s_book.page_start = offset;
    s_book.row = s_book.x = 0u;
    memset(s_book.rows, 0, sizeof(s_book.rows));
    s_book.building = 1u;
    s_book.dirty = 1u;
}

static void ebook_history_add(uint32_t offset)
{
    if (s_book.history_count && s_book.history[s_book.history_count - 1u] == offset) return;
    if (s_book.history_count == EBOOK_HISTORY) {
        memmove(s_book.history, s_book.history + 1u, (EBOOK_HISTORY - 1u) * sizeof(uint32_t));
        s_book.history_count--;
    }
    s_book.history[s_book.history_count++] = offset;
}

static void ebook_fail(int rc)
{
    s_book.error = rc;
    if (s_book.view != BOOK_READ) {
        s_book.view = BOOK_MENU;
        ebook_tip("文件读取失败", "Cannot read file");
    }
    s_book.building = 0u;
    s_book.dirty = 1u;
    LOG_W("reading stopped: %d", rc);
}

static void ebook_finish_page(uint32_t next)
{
    ebook_history_add(s_book.page_start);
    if (s_book.scan_target && next < s_book.scan_target && next < s_book.size) {
        ebook_start_page(next);
        return;
    }
    s_book.scan_target = 0u;
    s_book.next_start = next;
    s_book.bookmark = s_book.page_start;
    s_book.progress_flags = BOOK_PROGRESS_READ;
    s_book.valid_page = 1u;
    s_book.building = 0u;
    ebook_prepare_rows();
    s_book.dirty = 1u;
}

static void ebook_prepare_rows(void)
{
#if WEGUI_FONT_CHINESE_EN == 2
    {
        const char *texts[EBOOK_ROWS];
        int rc;
        for (uint8_t i = 0u; i < EBOOK_ROWS; i++) texts[i] = s_book.rows[i];
        rc = fb_text_prepare_list(texts, EBOOK_ROWS);
        s_book.font_error = rc != ERR_OK;
        if (rc != ERR_OK) LOG_W("page font unavailable: %d", rc);
    }
#endif
}

/* 每轮最多解析 128 个字符；超长控制字符段和远距离回翻均让出 UI 调度。 */
static void ebook_layout_step(void)
{
    for (uint16_t steps = 0u; steps < 128u; steps++) {
        uint32_t begin = s_book.position, code;
        uint8_t bytes[3], count, width;
        uint32_t len;
        int rc = ebook_character(&code);
        if (rc == ERR_EMPTY) { ebook_finish_page(s_book.position); return; }
        if (rc != ERR_OK) {
            if (rc == ERR_FRAME && s_book.encoding_request == BOOK_AUTO &&
                s_book.encoding == BOOK_UTF8 && s_book.data_start == 0u) {
                s_book.encoding = BOOK_GBK;
                s_book.index_ready = 0u;
                s_book.history_count = 0u;
                ebook_start_page(s_book.page_start);
                return;
            }
            ebook_fail(rc); return;
        }
        if (code == '\n') {
            s_book.row++; s_book.x = 0u;
            if (s_book.row == EBOOK_ROWS) { ebook_finish_page(s_book.position); return; }
            continue;
        }
        if (code == '\t') code = ' ';
        if (code < 0x20u || code == 0x7Fu || code == 0xFEFFu) continue;
        width = code < 0x80u ? 6u : 13u;
        /* 最后一个汉字的尾随间距可以落在屏幕外，字模必须完整可见。 */
        if ((uint16_t)s_book.x + width - (code >= 0x80u ? 1u : 0u) > SCREEN_WIDTH) {
            s_book.row++; s_book.x = 0u;
            if (s_book.row == EBOOK_ROWS) {
                ebook_seek(begin);
                ebook_finish_page(begin);
                return;
            }
        }
        if (code < 0x80u) { bytes[0] = (uint8_t)code; count = 1u; }
        else if (code < 0x800u) {
            bytes[0] = (uint8_t)(0xC0u | (code >> 6));
            bytes[1] = (uint8_t)(0x80u | (code & 0x3Fu)); count = 2u;
        } else {
            bytes[0] = (uint8_t)(0xE0u | (code >> 12));
            bytes[1] = (uint8_t)(0x80u | ((code >> 6) & 0x3Fu));
            bytes[2] = (uint8_t)(0x80u | (code & 0x3Fu)); count = 3u;
        }
        len = (uint32_t)strlen(s_book.rows[s_book.row]);
        if (len + count >= EBOOK_ROW_BYTES) { ebook_fail(ERR_RANGE); return; }
        memcpy(s_book.rows[s_book.row] + len, bytes, count);
        s_book.x = (uint8_t)(s_book.x + width);
    }
}

static void ebook_scratch(void)
{
    s_book.read_len = s_book.read_pos = 0u;
}

static int ebook_make_dirs(uint8_t index)
{
    int rc = fs_svc_mkdir(APP_SD_SYSTEM_DIR, s_book.generation);
    if (rc == ERR_OK) rc = fs_svc_mkdir(EBOOK_DIR, s_book.generation);
    if (rc == ERR_OK && index) rc = fs_svc_mkdir(EBOOK_INDEX_DIR, s_book.generation);
    return rc;
}

static uint8_t ebook_same_path(const char *a, const char *b)
{
    while (*a && *b) {
        uint8_t x = (uint8_t)*a++, y = (uint8_t)*b++;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y) return 0u;
    }
    return *a == *b;
}

static void ebook_recent_path(char *path, uint8_t file)
{
    snprintf(path, 64u, EBOOK_DIR "/RECENT%u.DAT", (unsigned)file);
}

static int ebook_recent_read(uint8_t slot, uint8_t file)
{
    char path[64];
    uint32_t actual;
    int rc;
    ebook_recent_path(path, file);
    ebook_scratch();
    rc = fs_svc_read_at(path, s_book.generation, slot * EBOOK_RECENT_BYTES,
                        s_book.buffer, EBOOK_RECENT_BYTES, &actual);
    if (rc != ERR_OK) return rc;
    if (actual != EBOOK_RECENT_BYTES || memcmp(s_book.buffer, "PBR1", 4u) ||
        !memchr(s_book.buffer + 8u, 0, FB_PATH_LEN) ||
        s_book.buffer[8] == 0u ||
        ebook_u32(s_book.buffer + 136u) != ebook_crc(s_book.buffer, 136u)) return ERR_FS_CORRUPT;
    return ERR_OK;
}

/* 装载时临时借用翻页历史存序号；浏览列表与阅读页面在 UI 任务中互斥。 */
static int ebook_recent_load(void)
{
    uint32_t generation;
    int rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);
    if (rc != ERR_OK) return rc;
    if (s_book.recent_loaded && s_book.recent_generation == generation) return ERR_OK;
    s_book.generation = generation;
    s_book.recent_count = 0u;
    s_book.recent_files = s_book.recent_sequence = 0u;
    s_book.history_count = 0u;
    for (uint8_t slot = 0u; slot < EBOOK_RECENT_MAX; slot++) {
        uint8_t found = 0u, selected = 0u;
        uint32_t sequence = 0u;
        for (uint8_t file = 0u; file < 2u; file++) {
            rc = ebook_recent_read(slot, file);
            if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT || rc == ERR_FS_CORRUPT) continue;
            if (rc != ERR_OK) return rc;
            if (!found || (int32_t)(ebook_u32(s_book.buffer + 4u) - sequence) > 0) {
                sequence = ebook_u32(s_book.buffer + 4u); selected = file; found = 1u;
            }
        }
        if (found) {
            uint8_t at = s_book.recent_count;
            while (at && (int32_t)(sequence - s_book.history[s_book.recent_order[at - 1u]]) > 0) {
                s_book.recent_order[at] = s_book.recent_order[at - 1u]; at--;
            }
            s_book.recent_order[at] = slot;
            s_book.history[slot] = sequence;
            s_book.recent_files |= (uint32_t)selected << slot;
            if (!s_book.recent_count || (int32_t)(sequence - s_book.recent_sequence) > 0)
                s_book.recent_sequence = sequence;
            s_book.recent_count++;
        }
    }
    s_book.recent_generation = generation;
    s_book.recent_loaded = 1u;
    return ERR_OK;
}

/* 每本书有两个固定校验槽；一次打开只更新一条，不重写整个最近列表。 */
static int ebook_recent_promote(void)
{
    char path[64];
    uint32_t size, offset;
    uint8_t at, slot = 0u, file;
    int rc;
    for (at = 0u; at < s_book.recent_count; at++) {
        slot = s_book.recent_order[at];
        rc = ebook_recent_read(slot, (uint8_t)((s_book.recent_files >> slot) & 1u));
        if (rc != ERR_OK) return rc;
        if (ebook_same_path((char *)s_book.buffer + 8u, s_book.path)) break;
    }
    if (at == s_book.recent_count) {
        if (s_book.recent_count == EBOOK_RECENT_MAX) slot = s_book.recent_order[at - 1u];
        else {
            for (slot = 0u; slot < EBOOK_RECENT_MAX; slot++) {
                uint8_t i;
                for (i = 0u; i < s_book.recent_count && s_book.recent_order[i] != slot; i++) {}
                if (i == s_book.recent_count) break;
            }
        }
    }
    file = (uint8_t)(1u - ((s_book.recent_files >> slot) & 1u));
    rc = ebook_make_dirs(0u);
    if (rc != ERR_OK) return rc;
    ebook_recent_path(path, file);
    rc = fs_svc_stat(path, &size);
    if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) size = 0u;
    else if (rc != ERR_OK) return rc;
    offset = slot * EBOOK_RECENT_BYTES;
    /* 文件缺失或截断时补齐前面的空槽，正常更新只需一次 140B 写入。 */
    ebook_scratch();
    while (size < offset) {
        uint32_t count = offset - size;
        if (count > sizeof(s_book.buffer)) count = sizeof(s_book.buffer);
        memset(s_book.buffer, 0, count);
        rc = fs_svc_write_at(path, s_book.generation, size, s_book.buffer, count, 0u);
        if (rc != ERR_OK) return rc;
        size += count;
    }
    memset(s_book.buffer, 0, EBOOK_RECENT_BYTES);
    memcpy(s_book.buffer, "PBR1", 4u);
    ebook_put_u32(s_book.buffer + 4u, s_book.recent_sequence + 1u);
    memcpy(s_book.buffer + 8u, s_book.path, FB_PATH_LEN);
    ebook_put_u32(s_book.buffer + 136u, ebook_crc(s_book.buffer, 136u));
    rc = fs_svc_write_at(path, s_book.generation, offset, s_book.buffer, EBOOK_RECENT_BYTES, 0u);
    if (rc != ERR_OK) return rc;
    s_book.recent_files = (s_book.recent_files & ~((uint32_t)1u << slot)) | ((uint32_t)file << slot);
    s_book.recent_sequence++;
    if (at == s_book.recent_count && s_book.recent_count < EBOOK_RECENT_MAX) s_book.recent_count++;
    if (at >= s_book.recent_count) at = s_book.recent_count - 1u;
    memmove(s_book.recent_order + 1u, s_book.recent_order, at);
    s_book.recent_order[0] = slot;
    return ERR_OK;
}

static int ebook_recent_count(uint16_t *count)
{
    int rc = ebook_recent_load();
    *count = rc == ERR_OK ? s_book.recent_count : 0u;
    return rc;
}

static int ebook_recent_get(uint16_t index, char *path, uint32_t size)
{
    uint8_t slot;
    int rc;
    if (!index || index > s_book.recent_count) return ERR_RANGE;
    slot = s_book.recent_order[index - 1u];
    rc = ebook_recent_read(slot, (uint8_t)((s_book.recent_files >> slot) & 1u));
    if (rc != ERR_OK) return rc;
    if (strlen((char *)s_book.buffer + 8u) >= size) return ERR_RANGE;
    strcpy(path, (char *)s_book.buffer + 8u);
    return ERR_OK;
}

static const fb_list_source_t s_recent_source = { ebook_recent_count, ebook_recent_get };

static void ebook_index_path(char *path, uint8_t chapters)
{
    snprintf(path, 64u, EBOOK_INDEX_DIR "/%08lX.%s", (unsigned long)s_book.path_crc,
             chapters ? "TOC" : "PGI");
}

/* 路径哈希只定位文件；头部还校验完整路径、源文件指纹、时间、编码和排版版本。 */
static int ebook_index_header_read(uint8_t chapters, uint32_t *count)
{
    char path[64];
    uint32_t actual, size, entries;
    uint8_t *p = s_book.buffer;
    int rc;
    ebook_index_path(path, chapters);
    ebook_scratch();
    rc = fs_svc_read_at(path, s_book.generation, 0u, p, EBOOK_INDEX_HEADER, &actual);
    if (rc != ERR_OK) return rc;
    if (actual != EBOOK_INDEX_HEADER || memcmp(p, chapters ? "PBTOC01" : "PBPGI01", 8u) ||
        ebook_u32(p + 8u) != s_book.size || ebook_u32(p + 12u) != s_book.head_crc ||
        ebook_u32(p + 16u) != s_book.tail_crc || ebook_u32(p + 20u) != s_book.stamp ||
        ebook_u32(p + 24u) != s_book.encoding || memcmp(p + 28u, s_book.path, FB_PATH_LEN) ||
        ebook_u32(p + 160u) != s_book.data_start ||
        ebook_u32(p + 164u) != ebook_crc(p, 164u)) return ERR_FS_CORRUPT;
    entries = ebook_u32(p + 156u);
    if (entries > (UINT32_MAX - EBOOK_INDEX_HEADER) / EBOOK_INDEX_RECORD) return ERR_FS_CORRUPT;
    rc = fs_svc_stat(path, &size);
    if (rc != ERR_OK) return rc;
    if (size != EBOOK_INDEX_HEADER + entries * EBOOK_INDEX_RECORD) return ERR_FS_CORRUPT;
    *count = entries;
    return ERR_OK;
}

static void ebook_index_load(void)
{
    s_book.index_ready = 0u;
    s_book.page_index_count = s_book.chapter_count = 0u;
    if (ebook_index_header_read(0u, &s_book.page_index_count) != ERR_OK || !s_book.page_index_count) return;
    if (ebook_index_header_read(1u, &s_book.chapter_count) != ERR_OK) return;
    s_book.index_ready = 1u;
}

static int ebook_index_header_write(uint8_t chapters)
{
    char path[64];
    uint8_t *p = s_book.buffer;
    ebook_scratch();
    memset(p, 0, EBOOK_INDEX_HEADER);
    memcpy(p, chapters ? "PBTOC01" : "PBPGI01", 8u);
    ebook_put_u32(p + 8u, s_book.size);
    ebook_put_u32(p + 12u, s_book.head_crc);
    ebook_put_u32(p + 16u, s_book.tail_crc);
    ebook_put_u32(p + 20u, s_book.stamp);
    ebook_put_u32(p + 24u, s_book.encoding);
    memcpy(p + 28u, s_book.path, FB_PATH_LEN);
    ebook_put_u32(p + 156u, chapters ? s_book.chapter_count : s_book.page_index_count);
    ebook_put_u32(p + 160u, s_book.data_start);
    ebook_put_u32(p + 164u, ebook_crc(p, 164u));
    ebook_index_path(path, chapters);
    return fs_svc_write_at(path, s_book.generation, 0u, p, EBOOK_INDEX_HEADER, 0u);
}

static int ebook_index_append(uint8_t chapters, uint32_t position, uint32_t value)
{
    char path[64];
    uint8_t record[EBOOK_INDEX_RECORD];
    uint32_t *count = chapters ? &s_book.chapter_count : &s_book.page_index_count;
    int rc;
    if (*count >= (UINT32_MAX - EBOOK_INDEX_HEADER) / EBOOK_INDEX_RECORD) return ERR_FULL;
    ebook_put_u32(record, position); ebook_put_u32(record + 4u, value);
    ebook_put_u32(record + 8u, ebook_crc(record, 8u));
    ebook_index_path(path, chapters);
    rc = fs_svc_write_at(path, s_book.generation, EBOOK_INDEX_HEADER + *count * EBOOK_INDEX_RECORD,
                         record, sizeof(record), 0u);
    if (rc == ERR_OK) (*count)++;
    return rc;
}

static int ebook_index_get(uint8_t chapters, uint32_t index, uint32_t *position, uint32_t *value)
{
    char path[64];
    uint8_t record[EBOOK_INDEX_RECORD];
    uint32_t actual, count = chapters ? s_book.chapter_count : s_book.page_index_count;
    int rc;
    if (index >= count) return ERR_RANGE;
    ebook_index_path(path, chapters);
    rc = fs_svc_read_at(path, s_book.generation, EBOOK_INDEX_HEADER + index * EBOOK_INDEX_RECORD,
                        record, sizeof(record), &actual);
    if (rc != ERR_OK) return rc;
    if (actual != sizeof(record) || ebook_u32(record + 8u) != ebook_crc(record, 8u)) return ERR_FS_CORRUPT;
    *position = ebook_u32(record); *value = ebook_u32(record + 4u);
    if (*position < s_book.data_start || (*position >= s_book.size && *position != s_book.data_start) ||
        (chapters && (*value < s_book.data_start || *value > *position))) return ERR_FS_CORRUPT;
    return ERR_OK;
}

static int ebook_index_anchor(uint32_t target, uint8_t previous, uint32_t *anchor)
{
    uint32_t left = 0u, right = s_book.page_index_count, position, number;
    *anchor = s_book.data_start;
    while (left < right) {
        uint32_t middle = left + (right - left) / 2u;
        int rc = ebook_index_get(0u, middle, &position, &number);
        if (rc != ERR_OK) { s_book.index_ready = 0u; return rc; }
        if (position < target || (!previous && position == target)) {
            *anchor = position; left = middle + 1u;
        } else right = middle;
    }
    return ERR_OK;
}

static uint8_t ebook_chapter_number(uint16_t code)
{
    static const uint16_t numbers[] = {
        0x3007u, 0x96F6u, 0x4E00u, 0x4E8Cu, 0x4E09u, 0x56DBu, 0x4E94u,
        0x516Du, 0x4E03u, 0x516Bu, 0x4E5Du, 0x5341u, 0x767Eu, 0x5343u, 0x4E07u, 0x4E24u
    };
    if ((code >= '0' && code <= '9') || (code >= 0xFF10u && code <= 0xFF19u)) return 1u;
    for (uint8_t i = 0u; i < sizeof(numbers) / sizeof(numbers[0]); i++)
        if (code == numbers[i]) return 1u;
    return 0u;
}

static uint8_t ebook_is_chapter(void)
{
    static const char *const special[] = { "序章", "序言", "前言", "楔子", "引子", "尾声", "后记", "番外", "终章" };
    const char *p = s_book.scan_line;
    if (s_book.scan_line_chars < 2u || s_book.scan_line_chars > 48u) return 0u;
    if (strncmp(p, "第", 3u) == 0) {
        uint8_t numbers = 0u;
        p += 3u;
        while (*p) {
            uint16_t code = lcd_utf8_decode(&p);
            if (code == 0x7AE0u || code == 0x56DEu || code == 0x8282u || code == 0x5377u) return numbers != 0u;
            if (code == ' ' || code == 0x3000u) continue;
            if (!ebook_chapter_number(code)) return 0u;
            numbers++;
        }
    }
    for (uint8_t i = 0u; i < sizeof(special) / sizeof(special[0]); i++)
        if (strncmp(s_book.scan_line, special[i], strlen(special[i])) == 0) return 1u;
    p = s_book.scan_line;
    {
        const char *word = "chapter";
        while (*word) {
            uint8_t code = (uint8_t)*p++;
            if (code >= 'A' && code <= 'Z') code += 'a' - 'A';
            if (code != (uint8_t)*word++) return 0u;
        }
        return *p == ' ' || (*p >= '0' && *p <= '9');
    }
}

static int ebook_scan_line_finish(void)
{
    int rc = ERR_OK;
    if (s_book.scan_line_start != UINT32_MAX && ebook_is_chapter())
        rc = ebook_index_append(1u, s_book.scan_line_start, s_book.scan_line_page);
    s_book.scan_line_start = UINT32_MAX;
    s_book.scan_line_chars = s_book.scan_line_len = 0u;
    s_book.scan_line[0] = '\0';
    return rc;
}

static int ebook_scan_page(uint32_t position)
{
    s_book.scan_row = s_book.scan_x = 0u;
    s_book.scan_page = position;
    s_book.scan_page_number++;
    if (position < s_book.size && s_book.scan_page_number % EBOOK_INDEX_PAGES == 0u)
        return ebook_index_append(0u, position, s_book.scan_page_number);
    return ERR_OK;
}

static int ebook_index_start(uint8_t purpose)
{
    char path[64];
    int rc = ebook_make_dirs(1u);
    if (rc != ERR_OK) return rc;
    ebook_scratch();
    memset(s_book.buffer, 0, EBOOK_INDEX_HEADER);
    for (uint8_t file = 0u; file < 2u; file++) {
        ebook_index_path(path, file);
        rc = fs_svc_write_at(path, s_book.generation, 0u, s_book.buffer, EBOOK_INDEX_HEADER, 1u);
        if (rc != ERR_OK) return rc;
    }
    s_book.page_index_count = s_book.chapter_count = 0u;
    s_book.scan_position = s_book.scan_page = s_book.data_start;
    s_book.scan_page_number = 0u;
    s_book.scan_row = s_book.scan_x = s_book.scan_line_len = 0u;
    s_book.scan_line_chars = 0u;
    s_book.scan_line_start = UINT32_MAX;
    s_book.scan_line[0] = '\0';
    rc = ebook_index_append(0u, s_book.data_start, 0u);
    if (rc != ERR_OK) return rc;
    s_book.index_ready = 0u;
    s_book.index_purpose = purpose;
    s_book.view = BOOK_INDEXING;
    s_book.dirty = 1u;
    return ERR_OK;
}

static uint8_t ebook_index_return_view(void)
{
    if (s_book.index_purpose == BOOK_GO_PREVIOUS) return BOOK_READ;
    if (s_book.index_purpose == BOOK_GO_PERCENT) return BOOK_PERCENT;
    return BOOK_MENU;
}

/* 独立保存扫描游标，借用正文读缓存；每轮最多 128 字符，不准备扫描页的字模。 */
static void ebook_index_step(void)
{
    uint32_t reader_position = s_book.position;
    int rc = ERR_OK;
    uint8_t finished = 0u;
    ebook_seek(s_book.scan_position);
    for (uint16_t step = 0u; step < 128u; step++) {
        uint32_t begin = s_book.position, code;
        rc = ebook_character(&code);
        if (rc == ERR_EMPTY) { rc = ebook_scan_line_finish(); finished = 1u; break; }
        if (rc != ERR_OK) break;
        if (code == '\n') {
            rc = ebook_scan_line_finish();
            if (rc != ERR_OK) break;
            s_book.scan_row++; s_book.scan_x = 0u;
            if (s_book.scan_row == EBOOK_ROWS) rc = ebook_scan_page(s_book.position);
        } else {
            char bytes[3];
            uint8_t length, width;
            if (code == '\t') code = ' ';
            if (code < 0x20u || code == 0x7Fu || code == 0xFEFFu) continue;
            if (s_book.scan_line_start == UINT32_MAX) {
                s_book.scan_line_start = begin; s_book.scan_line_page = s_book.scan_page;
            }
            if (s_book.scan_line_chars < UINT16_MAX) s_book.scan_line_chars++;
            length = ebook_encode(code, bytes);
            if ((code != ' ' && code != 0x3000u) || s_book.scan_line_len) {
                if ((uint32_t)s_book.scan_line_len + length < sizeof(s_book.scan_line)) {
                    memcpy(s_book.scan_line + s_book.scan_line_len, bytes, length);
                    s_book.scan_line_len += length;
                    s_book.scan_line[s_book.scan_line_len] = '\0';
                }
            }
            width = code < 0x80u ? 6u : 13u;
            if ((uint16_t)s_book.scan_x + width - (code >= 0x80u ? 1u : 0u) > SCREEN_WIDTH) {
                s_book.scan_row++; s_book.scan_x = 0u;
                if (s_book.scan_row == EBOOK_ROWS) rc = ebook_scan_page(begin);
            }
            s_book.scan_x = (uint8_t)(s_book.scan_x + width);
        }
        if (rc != ERR_OK) break;
    }
    s_book.scan_position = s_book.position;
    ebook_seek(reader_position);
    s_book.dirty = 1u;
    if (rc == ERR_FRAME && s_book.encoding_request == BOOK_AUTO &&
        s_book.encoding == BOOK_UTF8 && s_book.data_start == 0u) {
        s_book.encoding = BOOK_GBK;
        rc = ebook_index_start(s_book.index_purpose);
        if (rc == ERR_OK) return;
    }
    if (rc == ERR_OK && finished) {
        /* TOC 先提交，最后提交 PGI；中途断电不会接纳未完成的索引。 */
        rc = ebook_index_header_write(1u);
        if (rc == ERR_OK) rc = ebook_index_header_write(0u);
        if (rc == ERR_OK) {
            s_book.index_ready = 1u;
            s_book.view = ebook_index_return_view();
            ebook_navigate(s_book.index_purpose);
            return;
        }
    }
    if (rc != ERR_OK) {
        LOG_W("index build failed: %d", rc);
        s_book.index_ready = 0u;
        s_book.view = ebook_index_return_view();
        ebook_tip("索引建立失败", "Index failed");
    }
}

/* 仍以四行为一组，最后一组保留前面的条目以填满列表。 */
static uint32_t ebook_list_top(uint32_t selected, uint32_t count)
{
    uint32_t top = (selected / EBOOK_ROWS) * EBOOK_ROWS;
    uint32_t last_top = count > EBOOK_ROWS ? count - EBOOK_ROWS : 0u;
    return top < last_top ? top : last_top;
}

static int ebook_chapters_prepare(void)
{
    uint32_t reader_position = s_book.position;
    uint32_t top = ebook_list_top(s_book.chapter_selected, s_book.chapter_count);
    int rc = ERR_OK;
    memset(s_book.rows, 0, sizeof(s_book.rows));
    for (uint8_t row = 0u; row < EBOOK_ROWS && top + row < s_book.chapter_count; row++) {
        uint32_t position, page, code;
        uint8_t length = 0u, x = 0u;
        rc = ebook_index_get(1u, top + row, &position, &page);
        if (rc != ERR_OK) break;
        ebook_seek(position);
        while ((rc = ebook_character(&code)) == ERR_OK && code != '\n') {
            char bytes[3];
            uint8_t count, width;
            if (code < 0x20u || code == 0xFEFFu || ((!length) && (code == ' ' || code == 0x3000u))) continue;
            count = ebook_encode(code, bytes); width = code < 0x80u ? 6u : 13u;
            if ((uint32_t)length + count >= EBOOK_ROW_BYTES || (uint16_t)x + width > SCREEN_WIDTH - 4u) break;
            memcpy(s_book.rows[row] + length, bytes, count); length += count; x += width;
        }
        if (rc == ERR_EMPTY) rc = ERR_OK;
        if (rc != ERR_OK) break;
    }
    ebook_seek(reader_position);
    if (rc == ERR_OK) { ebook_prepare_rows(); s_book.dirty = 1u; }
    else s_book.index_ready = 0u;
    return rc;
}

static void ebook_navigate(uint8_t purpose)
{
    uint32_t target, anchor;
    int rc;
    if (!s_book.index_ready) {
        rc = ebook_index_start(purpose);
        if (rc != ERR_OK) {
            LOG_W("index unavailable: %d", rc);
            ebook_tip("索引不可用", "Index unavailable");
        }
        return;
    }
    if (purpose == BOOK_GO_CHAPTERS) {
        if (!s_book.chapter_count) { ebook_tip("未找到章节", "No chapters found"); return; }
        s_book.chapter_selected = 0u;
        if (ebook_chapters_prepare() == ERR_OK) s_book.view = BOOK_CHAPTERS;
        else ebook_tip("目录读取失败", "Cannot read TOC");
        return;
    }
    if (purpose == BOOK_GO_PREVIOUS) target = s_book.page_start;
    else {
        target = s_book.data_start + (uint32_t)(((uint64_t)(s_book.size - s_book.data_start) *
                                                 (uint16_t)s_book.jump_percent) / 100u);
        if (target >= s_book.size && target > s_book.data_start) target = s_book.size - 1u;
    }
    rc = ebook_index_anchor(target, purpose == BOOK_GO_PREVIOUS, &anchor);
    if (rc != ERR_OK) { ebook_tip("索引损坏，请重试", "Index damaged"); return; }
    s_book.view = BOOK_READ;
    s_book.history_count = 0u;
    s_book.scan_target = purpose == BOOK_GO_PREVIOUS ? target : target + 1u;
    ebook_start_page(anchor);
}

static void ebook_file_selected(const char *path)
{
    const char *ext = fs_svc_file_get_type(path);
    if (!ext || !((ext[0] == 't' || ext[0] == 'T') &&
                  (ext[1] == 'x' || ext[1] == 'X') &&
                  (ext[2] == 't' || ext[2] == 'T') && ext[3] == '\0')) {
        ebook_tip("请选择TXT文件", "Select a TXT file");
        return;
    }
    if (strlen(path) >= sizeof(s_book.path)) return;
    if (s_book.browser_recent) {
        uint32_t size;
        if (fs_svc_stat(path, &size) != ERR_OK) { ebook_tip("文件不存在", "File not found"); return; }
    }
    memset(s_book.path, 0, sizeof(s_book.path));
    strcpy(s_book.path, path);
    s_book.from_recent = s_book.browser_recent;
    s_book.open_pending = 1u;
}

/* 浏览生命周期与音乐浏览共用槽位，页面切换后按各自回调重新绑定。 */
void app_ebook_ui_browser_begin(void)
{
    uint8_t recent = wegui.menu == &m_ebook_recent;
    if (recent != s_book.browser_recent || recent) s_book.resume_browser = 0u;
    s_book.browser_recent = recent;
    s_book.browser_started = 0u;
    s_book.open_pending = 0u;
}

void app_ebook_ui_browser_loop(void)
{
    uint32_t generation;
    if (s_book.open_pending) { wegui_enter_menu(&m_ebook_read); return; }
    if (fs_svc_get_generation(APP_SD0_DRIVE, &generation) != ERR_OK) {
        s_book.resume_browser = 0u;
        (void)wegui_mlist_Back_menu();
        ebook_tip("SD卡未就绪", "SD not ready");
        return;
    }
    if (s_book.browser_started && generation != s_book.generation) {
        fb_quit(); s_book.browser_started = 0u; s_book.resume_browser = 0u;
    }
    if (!s_book.browser_started) {
        int rc = ERR_OK;
        if (generation != s_book.generation) s_book.resume_browser = 0u;
        s_book.generation = generation;
        if (s_book.resume_browser && generation == s_book.generation) fb_resume();
        else if (s_book.browser_recent) rc = fb_list_begin(&s_recent_source);
        else { fb_set_path(APP_SD0_DRIVE); fb_begin(); }
        if (rc != ERR_OK) {
            (void)wegui_mlist_Back_menu();
            ebook_tip("最近阅读不可用", "Recent list failed");
            return;
        }
        fb_set_callback(ebook_file_selected);
        s_book.resume_browser = 0u;
        s_book.browser_started = 1u;
        s_book.generation = generation;
        if (s_book.browser_recent && !s_book.recent_count) ebook_tip("暂无最近阅读", "No recent books");
    }
}

void app_ebook_ui_browser_quit(void)
{
    if (s_book.open_pending) { fb_suspend(); s_book.resume_browser = 1u; }
    else { fb_quit(); s_book.resume_browser = 0u; }
    s_book.browser_started = 0u;
}

/* 开书只读首尾指纹和小型元数据；首次需要导航时才扫描全书。 */
void app_ebook_ui_begin(void)
{
    uint32_t actual, generation;
    uint8_t bom = BOOK_AUTO, utf8;
    int rc;
    /* path、generation 和浏览器挂起状态跨页面保留。 */
    memset(s_book.rows, 0, sizeof(s_book.rows));
    s_book.error = ERR_OK;
    s_book.have_saved = s_book.valid_page = s_book.history_count = 0u;
    s_book.font_error = s_book.building = 0u;
    s_book.scan_target = s_book.sequence = s_book.data_start = 0u;
    s_book.progress_flags = 0u;
    s_book.open_pending = 0u;
    s_book.view = BOOK_MENU;
    s_book.action = BOOK_MENU_CONTINUE;
    s_book.encoding_request = s_book.saved_encoding = BOOK_AUTO;
    s_book.encoding = BOOK_AUTO;
    s_book.recent_pending = 0u;
    s_book.dirty = 1u;
    rc = fs_svc_get_generation(s_book.path, &generation);
    if (rc != ERR_OK || generation != s_book.generation) { ebook_fail(ERR_NOT_READY); return; }
    rc = ebook_recent_load();
    if (rc != ERR_OK) { LOG_W("recent list read failed: %d", rc); s_book.recent_loaded = 0u; }
    rc = fs_svc_stat_stamp(s_book.path, &s_book.size, &s_book.stamp);
    if (rc == ERR_OK)
        rc = fs_svc_read_at(s_book.path, s_book.generation, 0u,
                            s_book.buffer, sizeof(s_book.buffer), &actual);
    if (rc != ERR_OK) { ebook_fail(rc); return; }
    s_book.head_crc = ebook_crc(s_book.buffer, actual);
    s_book.path_crc = ebook_crc((const uint8_t *)s_book.path, (uint32_t)strlen(s_book.path));
    utf8 = ebook_utf8_sample(s_book.buffer, actual);
    if (actual >= 2u && s_book.buffer[0] == 0xFFu && s_book.buffer[1] == 0xFEu)
        { bom = BOOK_UTF16_LE; s_book.data_start = 2u; }
    else if (actual >= 2u && s_book.buffer[0] == 0xFEu && s_book.buffer[1] == 0xFFu)
        { bom = BOOK_UTF16_BE; s_book.data_start = 2u; }
    else if (actual >= 3u && memcmp(s_book.buffer, "\xEF\xBB\xBF", 3u) == 0)
        { bom = BOOK_UTF8; s_book.data_start = 3u; }
    s_book.auto_encoding = bom != BOOK_AUTO ? bom : (utf8 ? BOOK_UTF8 : BOOK_GBK);
    rc = fs_svc_read_at(s_book.path, s_book.generation,
                        s_book.size > EBOOK_READ_BYTES ? s_book.size - EBOOK_READ_BYTES : 0u,
                        s_book.buffer, sizeof(s_book.buffer), &actual);
    if (rc != ERR_OK) { ebook_fail(rc); return; }
    s_book.tail_crc = ebook_crc(s_book.buffer, actual);
    s_book.saved_offset = s_book.data_start;
    ebook_load_progress();
    if (s_book.encoding_request != BOOK_AUTO) s_book.encoding = s_book.encoding_request;
    else if (bom != BOOK_AUTO) s_book.encoding = bom;
    else if (!s_book.have_saved) s_book.encoding = s_book.auto_encoding;
    s_book.bookmark = s_book.saved_offset;
    if (!(s_book.progress_flags & BOOK_PROGRESS_REFLOW) && s_book.encoding >= BOOK_UTF16_LE &&
        ((s_book.bookmark - s_book.data_start) & 1u)) s_book.bookmark = s_book.data_start;
    ebook_seek(s_book.bookmark);
    ebook_index_load();
    s_book.recent_pending = s_book.recent_loaded;
    s_book.save_tick = s_book.media_tick = os_svc_get_tick_ms();
}

void app_ebook_ui_loop(void)
{
    uint32_t now = os_svc_get_tick_ms(), generation;
    if (s_book.error) return;
    if (now - s_book.media_tick >= 250u) {
        s_book.media_tick = now;
        if (fs_svc_get_generation(s_book.path, &generation) != ERR_OK ||
            generation != s_book.generation) { ebook_fail(ERR_NOT_READY); return; }
    }
    if (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) return;
    if (s_book.view == BOOK_INDEXING) { ebook_index_step(); return; }
    if (s_book.building) { ebook_layout_step(); return; }
    if (s_book.recent_pending && s_book.valid_page) {
        int rc = ebook_recent_promote();
        s_book.recent_pending = 0u;
        if (rc != ERR_OK) {
            LOG_W("recent list save failed: %d", rc);
            ebook_tip("最近阅读未保存", "Recent not saved");
        }
        return;
    }
    if (s_book.view != BOOK_READ || !s_book.valid_page) return;
    if (now - s_book.save_tick >= EBOOK_SAVE_MS) {
        int rc;
        s_book.save_tick = now;
        rc = ebook_save_progress();
        if (rc != ERR_OK) {
            LOG_W("progress save failed: %d", rc);
            ebook_tip("进度保存失败", "Progress not saved");
        }
    }
}

void app_ebook_ui_quit(void)
{
    int rc;
    if (s_book.recent_pending && s_book.valid_page && !s_book.error) {
        int recent_rc = ebook_recent_promote();
        s_book.recent_pending = 0u;
        if (recent_rc != ERR_OK) LOG_W("recent list save failed: %d", recent_rc);
    }
    rc = ebook_save_progress();
    if (rc != ERR_OK && !s_book.error) {
        LOG_W("progress save failed: %d", rc);
        ebook_tip("进度保存失败", "Progress not saved");
    }
    s_book.building = 0u;
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_clear();
#endif
    lcd_clear_gram();
}

static uint32_t ebook_percent(uint32_t position)
{
    if (s_book.size <= s_book.data_start) return 100u;
    return (uint32_t)(((uint64_t)(position - s_book.data_start) * 100u) /
                      (s_book.size - s_book.data_start));
}

static void ebook_enter_read(void)
{
    uint32_t start = s_book.bookmark;

    s_book.view = BOOK_READ;
    s_book.scan_target = 0u;
    s_book.save_tick = os_svc_get_tick_ms();
    if ((s_book.progress_flags & BOOK_PROGRESS_REFLOW) && start > s_book.data_start) {
        /* 改编码后原字节位置可能落在字符中间，从新编码的分页边界重排。 */
        uint32_t anchor;
        start = s_book.data_start;
        if (s_book.index_ready && ebook_index_anchor(s_book.bookmark, 0u, &anchor) == ERR_OK)
            start = anchor;
        s_book.scan_target = s_book.bookmark + 1u;
    }
    ebook_start_page(start);
}

static void ebook_encoding_apply(void)
{
    uint8_t previous = s_book.encoding;
    int rc;

    if (s_book.encoding_request != s_book.encoding_selected || s_book.error == ERR_FRAME) {
        s_book.encoding_request = s_book.encoding_selected;
        s_book.encoding = s_book.encoding_request == BOOK_AUTO ?
                          s_book.auto_encoding : s_book.encoding_request;
    }
    if (s_book.encoding != previous || s_book.error == ERR_FRAME) {
        if (s_book.progress_flags & BOOK_PROGRESS_READ) s_book.progress_flags |= BOOK_PROGRESS_REFLOW;
        s_book.history_count = 0u;
        ebook_index_load();
    }
    s_book.error = ERR_OK;
    s_book.view = BOOK_MENU;
    s_book.dirty = 1u;
    rc = ebook_save_progress();
    if (rc != ERR_OK) {
        LOG_W("encoding save failed: %d", rc);
        ebook_tip("编码保存失败", "Encoding not saved");
    }
}

static void ebook_chapter_open(void)
{
    uint32_t position, page;
    int rc = ebook_index_get(1u, s_book.chapter_selected, &position, &page);
    if (rc != ERR_OK) {
        s_book.index_ready = 0u;
        ebook_tip("目录读取失败", "Cannot read TOC");
        return;
    }
    s_book.view = BOOK_READ;
    s_book.scan_target = 0u;
    s_book.history_count = 0u;
    ebook_start_page(page);
}

static void ebook_save_current(uint8_t notify_success)
{
    int rc = ebook_save_progress();

    s_book.save_tick = os_svc_get_tick_ms();
    if (rc == ERR_OK) {
        if (notify_success) ebook_tip("进度已保存", "Progress saved");
    } else {
        LOG_W("progress save failed: %d", rc);
        ebook_tip("进度保存失败", "Progress not saved");
    }
}

static void ebook_leave(void)
{
    wegui_enter_menu(s_book.from_recent ? &m_ebook_recent : &m_ebook_browse);
}

static void ebook_action_confirm(void)
{
    if (s_book.action == BOOK_MENU_END) {
        ebook_leave();
        return;
    }
    if (s_book.error && s_book.error != ERR_FRAME) {
        ebook_tip("文件读取失败", "Cannot read file");
    } else if (s_book.action == BOOK_MENU_ENCODING) {
        s_book.encoding_selected = s_book.encoding_request;
        s_book.view = BOOK_ENCODING;
    } else if (s_book.error) {
        ebook_tip("请先检查编码", "Check encoding");
    } else if (s_book.action == BOOK_MENU_CONTINUE) {
        ebook_enter_read();
    } else if (s_book.action == BOOK_MENU_PERCENT) {
        s_book.jump_percent = (int16_t)((s_book.valid_page && !(s_book.progress_flags & BOOK_PROGRESS_REFLOW) &&
                               s_book.next_start >= s_book.size) ? 100u : ebook_percent(s_book.bookmark));
        s_book.view = BOOK_PERCENT;
    } else ebook_navigate(BOOK_GO_CHAPTERS);
    s_book.dirty = 1u;
}

static void ebook_draw_chapter(uint8_t row, char *text, uint8_t selected)
{
    int16_t y = (int16_t)((row + 1u) * 13u);
    lcd_set_driver_mode(write_1);
    if (selected) {
        lcd_fill_box(0, y, SCREEN_WIDTH - 4, (int16_t)(y + 11));
        lcd_set_driver_mode(write_0);
    }
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_draw(3, y, text);
#else
    lcd_draw_utf8_string(3, y, text);
#endif
    lcd_set_driver_mode(write_1);
}

static void ebook_draw_view(void)
{
    static const char *const actions[2][BOOK_MENU_COUNT] = {
        { "Continue Reading", "Chapters", "Go to percent", "Encoding", "End Reading" },
        { "继续阅读", "章节目录", "百分比跳转", "文本编码", "结束阅读" },
    };
    static const char *const encodings[2][BOOK_ENCODING_COUNT] = {
        { "Auto", "UTF-8", "GBK / GB2312", "UTF-16 LE", "UTF-16 BE" },
        { "自动", "UTF-8", "GBK / GB2312", "UTF-16 LE", "UTF-16 BE" },
    };
    char text[32];
    uint8_t language = wegui.setting.language == zh_CN ? 1u : 0u;
    if (s_book.view == BOOK_PERCENT) {
        app_ui_draw_options_hint();
        app_ui_draw_centered_text(15, language ? "百分比跳转" : "Go to percent");
        snprintf(text, sizeof(text), "<%d%%>", (int)s_book.jump_percent);
        app_ui_draw_centered_text(28, text);
        lcd_draw_box(4, 43, SCREEN_WIDTH - 5, 47);
        if (s_book.jump_percent) lcd_fill_box(6, 44, (int16_t)(6 + s_book.jump_percent * 114 / 100), 46);
        app_ui_draw_centered_text(52, language ? "上+  下-" : "Up+  Down-");
    } else if (s_book.view == BOOK_INDEXING) {
        lcd_draw_utf8_string(0, 0, language ? "正在建立索引" : "Building index");
        lcd_draw_utf8_string(0, 13, language ? "首次需要扫描" : "Scanning this book");
        snprintf(text, sizeof(text), "%lu%%", (unsigned long)ebook_percent(s_book.scan_position));
        lcd_draw_utf8_string(0, 30, text);
        lcd_draw_utf8_string(0, 52, language ? "<取消" : "<Cancel");
    } else {
        uint8_t chapters = s_book.view == BOOK_CHAPTERS;
        uint8_t menu = s_book.view == BOOK_MENU;
        uint32_t selected = chapters ? s_book.chapter_selected :
                            (menu ? s_book.action : s_book.encoding_selected);
        uint32_t count = chapters ? s_book.chapter_count :
                         (menu ? BOOK_MENU_COUNT : BOOK_ENCODING_COUNT);
        uint32_t top = ebook_list_top(selected, count);

        app_ui_draw_text_row(0, language ? "<返回" : "<Back",
                             menu ? (language ? "书籍" : "Book") :
                             chapters ? (language ? "章节目录" : "Chapters") :
                                        (language ? "文本编码" : "Encoding"),
                             language ? "确定>" : "OK>");
        lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
        for (uint8_t row = 0u; row < EBOOK_ROWS && row < count - top; row++) {
            uint32_t index = top + row;
            const char *label = chapters ? s_book.rows[row] :
                                (menu ? actions[language][index] : encodings[language][index]);
            if (chapters) ebook_draw_chapter(row, (char *)label, index == selected);
            else {
                char *value = NULL;
                if (menu && index == BOOK_MENU_CONTINUE && !(s_book.progress_flags & BOOK_PROGRESS_READ)) {
                    label = language ? "开始阅读" : "Start Reading";
                } else if (menu && index == BOOK_MENU_ENCODING) {
                    static char *const short_encoding[] = {"Auto", "UTF-8", "GBK", "LE", "BE"};
                    value = language && s_book.encoding_request == BOOK_AUTO ? "自动" :
                            short_encoding[s_book.encoding_request];
                }
                app_ui_draw_option_row(row, (char *)label, value, index == selected);
            }
        }
        app_ui_draw_list_scrollbar(top, count, EBOOK_ROWS);
    }
}

uint8_t app_ebook_ui_refresh(uint8_t frames, uint16_t time_count)
{
    char text[24];
    uint32_t percent;
    (void)frames; (void)time_count;
    if (!s_book.dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    /* 弹窗变为 FREE 后再刷一帧，清除退出动画留在边缘的像素。 */
    s_book.dirty = wegui.tip.state != FREE;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (s_book.view != BOOK_READ) { ebook_draw_view(); return 1u; }
    if (s_book.error) {
        char *zh = s_book.error == ERR_FRAME ? "请切换文本编码" : "文件读取失败";
        lcd_draw_utf8_string(0, 0, wegui.setting.language == zh_CN ? zh :
                              (s_book.error == ERR_FRAME ? "Change encoding" : "Cannot read file"));
        lcd_draw_utf8_string(0, 26, wegui.setting.language == zh_CN ? "长按中键回书籍菜单" : "Hold OK: book menu");
    } else if (s_book.building) {
        lcd_draw_utf8_string(0, 13, wegui.setting.language == zh_CN ? "正在读取" : "Loading...");
        lcd_draw_utf8_string(0, 39, wegui.setting.language == zh_CN ? "长按中键回书籍菜单" : "Hold OK: book menu");
    } else {
        for (uint8_t i = 0u; i < EBOOK_ROWS; i++) {
#if WEGUI_FONT_CHINESE_EN == 2
            fb_text_draw(0, (int16_t)(i * 13u), s_book.rows[i]);
#else
            lcd_draw_utf8_string(0, (int16_t)(i * 13u), s_book.rows[i]);
#endif
        }
        percent = s_book.size > s_book.data_start ?
                  (uint32_t)(((uint64_t)(s_book.bookmark - s_book.data_start) * 100u) /
                             (s_book.size - s_book.data_start)) : 100u;
        if (s_book.next_start >= s_book.size) percent = 100u;
        snprintf(text, sizeof(text), "%lu%%  %s", (unsigned long)percent,
                 s_book.font_error ? "FONT!" : (s_book.next_start >= s_book.size ? "END" : "TXT"));
        lcd_draw_utf8_string(0, 52, text);
    }
    return 1u;
}

void app_ebook_ui_key(uint8_t key, Key_return_t event)
{
    if (s_book.view == BOOK_INDEXING) {
        if ((key != 2u || event != start_short_press) &&
            (s_book.index_purpose != BOOK_GO_PREVIOUS || key != 5u || event != start_long_press)) return;
        wegui_wait_key_release();
        s_book.view = ebook_index_return_view();
        s_book.dirty = 1u;
        if (key == 2u) return;
    }

    if (s_book.view == BOOK_MENU || s_book.view == BOOK_ENCODING ||
        s_book.view == BOOK_CHAPTERS) {
        uint8_t view = s_book.view;
        if (event == start_short_press && key == 2u) {
            wegui_wait_key_release();
            if (view == BOOK_MENU) ebook_leave();
            else s_book.view = BOOK_MENU;
            s_book.dirty = 1u;
            return;
        }
        if (event == start_short_press && key == 4u) {
            wegui_wait_key_release();
            if (view == BOOK_MENU) ebook_action_confirm();
            else if (view == BOOK_ENCODING) ebook_encoding_apply();
            else ebook_chapter_open();
            return;
        }
        if (event != start_short_press && event != long_press_trig && event != long_long_press_trig)
            return;
        if (key != 1u && key != 3u) return;
        if (view == BOOK_CHAPTERS) {
            uint32_t count = s_book.chapter_count;
            uint32_t selected = s_book.chapter_selected;
            if (key == 1u && selected) s_book.chapter_selected--;
            if (key == 3u && selected + 1u < count) s_book.chapter_selected++;
            if (ebook_list_top(selected, count) != ebook_list_top(s_book.chapter_selected, count) &&
                ebook_chapters_prepare() != ERR_OK) {
                s_book.view = BOOK_MENU;
                ebook_tip("目录读取失败", "Cannot read TOC");
            }
        } else {
            uint8_t *selected = view == BOOK_MENU ? &s_book.action : &s_book.encoding_selected;
            uint8_t count = view == BOOK_MENU ? BOOK_MENU_COUNT : BOOK_ENCODING_COUNT;
            if (key == 1u && *selected) (*selected)--;
            if (key == 3u && *selected + 1u < count) (*selected)++;
        }
        s_book.dirty = 1u;
        return;
    }

    if (s_book.view == BOOK_PERCENT) {
        if (event == start_short_press && key == 4u) {
            wegui_wait_key_release();
            ebook_navigate(BOOK_GO_PERCENT);
            return;
        }
        if (event == start_short_press && key == 2u) {
            wegui_wait_key_release();
            s_book.view = BOOK_MENU;
        } else if (event == start_short_press || event == long_press_trig || event == long_long_press_trig) {
            if (key == 3u && s_book.jump_percent > 0) s_book.jump_percent--;
            else if (key == 1u && s_book.jump_percent < 100) s_book.jump_percent++;
            else return;
        } else {
            return;
        }
        s_book.dirty = 1u;
        return;
    }

    if (key == 5u) {
        if (event == start_long_press) {
            if (s_book.valid_page && !s_book.error) ebook_save_current(0u);
            s_book.building = 0u;
            s_book.action = BOOK_MENU_CONTINUE;
            s_book.view = BOOK_MENU;
            s_book.dirty = 1u;
            wegui_wait_key_release();
        } else if (event == end_short_press && s_book.valid_page && !s_book.building && !s_book.error) {
            ebook_save_current(1u);
        }
        return;
    }
    if (event != start_short_press && event != long_press_trig && event != long_long_press_trig) return;
    if (s_book.building || s_book.error || !s_book.valid_page) return;
    if (key == 3u || key == 4u) {
        if (s_book.next_start < s_book.size) ebook_start_page(s_book.next_start);
    } else if (key == 1u || key == 2u) {
        if (s_book.history_count > 1u) {
            s_book.history_count--;
            ebook_start_page(s_book.history[s_book.history_count - 1u]);
        } else if (s_book.page_start > s_book.data_start) {
            ebook_navigate(BOOK_GO_PREVIOUS);
        }
    }
}
