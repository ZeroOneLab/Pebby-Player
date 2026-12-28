/**
 * @file    app_ui_ebook.c
 * @brief   固定缓存的 TXT 多编码阅读、历史与 SD 导航索引
 */
#include "app_ui_ebook.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_media.h"
#include "app_crc32.h"
#include "app_ui.h"
#include "app_ui_workspace.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "app_ui_storage.h"
#include "fs_svc.h"
#include "os_svc.h"
#include "time_svc.h"
#include "lcd_driver.h"
#include "lcd_wegui_ext_fb.h"
#include "lcd_wegui_menu_mlist.h"

#define LOG_TAG "app_ebook"
#include "log_svc.h"

#if EBOOK_PATH_BYTES != FB_PATH_LEN || EBOOK_PATH_BYTES != 256u
#error "Book and browser paths must match the on-disk 256-byte extended format"
#endif
#define EBOOK_SAVE_MS       30000u
#define EBOOK_DIR           APP_SD_SYSTEM_DIR "/BOOKS"
#define EBOOK_LONG_DIR      EBOOK_DIR "/LONG"
#define EBOOK_RECENT_MAX    32u
#define EBOOK_INDEX_RECORD  12u
#define EBOOK_INDEX_PAGES   32u
/* 短路径原地读写旧格式。长路径使用独立目录和扩展记录，不重排卡上已有的双槽。 */
#define EBOOK_SHORT_BYTES   128u
#define EBOOK_RECORD_BYTES(n) ((n) + 28u)
#define EBOOK_RECENT_BYTES(n) ((n) + 12u)
#define EBOOK_INDEX_HEADER(n) ((n) + 40u)
/* 索引头第 26 字节记录排版版本。旧分页和章节锚点按需重建，阅读进度仍用原字节位置。 */
#define EBOOK_LAYOUT_TAG    (1u << 16)

enum { BOOK_GO_PERCENT, BOOK_GO_CHAPTERS, BOOK_GO_PREVIOUS, BOOK_GO_INFO };
enum { BOOK_PROGRESS_READ = 1u, BOOK_PROGRESS_REFLOW = 2u };

typedef struct {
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
    uint32_t status_tick;
    uint32_t stamp;
    uint32_t tail_crc;
    uint32_t recent_generation;
    uint32_t recent_sequence;
    uint32_t recent_files;     /* 各逻辑槽最新副本所在的文件 0/1 */
    uint32_t recent_extended;  /* 各逻辑槽是否位于 LONG 目录 */
    uint32_t page_index_count;
    uint32_t chapter_count;
    uint32_t characters; /* 解码后的非空白字符数，含标点 */
    uint32_t info_started;
    uint32_t scan_position;
    uint32_t scan_page;
    uint32_t scan_page_number;
    uint32_t scan_line_start;
    uint32_t scan_line_page;
    uint8_t long_path;
    uint8_t recent_order[EBOOK_RECENT_MAX];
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
    uint8_t encoding;
    uint8_t auto_encoding;
    uint8_t encoding_request;
    uint8_t saved_encoding;
    uint8_t saved_effective;
    uint8_t progress_flags;
    uint8_t saved_flags;
    uint8_t recent_count;
    uint8_t recent_loaded;
    uint8_t recent_pending;
    uint8_t browser_recent;
    uint8_t index_ready;
    uint8_t indexing;
    uint8_t index_purpose;
    uint8_t scan_row;
    uint8_t scan_x;
    uint8_t scan_line_len;
    uint8_t count_known;
    uint8_t info_page;
    uint8_t actions;
    uint8_t focus;
    uint8_t saved_notice;
    uint8_t hour;
    uint8_t minute;
#if APP_POWER_EN
    app_power_status_t power;
#endif
} ebook_ui_t;

static ebook_ui_t s_book;
#define s_book_data (g_app_ui_workspace.book)
typedef char ebook_static_budget[(sizeof(ebook_ui_t) + sizeof(s_book_data) <= 1024u) ? 1 : -1];
typedef char ebook_io_budget[(EBOOK_INDEX_HEADER(EBOOK_PATH_BYTES) <= EBOOK_IO_BYTES &&
                              EBOOK_READ_BYTES <= EBOOK_IO_BYTES) ? 1 : -1];
static char s_index_tip[40];
int16_t g_app_ebook_percent;
char g_app_ebook_read_label[20] = "Start reading";
uint8_t g_app_ebook_encoding_selected[BOOK_ENCODING_COUNT];

static void ebook_prepare_rows(void);
static int ebook_recent_load(void);
static int ebook_recent_promote(void);
static void ebook_index_load(void);
static int ebook_index_start(uint8_t purpose);
static void ebook_index_step(void);
static void ebook_navigate(uint8_t purpose);
static void ebook_index_end(void);
static uint32_t ebook_percent(uint32_t position);

static uint32_t ebook_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void ebook_put_u32(uint8_t *p, uint32_t value)
{
    for (uint8_t i = 0u; i < 4u; i++) p[i] = (uint8_t)(value >> (i * 8u));
}

static void ebook_tip(char *zh, char *en)
{
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ? zh : en, 2000u);
}

typedef enum {
    BOOK_IO_READ,
    BOOK_IO_WRITE,
    BOOK_IO_READ_WRITE,
} ebook_io_t;

static char *ebook_error_reason(int rc, ebook_io_t io, char *fallback, size_t size)
{
    uint8_t chinese = wegui.setting.language == zh_CN;

    switch (rc) {
    case ERR_FRAME: return chinese ? "请切换文本编码" : "Change encoding";
    case ERR_NOT_FOUND:
    case ERR_FS_NOENT: return chinese ? "文件不存在" : "File not found";
    case ERR_NOT_READY: return app_storage_sd_unavailable_text(0u);
    case ERR_NO_MEM: return chinese ? "内存不足" : "Out of memory";
    case ERR_FS_FULL: return chinese ? "SD卡空间不足" : "SD card full";
    case ERR_CRC:
    case ERR_FS_CORRUPT: return chinese ? "数据损坏" : "Data damaged";
    case ERR_RANGE: return chinese ? "超出长度限制" : "Length limit";
    case ERR_PERM:
        return io == BOOK_IO_WRITE ? (chinese ? "SD卡无法写入" : "Cannot write to SD") :
                                     (chinese ? "文件无法访问" : "File access denied");
    case ERR_TIMEOUT: return chinese ? "SD卡访问超时" : "SD access timed out";
    case ERR_BUSY: return chinese ? "存储忙" : "Storage busy";
    case ERR_IO:
        if (io == BOOK_IO_READ) return chinese ? "SD卡读取异常" : "SD read error";
        if (io == BOOK_IO_WRITE) return chinese ? "SD卡写入异常" : "SD write error";
        return chinese ? "SD卡读写异常" : "SD I/O error";
    default:
        snprintf(fallback, size, chinese ? "错误码 %d" : "Error %d", rc);
        return fallback;
    }
}

static void ebook_error_tip(char *zh, char *en, int rc, ebook_io_t io)
{
    char fallback[24];
    uint8_t chinese = wegui.setting.language == zh_CN;
    char *text = app_ui_screen_message_text("%s\n%s", chinese ? zh : en,
                                           ebook_error_reason(rc, io, fallback, sizeof(fallback)));

    wegui_push_message_tip(0, text, 2000u);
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
        /* 统计时给跨块的章节行保留空间，普通翻页仍按 256 字节预读。 */
        uint32_t capacity = s_book.indexing ? sizeof(s_book_data.io.scan.input) : EBOOK_READ_BYTES;
        if (count > capacity) count = capacity;
        rc = fs_svc_read_at(s_book_data.path, s_book.generation, s_book.position,
                            s_book_data.io.buffer, count, &actual);
        if (rc != ERR_OK) return rc;
        if (actual != count) return ERR_IO;
        s_book.read_pos = 0u;
        s_book.read_len = (uint16_t)actual;
    }
    *byte = s_book_data.io.buffer[s_book.read_pos];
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

static const char *ebook_directory(uint8_t extended)
{
    return extended ? EBOOK_LONG_DIR : EBOOK_DIR;
}

static uint32_t ebook_path_bytes(uint8_t extended)
{
    return extended ? EBOOK_PATH_BYTES : EBOOK_SHORT_BYTES;
}

static void ebook_scratch(void)
{
    /* 元数据和正文共用缓存。position 保持在下一个尚未消费的字节。 */
    s_book.read_len = s_book.read_pos = 0u;
}

static int ebook_make_dirs(uint8_t index)
{
    int rc = fs_svc_mkdir(APP_SD_SYSTEM_DIR, s_book.generation);
    if (rc == ERR_OK) rc = fs_svc_mkdir(EBOOK_DIR, s_book.generation);
    if (rc == ERR_OK && s_book.long_path) rc = fs_svc_mkdir(EBOOK_LONG_DIR, s_book.generation);
    if (rc == ERR_OK && index)
        rc = fs_svc_mkdir(s_book.long_path ? EBOOK_LONG_DIR "/INDEX" : EBOOK_DIR "/INDEX", s_book.generation);
    return rc;
}

static void ebook_record_path(char *path, uint32_t size)
{
    snprintf(path, size, "%s/%08lX.DAT", ebook_directory(s_book.long_path), (unsigned long)s_book.path_crc);
}

/* 路径哈希只用于定位。两个版本的路径字段均保留结尾的零，校验覆盖整个字段。 */
static uint8_t ebook_record_valid(uint32_t path_bytes)
{
    const uint8_t *p = s_book_data.io.buffer;
    uint32_t offset = ebook_u32(p + 20u);
    uint32_t crc_at = EBOOK_RECORD_BYTES(path_bytes) - 4u;
    uint8_t format = (!s_book.long_path && memcmp(p, "PBTXT01", 8u) == 0) ||
        (memcmp(p, s_book.long_path ? "PBTX3" : "PBTX2", 5u) == 0 && p[5] <= BOOK_UTF16_BE &&
         p[6] >= BOOK_UTF8 && p[6] <= BOOK_UTF16_BE &&
         (p[7] == 0u || p[7] == BOOK_PROGRESS_READ ||
          p[7] == (BOOK_PROGRESS_READ | BOOK_PROGRESS_REFLOW)));
    return format &&
           ebook_u32(p + 12u) == s_book.size &&
           ebook_u32(p + 16u) == s_book.head_crc &&
           offset >= s_book.data_start &&
           (offset < s_book.size || offset == s_book.data_start) &&
           memcmp(p + 24u, s_book_data.path, path_bytes) == 0 &&
           ebook_u32(p + crc_at) == app_crc32(p, crc_at);
}

static void ebook_load_progress(void)
{
    char path[64];
    uint8_t *p = s_book_data.io.buffer;
    uint32_t path_bytes = ebook_path_bytes(s_book.long_path);
    uint32_t bytes = EBOOK_RECORD_BYTES(path_bytes);
    uint32_t actual, sequence;
    int rc;
    ebook_record_path(path, sizeof(path));
    for (uint8_t slot = 0u; slot < 2u; slot++) {
        uint8_t current_format;
        rc = fs_svc_read_at(path, s_book.generation, slot * bytes, p, bytes, &actual);
        if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) break;
        if (rc != ERR_OK) { LOG_W("progress read failed: %d", rc); break; }
        if (actual != bytes || !ebook_record_valid(path_bytes)) continue;
        sequence = ebook_u32(p + 8u);
        if (s_book.have_saved && (int32_t)(sequence - s_book.sequence) <= 0) continue;
        s_book.have_saved = 1u;
        s_book.save_slot = slot;
        s_book.sequence = sequence;
        s_book.saved_offset = ebook_u32(p + 20u);
        current_format = memcmp(p, "PBTXT01", 8u) != 0;
        s_book.encoding_request = current_format ? p[5] : BOOK_AUTO;
        s_book.encoding = current_format ? p[6] : BOOK_UTF8;
        s_book.progress_flags = current_format ? p[7] : BOOK_PROGRESS_READ;
        s_book.saved_encoding = s_book.encoding_request;
        s_book.saved_effective = s_book.encoding;
        s_book.saved_flags = s_book.progress_flags;
    }
    s_book.read_len = s_book.read_pos = 0u;
}

static int ebook_save_progress(void)
{
    char path[64];
    uint8_t *p = s_book_data.io.buffer;
    uint32_t path_bytes = ebook_path_bytes(s_book.long_path);
    uint32_t bytes = EBOOK_RECORD_BYTES(path_bytes);
    uint8_t slot = s_book.have_saved ? (uint8_t)(1u - s_book.save_slot) : 0u;
    int rc;
    if (s_book.error) return s_book.error;
    if (!s_book.have_saved && !s_book.progress_flags && s_book.encoding_request == BOOK_AUTO)
        return ERR_OK;
    if (s_book.have_saved && s_book.saved_offset == s_book.bookmark &&
        s_book.saved_encoding == s_book.encoding_request &&
        s_book.saved_effective == s_book.encoding && s_book.saved_flags == s_book.progress_flags)
        return ERR_OK;
    rc = ebook_make_dirs(0u);
    if (rc != ERR_OK) return rc;
    ebook_scratch();
    memcpy(p, s_book.long_path ? "PBTX3" : "PBTX2", 5u);
    p[5] = s_book.encoding_request;
    p[6] = s_book.encoding;
    p[7] = s_book.progress_flags;
    ebook_put_u32(p + 8u, s_book.sequence + 1u);
    ebook_put_u32(p + 12u, s_book.size);
    ebook_put_u32(p + 16u, s_book.head_crc);
    ebook_put_u32(p + 20u, s_book.bookmark);
    memcpy(p + 24u, s_book_data.path, path_bytes);
    ebook_put_u32(p + bytes - 4u, app_crc32(p, bytes - 4u));
    ebook_record_path(path, sizeof(path));
    rc = fs_svc_write_at(path, s_book.generation, slot * bytes, p, bytes, 0u);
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
    s_book.saved_notice = 0u;
    ebook_seek(offset);
    s_book.page_start = offset;
    s_book.row = s_book.x = 0u;
    memset(s_book_data.rows, 0, sizeof(s_book_data.rows));
    s_book.building = 1u;
    s_book.dirty = 1u;
}

static void ebook_history_add(uint32_t offset)
{
    if (s_book.history_count && s_book_data.history[s_book.history_count - 1u] == offset) return;
    if (s_book.history_count == EBOOK_HISTORY) {
        memmove(s_book_data.history, s_book_data.history + 1u, (EBOOK_HISTORY - 1u) * sizeof(uint32_t));
        s_book.history_count--;
    }
    s_book_data.history[s_book.history_count++] = offset;
}

static void ebook_fail(int rc)
{
    ebook_index_end();
    s_book.info_page = s_book.actions = 0u;
    s_book.error = rc;
    if (wegui.menu != &m_ebook_read)
        ebook_error_tip("正文读取失败", "Text read failed", rc, BOOK_IO_READ);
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
        for (uint8_t i = 0u; i < EBOOK_ROWS; i++) texts[i] = s_book_data.rows[i];
        rc = fb_text_prepare_list(texts, EBOOK_ROWS);
        s_book.font_error = rc != ERR_OK;
        if (rc != ERR_OK) LOG_W("page font unavailable: %d", rc);
    }
#endif
}

/* 正文与后台索引使用同一换行规则。十个 12 点汉字含九个字距共 129 点，
 * 满行时允许绘制阶段收紧一处字距，保留全部字模。 */
static uint8_t ebook_advance(uint8_t *x, uint32_t code)
{
    uint8_t wide = code >= 0x80u;
    uint8_t width = wide ? 13u : 6u;
    uint8_t wrap = (uint16_t)*x + width - wide > SCREEN_WIDTH + 1u;
    *x = wrap ? width : (uint8_t)(*x + width);
    return wrap;
}

/* 每轮最多解析 128 个字符；超长控制字符段和远距离回翻均让出 UI 调度。 */
static void ebook_layout_step(void)
{
    for (uint16_t steps = 0u; steps < 128u; steps++) {
        uint32_t begin = s_book.position, code;
        char bytes[3];
        uint8_t count;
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
        if (ebook_advance(&s_book.x, code)) {
            s_book.row++;
            if (s_book.row == EBOOK_ROWS) {
                ebook_seek(begin);
                ebook_finish_page(begin);
                return;
            }
        }
        count = ebook_encode(code, bytes);
        len = (uint32_t)strlen(s_book_data.rows[s_book.row]);
        if (len + count >= EBOOK_ROW_BYTES) { ebook_fail(ERR_RANGE); return; }
        memcpy(s_book_data.rows[s_book.row] + len, bytes, count);
    }
}

/* 最近阅读仍共用 32 个逻辑槽。source 的低位选择双副本，高位选择短/长路径目录。 */
#define RECENT_COPY 1u
#define RECENT_LONG 2u
#define RECENT_SOURCES 4u

static uint8_t ebook_recent_source(uint8_t slot)
{
    uint32_t mask = 1u << slot;
    return (s_book.recent_files & mask ? RECENT_COPY : 0u) |
           (s_book.recent_extended & mask ? RECENT_LONG : 0u);
}

static void ebook_recent_select(uint8_t slot, uint8_t source)
{
    uint32_t mask = 1u << slot;
    s_book.recent_files = (s_book.recent_files & ~mask) | (source & RECENT_COPY ? mask : 0u);
    s_book.recent_extended = (s_book.recent_extended & ~mask) | (source & RECENT_LONG ? mask : 0u);
}

static void ebook_recent_path(char *path, uint8_t source)
{
    snprintf(path, 64u, "%s/RECENT%u.DAT", ebook_directory(source & RECENT_LONG), (unsigned)(source & RECENT_COPY));
}

static int ebook_recent_read(uint8_t slot, uint8_t source)
{
    char path[64];
    uint8_t *p = s_book_data.io.buffer;
    uint32_t path_bytes = ebook_path_bytes(source & RECENT_LONG);
    uint32_t bytes = EBOOK_RECENT_BYTES(path_bytes);
    uint32_t actual;
    int rc;
    ebook_recent_path(path, source);
    ebook_scratch();
    rc = fs_svc_read_at(path, s_book.generation, slot * bytes, p, bytes, &actual);
    if (rc != ERR_OK) return rc;
    if (actual != bytes || memcmp(p, source & RECENT_LONG ? "PBR2" : "PBR1", 4u) ||
        !p[8] || !memchr(p + 8u, 0, path_bytes) ||
        ebook_u32(p + bytes - 4u) != app_crc32(p, bytes - 4u)) return ERR_FS_CORRUPT;
    return ERR_OK;
}

/* 只读取实际存在的完整槽。旧卡没有 LONG 目录时无需为每个槽尝试打开文件。 */
static int ebook_recent_slots(uint8_t source, uint32_t *slots)
{
    char path[64];
    uint32_t size;
    ebook_recent_path(path, source);
    int rc = fs_svc_stat(path, &size);
    if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) size = 0u;
    else if (rc != ERR_OK) return rc;
    *slots = size / EBOOK_RECENT_BYTES(ebook_path_bytes(source & RECENT_LONG));
    return ERR_OK;
}

/* 装载时临时借用翻页历史存序号；浏览列表与阅读页面在 UI 任务中互斥。 */
static int ebook_recent_load(void)
{
    uint32_t generation, slots[RECENT_SOURCES];
    int rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);
    if (rc != ERR_OK) return rc;
    if (s_book.recent_loaded && s_book.recent_generation == generation) return ERR_OK;
    s_book.recent_loaded = 0u;
    for (uint8_t source = 0u; source < RECENT_SOURCES; ++source) {
        rc = ebook_recent_slots(source, &slots[source]);
        if (rc != ERR_OK) return rc;
    }
    s_book.generation = generation;
    s_book.recent_count = 0u;
    s_book.recent_files = s_book.recent_extended = s_book.recent_sequence = 0u;
    s_book.history_count = 0u;
    for (uint8_t slot = 0u; slot < EBOOK_RECENT_MAX; slot++) {
        uint8_t found = 0u, selected = 0u;
        uint32_t sequence = 0u;
        for (uint8_t source = 0u; source < RECENT_SOURCES; ++source) {
            if (slot >= slots[source]) continue;
            rc = ebook_recent_read(slot, source);
            if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT || rc == ERR_FS_CORRUPT) continue;
            if (rc != ERR_OK) return rc;
            if (!found || (int32_t)(ebook_u32(s_book_data.io.buffer + 4u) - sequence) > 0) {
                sequence = ebook_u32(s_book_data.io.buffer + 4u); selected = source; found = 1u;
            }
        }
        if (found) {
            uint8_t at = s_book.recent_count;
            while (at && (int32_t)(sequence - s_book_data.history[s_book.recent_order[at - 1u]]) > 0) {
                s_book.recent_order[at] = s_book.recent_order[at - 1u]; at--;
            }
            s_book.recent_order[at] = slot;
            s_book_data.history[slot] = sequence;
            ebook_recent_select(slot, selected);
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
    uint8_t *p = s_book_data.io.buffer;
    uint32_t path_bytes = ebook_path_bytes(s_book.long_path);
    uint32_t bytes = EBOOK_RECENT_BYTES(path_bytes);
    uint32_t size, offset;
    uint8_t at, slot = 0u, source;
    int rc;
    for (at = 0u; at < s_book.recent_count; at++) {
        slot = s_book.recent_order[at];
        rc = ebook_recent_read(slot, ebook_recent_source(slot));
        if (rc != ERR_OK) return rc;
        if (fs_svc_path_equal((char *)p + 8u, s_book_data.path)) break;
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
    source = ((ebook_recent_source(slot) ^ RECENT_COPY) & RECENT_COPY) |
             (s_book.long_path ? RECENT_LONG : 0u);
    rc = ebook_make_dirs(0u);
    if (rc != ERR_OK) return rc;
    ebook_recent_path(path, source);
    rc = fs_svc_stat(path, &size);
    if (rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT) size = 0u;
    else if (rc != ERR_OK) return rc;
    offset = slot * bytes;
    /* 文件缺失或截断时补齐前面的空槽，正常更新只需一次写入。 */
    ebook_scratch();
    while (size < offset) {
        uint32_t count = offset - size;
        if (count > sizeof(s_book_data.io.buffer)) count = sizeof(s_book_data.io.buffer);
        memset(p, 0, count);
        rc = fs_svc_write_at(path, s_book.generation, size, p, count, 0u);
        if (rc != ERR_OK) return rc;
        size += count;
    }
    memcpy(p, s_book.long_path ? "PBR2" : "PBR1", 4u);
    ebook_put_u32(p + 4u, s_book.recent_sequence + 1u);
    memcpy(p + 8u, s_book_data.path, path_bytes);
    ebook_put_u32(p + bytes - 4u, app_crc32(p, bytes - 4u));
    rc = fs_svc_write_at(path, s_book.generation, offset, p, bytes, 0u);
    if (rc != ERR_OK) return rc;
    ebook_recent_select(slot, source);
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
    rc = ebook_recent_read(slot, ebook_recent_source(slot));
    if (rc != ERR_OK) return rc;
    if (strlen((char *)s_book_data.io.buffer + 8u) >= size) return ERR_RANGE;
    strcpy(path, (char *)s_book_data.io.buffer + 8u);
    return ERR_OK;
}

static const fb_list_source_t s_recent_source = { ebook_recent_count, ebook_recent_get };

static void ebook_index_path(char *path, uint8_t chapters)
{
    snprintf(path, 64u, "%s/INDEX/%08lX.%s", ebook_directory(s_book.long_path),
             (unsigned long)s_book.path_crc, chapters ? "TOC" : "PGI");
}

static const char *ebook_index_magic(uint8_t chapters)
{
    if (s_book.long_path) return chapters ? "PBTOC02" : "PBPGI03";
    return chapters ? "PBTOC01" : "PBPGI02";
}

/* 头部前 28 字节固定，完整路径之后依次是条数、字数或 BOM 长度、CRC。 */
static int ebook_index_header_read(uint8_t chapters, uint32_t *count)
{
    char path[64];
    uint32_t actual, size, entries;
    uint32_t path_bytes = ebook_path_bytes(s_book.long_path);
    uint32_t header = EBOOK_INDEX_HEADER(path_bytes);
    uint8_t *p = s_book_data.io.buffer;
    int rc;
    ebook_index_path(path, chapters);
    ebook_scratch();
    rc = fs_svc_read_at(path, s_book.generation, 0u, p, header, &actual);
    if (rc != ERR_OK) return rc;
    if (actual != header) return ERR_FS_CORRUPT;
    /* 最早的 PGI01 没有字数统计，保留它的分页记录，按需补齐字数。 */
    uint8_t legacy = !s_book.long_path && !chapters && memcmp(p, "PBPGI01", 8u) == 0;
    uint8_t counted = !chapters && !legacy;
    uint32_t extra = ebook_u32(p + header - 8u);
    if ((!legacy && memcmp(p, ebook_index_magic(chapters), 8u)) ||
        ebook_u32(p + 8u) != s_book.size || ebook_u32(p + 12u) != s_book.head_crc ||
        ebook_u32(p + 16u) != s_book.tail_crc || ebook_u32(p + 20u) != s_book.stamp ||
        ebook_u32(p + 24u) != (EBOOK_LAYOUT_TAG | s_book.encoding | (counted ? s_book.data_start << 8 : 0u)) ||
        memcmp(p + 28u, s_book_data.path, path_bytes) ||
        (counted ? extra > s_book.size : extra != s_book.data_start) ||
        ebook_u32(p + header - 4u) != app_crc32(p, header - 4u)) return ERR_FS_CORRUPT;
    entries = ebook_u32(p + header - 12u);
    if (entries > (UINT32_MAX - header) / EBOOK_INDEX_RECORD) return ERR_FS_CORRUPT;
    rc = fs_svc_stat(path, &size);
    if (rc != ERR_OK) return rc;
    if (size != header + entries * EBOOK_INDEX_RECORD) return ERR_FS_CORRUPT;
    if (counted) {
        s_book.characters = extra;
        s_book.count_known = 1u;
    }
    *count = entries;
    return ERR_OK;
}

static void ebook_index_load(void)
{
    s_book.count_known = 0u;
    s_book.index_ready = 0u;
    s_book.page_index_count = s_book.chapter_count = 0u;
    if (ebook_index_header_read(0u, &s_book.page_index_count) != ERR_OK || !s_book.page_index_count) return;
    if (ebook_index_header_read(1u, &s_book.chapter_count) != ERR_OK) return;
    s_book.index_ready = 1u;
}

static int ebook_index_header_write(uint8_t chapters)
{
    char path[64];
    uint32_t path_bytes = ebook_path_bytes(s_book.long_path);
    uint32_t header = EBOOK_INDEX_HEADER(path_bytes);
    uint8_t *p = s_book_data.io.buffer;
    ebook_scratch();
    memcpy(p, ebook_index_magic(chapters), 8u);
    ebook_put_u32(p + 8u, s_book.size);
    ebook_put_u32(p + 12u, s_book.head_crc);
    ebook_put_u32(p + 16u, s_book.tail_crc);
    ebook_put_u32(p + 20u, s_book.stamp);
    ebook_put_u32(p + 24u, EBOOK_LAYOUT_TAG | s_book.encoding | (chapters ? 0u : s_book.data_start << 8));
    memcpy(p + 28u, s_book_data.path, path_bytes);
    ebook_put_u32(p + header - 12u, chapters ? s_book.chapter_count : s_book.page_index_count);
    ebook_put_u32(p + header - 8u, chapters ? s_book.data_start : s_book.characters);
    ebook_put_u32(p + header - 4u, app_crc32(p, header - 4u));
    ebook_index_path(path, chapters);
    return fs_svc_write_at(path, s_book.generation, 0u, p, header, 0u);
}

static int ebook_index_append(uint8_t chapters, uint32_t position, uint32_t value)
{
    char path[64];
    uint32_t header = EBOOK_INDEX_HEADER(ebook_path_bytes(s_book.long_path));
    uint8_t record[EBOOK_INDEX_RECORD];
    uint32_t *count = chapters ? &s_book.chapter_count : &s_book.page_index_count;
    int rc;
    if (*count >= (UINT32_MAX - header) / EBOOK_INDEX_RECORD) return ERR_FULL;
    ebook_put_u32(record, position); ebook_put_u32(record + 4u, value);
    ebook_put_u32(record + 8u, app_crc32(record, 8u));
    ebook_index_path(path, chapters);
    rc = fs_svc_write_at(path, s_book.generation, header + *count * EBOOK_INDEX_RECORD,
                         record, sizeof(record), 0u);
    if (rc == ERR_OK) (*count)++;
    return rc;
}

static int ebook_index_get(uint8_t chapters, uint32_t index, uint32_t *position, uint32_t *value)
{
    char path[64];
    uint32_t header = EBOOK_INDEX_HEADER(ebook_path_bytes(s_book.long_path));
    uint8_t record[EBOOK_INDEX_RECORD];
    uint32_t actual, count = chapters ? s_book.chapter_count : s_book.page_index_count;
    int rc;
    if (index >= count) return ERR_RANGE;
    ebook_index_path(path, chapters);
    rc = fs_svc_read_at(path, s_book.generation, header + index * EBOOK_INDEX_RECORD,
                        record, sizeof(record), &actual);
    if (rc != ERR_OK) return rc;
    if (actual != sizeof(record) || ebook_u32(record + 8u) != app_crc32(record, 8u)) return ERR_FS_CORRUPT;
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
    const char *p = s_book_data.io.scan.line;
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
        if (strncmp(s_book_data.io.scan.line, special[i], strlen(special[i])) == 0) return 1u;
    p = s_book_data.io.scan.line;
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
    s_book_data.io.scan.line[0] = '\0';
    return rc;
}

static int ebook_scan_page(uint32_t position)
{
    /* 显式换行已清零 scan_x，自动换行时它包含新页首字的宽度。 */
    s_book.scan_row = 0u;
    s_book.scan_page = position;
    s_book.scan_page_number++;
    if (position < s_book.size && s_book.scan_page_number % EBOOK_INDEX_PAGES == 0u)
        return ebook_index_append(0u, position, s_book.scan_page_number);
    return ERR_OK;
}

static void ebook_index_progress(void)
{
    snprintf(s_index_tip, sizeof(s_index_tip),
             wegui.setting.language == zh_CN ? "正在统计 %lu%%\n按键取消" : "Indexing %lu%%\nKey to cancel",
             (unsigned long)ebook_percent(s_book.scan_position));
    if (!s_book.indexing) wegui_push_message_tip(8, s_index_tip, 30000u);
    else wegui.tip.time = 30000;
}

static void ebook_index_end(void)
{
    if (!s_book.indexing) return;
    s_book.indexing = 0u;
    s_book.dirty = 1u;
    if (wegui.tip.string == s_index_tip && wegui.tip.state != FREE) wegui_tip_quit();
}

static int ebook_index_start(uint8_t purpose)
{
    char path[64];
    int rc;
    s_book.characters = 0u;
    s_book.count_known = 0u;
    s_book.scan_position = s_book.data_start;
    /* 已有旧索引时只补统计，不覆盖可用的目录和分页记录。 */
    if (purpose == BOOK_GO_INFO && s_book.index_ready) {
        s_book.index_purpose = purpose;
        ebook_index_progress();
        s_book.indexing = 1u;
        return ERR_OK;
    }
    s_book.index_ready = 0u;
    rc = ebook_make_dirs(1u);
    if (rc != ERR_OK) return rc;
    uint32_t header = EBOOK_INDEX_HEADER(ebook_path_bytes(s_book.long_path));
    ebook_scratch();
    memset(s_book_data.io.buffer, 0, header);
    for (uint8_t file = 0u; file < 2u; file++) {
        ebook_index_path(path, file);
        rc = fs_svc_write_at(path, s_book.generation, 0u, s_book_data.io.buffer, header, 1u);
        if (rc != ERR_OK) return rc;
    }
    s_book.page_index_count = s_book.chapter_count = 0u;
    s_book.scan_position = s_book.scan_page = s_book.data_start;
    s_book.scan_page_number = 0u;
    s_book.scan_row = s_book.scan_x = s_book.scan_line_len = 0u;
    s_book.scan_line_chars = 0u;
    s_book.scan_line_start = UINT32_MAX;
    s_book_data.io.scan.line[0] = '\0';
    rc = ebook_index_append(0u, s_book.data_start, 0u);
    if (rc != ERR_OK) return rc;
    s_book.index_purpose = purpose;
    ebook_index_progress();
    s_book.indexing = 1u;
    return ERR_OK;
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
        if (rc == ERR_EMPTY) {
            rc = s_book.index_ready ? ERR_OK : ebook_scan_line_finish();
            finished = 1u;
            break;
        }
        if (rc != ERR_OK) break;
        if (code > 0x20u && code != 0x7Fu && code != 0xA0u && code != 0x3000u &&
            code != 0xFEFFu && !(code >= 0x2000u && code <= 0x200Bu)) s_book.characters++;
        if (s_book.index_ready) continue;
        if (code == '\n') {
            rc = ebook_scan_line_finish();
            if (rc != ERR_OK) break;
            s_book.scan_row++; s_book.scan_x = 0u;
            if (s_book.scan_row == EBOOK_ROWS) rc = ebook_scan_page(s_book.position);
        } else {
            char bytes[3];
            uint8_t length;
            if (code == '\t') code = ' ';
            if (code < 0x20u || code == 0x7Fu || code == 0xFEFFu) continue;
            if (s_book.scan_line_start == UINT32_MAX) {
                s_book.scan_line_start = begin; s_book.scan_line_page = s_book.scan_page;
            }
            if (s_book.scan_line_chars < UINT16_MAX) s_book.scan_line_chars++;
            length = ebook_encode(code, bytes);
            if ((code != ' ' && code != 0x3000u) || s_book.scan_line_len) {
                if ((uint32_t)s_book.scan_line_len + length < sizeof(s_book_data.io.scan.line)) {
                    memcpy(s_book_data.io.scan.line + s_book.scan_line_len, bytes, length);
                    s_book.scan_line_len += length;
                    s_book_data.io.scan.line[s_book.scan_line_len] = '\0';
                }
            }
            if (ebook_advance(&s_book.scan_x, code)) {
                s_book.scan_row++;
                if (s_book.scan_row == EBOOK_ROWS) rc = ebook_scan_page(begin);
            }
        }
        if (rc != ERR_OK) break;
    }
    s_book.scan_position = s_book.position;
    ebook_seek(reader_position);
    ebook_index_progress();
    if (rc == ERR_FRAME && s_book.encoding_request == BOOK_AUTO &&
        s_book.encoding == BOOK_UTF8 && s_book.data_start == 0u) {
        s_book.encoding = BOOK_GBK;
        s_book.index_ready = 0u;
        rc = ebook_index_start(s_book.index_purpose);
        if (rc == ERR_OK) return;
    }
    if (rc == ERR_OK && finished) {
        /* TOC 先提交，最后提交 PGI；中途断电不会接纳未完成的索引。 */
        if (!s_book.index_ready) rc = ebook_index_header_write(1u);
        if (rc == ERR_OK) rc = ebook_index_header_write(0u);
        if (rc == ERR_OK) {
            s_book.index_ready = 1u;
            s_book.count_known = 1u;
            ebook_index_end();
            if (s_book.index_purpose != BOOK_GO_INFO) ebook_navigate(s_book.index_purpose);
            return;
        }
    }
    if (rc != ERR_OK) {
        LOG_W("index build failed: %d", rc);
        s_book.count_known = 0u;
        ebook_index_end();
        ebook_error_tip("索引建立失败", "Index build failed", rc, BOOK_IO_READ_WRITE);
    }
}

static void ebook_enter_child(menu_t *child)
{
    const menu_history_t history = { wegui_mlist_get_cursor_id(), mList_par.list_y_offset_target };
    Push_menu_historyPar(history);
    wegui_enter_menu(child);
}

static int ebook_chapter_label(uint32_t index, char *label, uint32_t size)
{
    uint32_t reader_position = s_book.position;
    uint32_t position, page, code, length = 0u;
    int rc = ebook_index_get(1u, index - 1u, &position, &page);

    if (rc != ERR_OK) return rc;
    ebook_seek(position);
    while ((rc = ebook_character(&code)) == ERR_OK && code != '\n') {
        char bytes[3];
        uint8_t count;
        if (code < 0x20u || code == 0xFEFFu || (!length && (code == ' ' || code == 0x3000u))) continue;
        count = ebook_encode(code, bytes);
        if (length + count >= size) break;
        memcpy(label + length, bytes, count);
        length += count;
    }
    label[length] = '\0';
    ebook_seek(reader_position);
    return rc == ERR_EMPTY ? ERR_OK : rc;
}

static void ebook_navigate(uint8_t purpose)
{
    uint32_t target, anchor;
    int rc;
    if (!s_book.index_ready) {
        rc = ebook_index_start(purpose);
        if (rc != ERR_OK) {
            LOG_W("index unavailable: %d", rc);
            ebook_error_tip("索引建立失败", "Index build failed", rc, BOOK_IO_READ_WRITE);
        }
        return;
    }
    if (purpose == BOOK_GO_CHAPTERS) {
        if (!s_book.chapter_count) { ebook_tip("未找到章节", "No chapters found"); return; }
        ebook_enter_child(&m_ebook_chapters);
        wegui_wait_key_release();
        return;
    }
    if (purpose == BOOK_GO_PREVIOUS) target = s_book.page_start;
    else {
        target = s_book.data_start + (uint32_t)(((uint64_t)(s_book.size - s_book.data_start) *
                                                 (uint16_t)g_app_ebook_percent) / 100u);
        if (target >= s_book.size && target > s_book.data_start) target = s_book.size - 1u;
    }
    rc = ebook_index_anchor(target, purpose == BOOK_GO_PREVIOUS, &anchor);
    if (rc != ERR_OK) {
        s_book.index_ready = 0u;
        ebook_error_tip("索引读取失败", "Index read failed", rc, BOOK_IO_READ);
        return;
    }
    s_book.history_count = 0u;
    s_book.scan_target = purpose == BOOK_GO_PREVIOUS ? target : target + 1u;
    ebook_start_page(anchor);
    if (purpose == BOOK_GO_PERCENT) {
        s_book.save_tick = os_svc_get_tick_ms();
        ebook_enter_child(&m_ebook_read);
        wegui_wait_key_release();
    }
}

static void ebook_file_selected(const char *path)
{
    if (!app_media_text(path)) {
        ebook_tip("请选择TXT文件", "Select a TXT file");
        return;
    }
    size_t length = strlen(path);
    if (length >= sizeof(s_book_data.path)) {
        ebook_tip("打开失败\n文件路径过长", "Cannot open\nPath too long");
        return;
    }
    if (s_book.browser_recent) {
        uint32_t size;
        int rc = fs_svc_stat(path, &size);
        if (rc != ERR_OK) {
            ebook_error_tip("书籍打开失败", "Cannot open book", rc, BOOK_IO_READ);
            return;
        }
    }
    s_book.long_path = length >= EBOOK_SHORT_BYTES;
    memset(s_book_data.path, 0, sizeof(s_book_data.path));
    memcpy(s_book_data.path, path, length);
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
    if (s_book.open_pending) {
        m_ebook_book.fatherMenu = wegui.menu;
        ebook_enter_child(&m_ebook_book);
        wegui_mlist_set_cursor_id(1u);
        wegui_wait_key_release();
        return;
    }
    if (fs_svc_get_generation(APP_SD0_DRIVE, &generation) != ERR_OK) {
        s_book.resume_browser = 0u;
        (void)wegui_mlist_Back_menu();
        wegui_push_message_tip(0, app_storage_sd_unavailable_text(1u), 2000u);
        return;
    }
    if (s_book.browser_started && generation != s_book.generation) {
        fb_quit(); s_book.browser_started = 0u; s_book.resume_browser = 0u;
    }
    if (!s_book.browser_started) {
        int rc = ERR_OK;
        if (generation != s_book.generation) s_book.resume_browser = 0u;
        s_book.generation = generation;
        if (s_book.resume_browser) fb_resume();
        if (!fb_is_active()) {
            if (s_book.browser_recent) rc = fb_list_begin(&s_recent_source);
            else {
                static const fb_filter_t books = {
                    app_media_text, app_media_directory,
                    { .str_zh_CN = "本目录暂无TXT\n连接电脑>读卡器",
                      .str_en_US = "No TXT files here\nUSB > Card Reader" }
                };
                fb_set_path(APP_SD0_DRIVE);
                fb_begin_filtered(&books);
            }
        }
        if (rc != ERR_OK) {
            (void)wegui_mlist_Back_menu();
            ebook_error_tip("最近阅读不可用", "Recent list failed", rc, BOOK_IO_READ);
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
static void ebook_open_book(void)
{
    uint32_t actual, generation;
    uint8_t bom = BOOK_AUTO, utf8;
    int rc;
    /* path、generation 和浏览器挂起状态跨页面保留。 */
    memset(s_book_data.rows, 0, sizeof(s_book_data.rows));
    s_book.error = ERR_OK;
    s_book.have_saved = s_book.valid_page = s_book.history_count = 0u;
    s_book.font_error = s_book.building = 0u;
    s_book.scan_target = s_book.sequence = s_book.data_start = 0u;
    s_book.progress_flags = 0u;
    s_book.open_pending = 0u;
    s_book.indexing = 0u;
    s_book.encoding_request = s_book.saved_encoding = BOOK_AUTO;
    s_book.encoding = BOOK_AUTO;
    s_book.recent_pending = 0u;
    s_book.dirty = 1u;
    rc = fs_svc_get_generation(s_book_data.path, &generation);
    if (rc != ERR_OK || generation != s_book.generation) { ebook_fail(ERR_NOT_READY); return; }
    rc = ebook_recent_load();
    if (rc != ERR_OK) { LOG_W("recent list read failed: %d", rc); s_book.recent_loaded = 0u; }
    rc = fs_svc_stat_stamp(s_book_data.path, &s_book.size, &s_book.stamp);
    if (rc == ERR_OK)
        rc = fs_svc_read_at(s_book_data.path, s_book.generation, 0u,
                            s_book_data.io.buffer, EBOOK_READ_BYTES, &actual);
    if (rc != ERR_OK) { ebook_fail(rc); return; }
    s_book.head_crc = app_crc32(s_book_data.io.buffer, actual);
    s_book.path_crc = app_crc32((const uint8_t *)s_book_data.path, (uint32_t)strlen(s_book_data.path));
    utf8 = ebook_utf8_sample(s_book_data.io.buffer, actual);
    if (actual >= 2u && s_book_data.io.buffer[0] == 0xFFu && s_book_data.io.buffer[1] == 0xFEu)
        { bom = BOOK_UTF16_LE; s_book.data_start = 2u; }
    else if (actual >= 2u && s_book_data.io.buffer[0] == 0xFEu && s_book_data.io.buffer[1] == 0xFFu)
        { bom = BOOK_UTF16_BE; s_book.data_start = 2u; }
    else if (actual >= 3u && memcmp(s_book_data.io.buffer, "\xEF\xBB\xBF", 3u) == 0)
        { bom = BOOK_UTF8; s_book.data_start = 3u; }
    s_book.auto_encoding = bom != BOOK_AUTO ? bom : (utf8 ? BOOK_UTF8 : BOOK_GBK);
    rc = fs_svc_read_at(s_book_data.path, s_book.generation,
                        s_book.size > EBOOK_READ_BYTES ? s_book.size - EBOOK_READ_BYTES : 0u,
                        s_book_data.io.buffer, EBOOK_READ_BYTES, &actual);
    if (rc != ERR_OK) { ebook_fail(rc); return; }
    s_book.tail_crc = app_crc32(s_book_data.io.buffer, actual);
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

static uint8_t ebook_poll_media(void)
{
    uint32_t now = os_svc_get_tick_ms(), generation;
    if (s_book.error && s_book.error != ERR_FRAME) return 0u;
    if (now - s_book.media_tick >= 250u) {
        int rc = fs_svc_get_generation(s_book_data.path, &generation);
        s_book.media_tick = now;
        if (rc == ERR_OK && generation != s_book.generation) rc = ERR_NOT_READY;
        if (rc != ERR_OK) { ebook_fail(rc); return 0u; }
    }
    return 1u;
}

static uint8_t ebook_poll_index(void)
{
    if (!s_book.indexing) return 0u;
    if (wegui.tip.string != s_index_tip || wegui.tip.state == FREE || wegui.tip.state == EXITING) {
        ebook_index_end();
        wegui_wait_key_release();
    } else if (!app_ui_screen_is_obscured()) {
        ebook_index_step();
    }
    return 1u;
}

static int16_t ebook_current_percent(void)
{
    if (s_book.error && s_book.error != ERR_FRAME) return 0;
    if (s_book.valid_page && !(s_book.progress_flags & BOOK_PROGRESS_REFLOW) &&
        s_book.next_start >= s_book.size) return 100;
    return (int16_t)ebook_percent(s_book.bookmark);
}

void app_ebook_ui_book_begin(void)
{
    if (s_book.open_pending) ebook_open_book();
    app_ebook_ui_encoding_begin();
    g_app_ebook_percent = ebook_current_percent();
    strcpy(g_app_ebook_read_label, (s_book.progress_flags & BOOK_PROGRESS_READ) ?
        (wegui.setting.language == zh_CN ? "继续阅读" : "Continue reading") :
        (wegui.setting.language == zh_CN ? "开始阅读" : "Start reading"));
}

void app_ebook_ui_book_loop(void)
{
    if (ebook_poll_media()) (void)ebook_poll_index();
}

void app_ebook_ui_book_quit(void)
{
    ebook_index_end();
}

void app_ebook_ui_loop(void)
{
    uint32_t now = os_svc_get_tick_ms();
    if (!ebook_poll_media() || s_book.error || ebook_poll_index()) return;
    if (s_book.saved_notice && now - s_book.save_tick >= 1200u) {
        s_book.saved_notice = 0u;
        s_book.dirty = 1u;
    }
    if (app_ui_screen_is_obscured() && (s_book.actions || s_book.info_page)) {
        s_book.actions = s_book.info_page = 0u;
        s_book.dirty = 1u;
        ebook_prepare_rows();
    }
    if (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) return;
#if WEGUI_FONT_CHINESE_EN == 2
    if (s_book.info_page) (void)fb_text_update();
#endif
    if (s_book.building) { ebook_layout_step(); return; }
    if (s_book.recent_pending && s_book.valid_page) {
        int rc = ebook_recent_promote();
        s_book.recent_pending = 0u;
        if (rc != ERR_OK) {
            LOG_W("recent list save failed: %d", rc);
            ebook_error_tip("最近阅读未保存", "Recent not saved", rc, BOOK_IO_WRITE);
        }
        return;
    }
    if (!s_book.valid_page) return;
    if (now - s_book.save_tick >= EBOOK_SAVE_MS) {
        int rc;
        s_book.save_tick = now;
        rc = ebook_save_progress();
        if (rc != ERR_OK) {
            LOG_W("progress save failed: %d", rc);
            ebook_error_tip("进度保存失败", "Progress not saved", rc, BOOK_IO_WRITE);
        }
    }
}

void app_ebook_ui_quit(void)
{
    int rc;
    s_book.saved_notice = s_book.info_page = s_book.actions = 0u;
    ebook_index_end();
    if (s_book.recent_pending && s_book.valid_page && !s_book.error) {
        int recent_rc = ebook_recent_promote();
        s_book.recent_pending = 0u;
        if (recent_rc != ERR_OK) LOG_W("recent list save failed: %d", recent_rc);
    }
    rc = ebook_save_progress();
    if (rc != ERR_OK && !s_book.error) {
        LOG_W("progress save failed: %d", rc);
        ebook_error_tip("进度保存失败", "Progress not saved", rc, BOOK_IO_WRITE);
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

static uint8_t ebook_can_read(void)
{
    if (ebook_poll_media() && !s_book.error) return 1u;
    ebook_error_tip("正文读取失败", "Text read failed", s_book.error, BOOK_IO_READ);
    return 0u;
}

void app_ebook_ui_continue(void)
{
    uint32_t start = s_book.bookmark;

    if (!ebook_can_read()) return;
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
    ebook_enter_child(&m_ebook_read);
    wegui_wait_key_release();
}

void app_ebook_ui_end(void)
{
    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
}

void app_ebook_ui_encoding_begin(void)
{
    memset(g_app_ebook_encoding_selected, 0, sizeof(g_app_ebook_encoding_selected));
    g_app_ebook_encoding_selected[s_book.encoding_request] = 1u;
}

void app_ebook_ui_encoding_apply(void)
{
    uint8_t cursor = wegui_mlist_get_cursor_id();
    uint8_t previous = s_book.encoding;
    uint8_t selected;
    int rc;

    if (!cursor || cursor > BOOK_ENCODING_COUNT) return;
    if (!ebook_poll_media()) {
        app_ebook_ui_encoding_begin();
        ebook_error_tip("正文读取失败", "Text read failed", s_book.error, BOOK_IO_READ);
        return;
    }
    selected = (uint8_t)(cursor - 1u);
    if (s_book.encoding_request != selected || s_book.error == ERR_FRAME) {
        s_book.encoding_request = selected;
        s_book.encoding = s_book.encoding_request == BOOK_AUTO ?
                          s_book.auto_encoding : s_book.encoding_request;
    }
    if (s_book.encoding != previous || s_book.error == ERR_FRAME) {
        if (s_book.progress_flags & BOOK_PROGRESS_READ) s_book.progress_flags |= BOOK_PROGRESS_REFLOW;
        s_book.history_count = 0u;
        ebook_index_load();
    }
    s_book.error = ERR_OK;
    rc = ebook_save_progress();
    (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
    if (rc != ERR_OK) {
        LOG_W("encoding save failed: %d", rc);
        ebook_error_tip("编码保存失败", "Encoding not saved", rc, BOOK_IO_WRITE);
    }
}

static void ebook_chapter_open(uint32_t index)
{
    uint32_t position, page;
    int rc;

    if (!ebook_can_read()) return;
    rc = ebook_index_get(1u, index - 1u, &position, &page);
    if (rc != ERR_OK) {
        s_book.index_ready = 0u;
        ebook_error_tip("目录读取失败", "Cannot read TOC", rc, BOOK_IO_READ);
        return;
    }
    s_book.scan_target = 0u;
    s_book.history_count = 0u;
    s_book.save_tick = os_svc_get_tick_ms();
    ebook_start_page(page);
    /* 保留章节入口在书籍菜单的返回记录，阅读结束时直接回书籍菜单。 */
    wegui_enter_menu(&m_ebook_read);
    wegui_wait_key_release();
}

void app_ebook_ui_show_chapters(void)
{
    if (ebook_can_read()) ebook_navigate(BOOK_GO_CHAPTERS);
}

void app_ebook_ui_chapters_begin(void)
{
    static const fb_text_list_source_t chapters = { ebook_chapter_label, ebook_chapter_open };

    int rc = fb_text_list_begin(&chapters, s_book.chapter_count);
    if (rc != ERR_OK) {
        (void)wegui_mlist_Back_menu();
        ebook_error_tip("目录读取失败", "Cannot read TOC", rc, BOOK_IO_READ);
    }
}

void app_ebook_ui_percent_begin(void)
{
    if (!ebook_can_read()) return;
    g_app_ebook_percent = ebook_current_percent();
    wegui.tip.show_Value = g_app_ebook_percent;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
    wegui.tip.cancel_on_down = 1u;
}

void app_ebook_ui_percent_confirm(void)
{
    if (ebook_can_read()) ebook_navigate(BOOK_GO_PERCENT);
}

static void ebook_save_current(void)
{
    int rc = ebook_save_progress();

    s_book.save_tick = os_svc_get_tick_ms();
    if (rc == ERR_OK) {
        s_book.saved_notice = 1u;
        s_book.dirty = 1u;
    } else {
        LOG_W("progress save failed: %d", rc);
        ebook_error_tip("进度保存失败", "Progress not saved", rc, BOOK_IO_WRITE);
    }
}

static void ebook_draw_info(void)
{
    static const char *const encodings[] = {"--", "UTF-8", "GBK", "UTF-16 LE", "UTF-16 BE"};
    uint8_t zh = wegui.setting.language == zh_CN;
    uint32_t elapsed = os_svc_get_tick_ms() - s_book.info_started;
    char value[20];
    app_ui_info_header(zh ? "书籍信息" : "Book", s_book.info_page, 2u);
    if (s_book.info_page == 1u) {
        app_ui_info_row(0u, zh ? "文件" : "File", fs_svc_path_name(s_book_data.path), elapsed);
        snprintf(value, sizeof(value), "%d%%", (int)ebook_current_percent());
        app_ui_info_row(1u, zh ? "进度" : "Read", value, elapsed);
        if (s_book.index_ready && s_book.count_known) {
            snprintf(value, sizeof(value), "%lu", (unsigned long)s_book.characters);
            app_ui_info_row(2u, zh ? "字数" : "Chars", value, elapsed);
        } else {
            app_ui_info_row(2u, zh ? "字数" : "Chars", zh ? "中键统计" : "OK to count", elapsed);
        }
        if (!s_book.index_ready) strcpy(value, zh ? "未统计" : "Not counted");
        else if (!s_book.chapter_count) strcpy(value, zh ? "未识别" : "None found");
        else snprintf(value, sizeof(value), "%lu", (unsigned long)s_book.chapter_count);
        app_ui_info_row(3u, zh ? "章节" : "Chapters", value, elapsed);
    } else {
        const char *path = strchr(s_book_data.path, '/');
        app_ui_info_row(0u, zh ? "路径" : "Path", path ? path : s_book_data.path, elapsed);
        app_ui_info_size(1u, s_book.size);
        app_ui_info_row(2u, zh ? "编码" : "Encoding",
                        encodings[s_book.encoding < BOOK_ENCODING_COUNT ? s_book.encoding : 0u], elapsed);
        app_ui_info_row(3u, zh ? "识别" : "Mode", s_book.encoding_request == BOOK_AUTO ?
                        (zh ? "自动" : "Auto") : (zh ? "手动" : "Manual"), elapsed);
    }
}

static void ebook_info_key(uint8_t key, Key_return_t event)
{
    if (key == 5u && event == end_short_press) {
        if (s_book.info_page == 1u && (!s_book.index_ready || !s_book.count_known)) {
            int rc = ebook_index_start(BOOK_GO_INFO);
            if (rc != ERR_OK) ebook_error_tip("统计失败", "Count failed", rc, BOOK_IO_READ_WRITE);
            wegui_wait_key_release();
            return;
        }
        key = 2u;
    } else if (event != start_short_press) return;
    if (key == 2u) {
        s_book.info_page = 0u;
        ebook_prepare_rows();
    } else if (key == 1u || key == 3u) {
        s_book.info_page = key == 1u ? 1u : 2u;
        s_book.info_started = os_svc_get_tick_ms();
    } else return;
    s_book.dirty = 1u;
    wegui_wait_key_release();
}

enum { BOOK_CLOSE, BOOK_LIST, BOOK_CHAPTERS };

static void ebook_action_key(uint8_t key, Key_return_t event)
{
    if (key == 5u && event == end_short_press) {
        s_book.actions = 0u;
        s_book.dirty = 1u;
        if (s_book.focus != BOOK_CLOSE) {
            /* 先经书籍菜单触发原有进度保存及历史出栈，章节页复用原有索引。 */
            (void)wegui_mlist_Back_menu();
            if (s_book.focus == BOOK_LIST) app_ebook_ui_end();
            else {
                wegui_mlist_set_cursor_id(2u);
                if (wegui.tip.state == FREE || wegui.tip.state == EXITING)
                    app_ebook_ui_show_chapters();
            }
        }
        wegui_wait_key_release();
        return;
    }
    if (event != start_short_press) return;
    if (key == 1u) {
        s_book.actions = 0u;
        s_book.info_page = 1u;
        s_book.info_started = os_svc_get_tick_ms();
#if WEGUI_FONT_CHINESE_EN == 2
        const char *text = s_book_data.path;
        fb_text_schedule(&text, 1u);
#endif
        wegui_wait_key_release();
    } else if (key == 3u) {
        (void)wegui_mlist_Back_menu();
        wegui_mlist_set_cursor_id(1u);
        wegui_wait_key_release();
    } else if (key == 2u && s_book.focus > BOOK_CLOSE) s_book.focus--;
    else if (key == 4u && s_book.focus < BOOK_CHAPTERS) s_book.focus++;
    s_book.dirty = 1u;
}

/* 静止阅读时每秒检查一次，只因时分或电源显示变化而重绘，秒数和采样噪声不触发刷新。 */
static void ebook_poll_status(void)
{
    uint32_t now = os_svc_get_tick_ms();
    uint8_t hour, minute, second;
    if (!s_book.dirty && !wegui.redraw && now - s_book.status_tick < 1000u) return;
    s_book.status_tick = now;
    if (time_svc_get_time(&hour, &minute, &second) != ERR_OK) hour = minute = UINT8_MAX;
    if (hour != s_book.hour || minute != s_book.minute) {
        s_book.hour = hour;
        s_book.minute = minute;
        s_book.dirty = 1u;
    }
#if APP_POWER_EN
    app_power_status_t power;
    if (app_power_get_status(&power) != ERR_OK) {
        memset(&power, 0, sizeof(power));
        power.percent = UINT8_MAX;
    }
    if (app_ui_power_shows_external(&power) != app_ui_power_shows_external(&s_book.power) ||
        (!app_ui_power_shows_external(&power) && power.percent != s_book.power.percent))
        s_book.dirty = 1u;
    s_book.power = power;
#endif
}

static void ebook_draw_header(uint8_t zh)
{
    char text[16];
    char *label = text;
    if (s_book.saved_notice) label = zh ? "进度已保存" : "Saved";
    else if (s_book.font_error) label = zh ? "缺字 看字库" : "Get fonts";
    else if (s_book.next_start >= s_book.size) label = zh ? "完 100%" : "End 100%";
    else snprintf(text, sizeof(text), zh ? "阅读 %d%%" : "Read %d%%", (int)ebook_current_percent());
    lcd_draw_utf8_string(0, 0, label);
    if (s_book.hour == UINT8_MAX) strcpy(text, "--:--");
    else snprintf(text, sizeof(text), "%02u:%02u", (unsigned)s_book.hour, (unsigned)s_book.minute);
    lcd_draw_utf8_string(78, 0, text);
#if APP_POWER_EN
    app_ui_draw_battery(APP_UI_POWER_X, APP_UI_POWER_Y, &s_book.power);
#endif
}

static void ebook_draw_row(int16_t x, int16_t y, char *text)
{
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_draw(x, y, text);
#else
    lcd_draw_utf8_string(x, y, text);
#endif
}

static void ebook_draw_line(int16_t y, char *line)
{
    int16_t x = 0;
    if (lcd_get_utf8_string_xlen(line) > SCREEN_WIDTH) {
        /* 优先借用标点后的留白，其次收紧最后一个汉字与后续字符之间的间距。 */
        const char *p = line;
        char *split = NULL;
        uint8_t advance = 0u;
        while (*p) {
            uint16_t code = lcd_utf8_decode(&p);
            (void)ebook_advance(&advance, code);
            if (code < 0x80u || !*p) continue;
            split = (char *)p;
            x = (int16_t)(advance - 1u);
            if (code == 0xFF0Cu || code == 0x3002u || code == 0x3001u ||
                code == 0xFF01u || code == 0xFF1Fu) break;
        }
        if (split) {
            char saved = *split;
            *split = '\0';
            ebook_draw_row(0, y, line);
            *split = saved;
            line = split;
        }
    }
    ebook_draw_row(x, y, line);
}

uint8_t app_ebook_ui_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t zh = wegui.setting.language == zh_CN;
    (void)frames; (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;
    if (s_book.info_page) {
        ebook_draw_info();
        return 1u;
    }
    if (!s_book.error && !s_book.building) ebook_poll_status();
    if (!s_book.dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    /* 弹窗变为 FREE 后再刷一帧，清除退出动画留在边缘的像素。 */
    s_book.dirty = wegui.tip.state != FREE;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (s_book.error) {
        char fallback[24];
        lcd_draw_utf8_string(0, 0, wegui.setting.language == zh_CN ? "正文读取失败" : "Text read failed");
        lcd_draw_utf8_string(0, 13, ebook_error_reason(s_book.error, BOOK_IO_READ, fallback, sizeof(fallback)));
        lcd_draw_utf8_string(0, 26, zh ? "中键回书籍菜单" : "OK: book menu");
    } else if (s_book.building) {
        lcd_draw_utf8_string(0, 13, wegui.setting.language == zh_CN ? "正在读取" : "Loading...");
        lcd_draw_utf8_string(0, 39, zh ? "长按中键回书籍菜单" : "Hold OK: book menu");
    } else {
        ebook_draw_header(zh);
        if (s_book.actions) {
            char *choices[] = {zh ? "收起" : "Close", zh ? "回列表" : "List", zh ? "章节" : "Chaps"};
            app_ui_draw_content_actions(zh ? "阅读" : "Read", zh ? "更多" : "More",
                                        choices, s_book.focus);
        } else {
            for (uint8_t i = 0u; i < EBOOK_ROWS; i++)
                ebook_draw_line((int16_t)((i + 1u) * 13u), s_book_data.rows[i]);
        }
    }
    return 1u;
}

void app_ebook_ui_key(uint8_t key, Key_return_t event)
{
    if (s_book.indexing) return;
    if (s_book.info_page) { ebook_info_key(key, event); return; }
    if (s_book.actions) { ebook_action_key(key, event); return; }
    if (key == 5u) {
        if (event == start_long_press && s_book.valid_page && !s_book.building && !s_book.error) {
            s_book.focus = BOOK_CLOSE;
            s_book.actions = s_book.dirty = 1u;
            wegui_wait_key_release();
        } else if (event == start_long_press || (s_book.error && event == end_short_press)) {
            (void)wegui_mlist_Back_menu();
            wegui_mlist_set_cursor_id(1u);
            wegui_wait_key_release();
        } else if (event == end_short_press && s_book.valid_page && !s_book.building && !s_book.error) {
            ebook_save_current();
        }
        return;
    }
    if (event != start_short_press && event != long_press_trig && event != long_long_press_trig) return;
    if (s_book.indexing || s_book.building || s_book.error || !s_book.valid_page) return;
    if (key == 3u || key == 4u) {
        if (s_book.next_start < s_book.size) ebook_start_page(s_book.next_start);
    } else if (key == 1u || key == 2u) {
        if (s_book.history_count > 1u) {
            s_book.history_count--;
            ebook_start_page(s_book_data.history[s_book.history_count - 1u]);
        } else if (s_book.page_start > s_book.data_start) {
            ebook_navigate(BOOK_GO_PREVIOUS);
        }
    }
}
