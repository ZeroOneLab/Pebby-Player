/**
 * @file    app_lyric.c
 * @brief   查找 LRC 并按播放位置流式读取当前句和下一句
 */

#include "app_lyric.h"

#include <stdlib.h>
#include <string.h>

#include "error_code.h"
#include "fs_svc.h"

#define LYRIC_PATH_BYTES  128u
#define LYRIC_READ_BYTES  64u
#define LYRIC_RAW_BYTES   (APP_LYRIC_LINE_BYTES + 32u)
#define LYRIC_STEP_BYTES  256u /**< 每轮最多解析的字节数 */

/* lyric_getc 的字节值为 0～255，负值表示流状态。 */
enum { LYRIC_END_OF_STREAM = -1 };

typedef struct {
    uint8_t fd;
    uint8_t open;
    uint8_t eof;
    uint8_t first_line;
    uint8_t suspended;
    uint8_t revision_valid;
    int read_error;
    char path[LYRIC_PATH_BYTES];
    uint32_t file_offset; /**< 文件游标，含缓冲区内尚未解析的字节 */
    uint32_t revision;
    uint8_t read_buf[LYRIC_READ_BYTES];
    uint16_t read_len;
    uint16_t read_pos;
    uint16_t line_len;
    char line[LYRIC_RAW_BYTES];
    int32_t offset_ms;
    uint32_t next_time;
    char next[APP_LYRIC_LINE_BYTES];
    uint8_t has_next;
    uint32_t current_time;
    char current[APP_LYRIC_LINE_BYTES];
    uint8_t has_current;
} app_lyric_t;

static app_lyric_t s_lyric;

static void lyric_copy_text(char *dst, const char *src, uint32_t size)
{
    uint32_t len;

    if (!dst || !size) return;
    if (!src) src = "";
    len = (uint32_t)strlen(src);
    if (len >= size) {
        len = size - 1u;
        /* 截断时回退到 UTF-8 字符边界。 */
        while (len && ((uint8_t)src[len] & 0xC0u) == 0x80u) len--;
        if (len && ((uint8_t)src[len] & 0x80u)) len--;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int lyric_getc(uint32_t *budget)
{
    uint32_t got = 0u;
    int rc;

    if (s_lyric.eof) return LYRIC_END_OF_STREAM;
    if (!*budget) return ERR_AGAIN;
    if (s_lyric.read_pos >= s_lyric.read_len) {
        rc = fs_svc_read(s_lyric.fd, s_lyric.read_buf, sizeof(s_lyric.read_buf), &got);
        if (rc != ERR_OK) {
            s_lyric.read_error = rc;
            s_lyric.eof = 1u;
            return LYRIC_END_OF_STREAM;
        }
        if (!got) {
            s_lyric.eof = 1u;
            return LYRIC_END_OF_STREAM;
        }
        s_lyric.read_len = (uint16_t)got;
        s_lyric.read_pos = 0u;
        s_lyric.file_offset += got;
    }
    --*budget;
    return s_lyric.read_buf[s_lyric.read_pos++];
}

/* 跨轮次保留未读完的行，超长行仍消耗到换行符。 */
static int lyric_read_line(uint32_t *budget)
{
    uint16_t len = s_lyric.line_len;
    int ch;

    for (;;) {
        ch = lyric_getc(budget);
        if (ch == ERR_AGAIN) {
            s_lyric.line_len = len;
            return ERR_AGAIN;
        }
        if (ch < 0 || ch == '\n') break;
        if (ch == '\r') continue;
        if (len < sizeof(s_lyric.line) - 1u) s_lyric.line[len++] = (char)ch;
    }
    s_lyric.line_len = 0u;
    if (ch < 0 && !len) return 0;
    s_lyric.line[len] = '\0';
    if (s_lyric.first_line) {
        s_lyric.first_line = 0u;
        if (len >= 3u &&
            (uint8_t)s_lyric.line[0] == 0xEFu &&
            (uint8_t)s_lyric.line[1] == 0xBBu &&
            (uint8_t)s_lyric.line[2] == 0xBFu) {
            memmove(s_lyric.line, s_lyric.line + 3, len - 2u);
        }
    }
    return 1;
}

static int lyric_parse_time(const char *begin, const char *end, uint32_t *out)
{
    char buffer[20];
    char *stop;
    const char *p;
    unsigned long first, second, third = 0u;
    uint32_t time;
    uint32_t digits;
    uint32_t fraction = 0u;
    uint32_t len = (uint32_t)(end - begin);

    if (!begin || !end || !out || !len || len >= sizeof(buffer)) return 0;
    memcpy(buffer, begin, len);
    buffer[len] = '\0';
    p = buffer;
    first = strtoul(p, &stop, 10);
    if (stop == p || *stop != ':') return 0;
    p = stop + 1;
    second = strtoul(p, &stop, 10);
    if (stop == p) return 0;
    if (*stop == ':') {
        p = stop + 1;
        third = strtoul(p, &stop, 10);
        if (stop == p) return 0;
        time = (uint32_t)(first * 3600000ul + second * 60000ul + third * 1000ul);
    } else {
        time = (uint32_t)(first * 60000ul + second * 1000ul);
    }
    if (*stop == '.' || *stop == ':') {
        p = stop + 1;
        fraction = (uint32_t)strtoul(p, &stop, 10);
        if (stop == p) return 0;
        digits = (uint32_t)(stop - p);
        if (digits > 3u) return 0;
        while (digits++ < 3u) fraction *= 10u;
        time += fraction;
    }
    if (*stop) return 0;
    *out = time;
    return 1;
}

static int lyric_parse_offset(const char *begin, const char *end, int32_t *out)
{
    char buffer[16];
    char *stop;
    long value;
    uint32_t len = (uint32_t)(end - begin);

    if (!begin || !end || !out || !len || len >= sizeof(buffer)) return 0;
    memcpy(buffer, begin, len);
    buffer[len] = '\0';
    value = strtol(buffer, &stop, 10);
    if (stop == buffer || *stop) return 0;
    *out = (int32_t)value;
    return 1;
}

/* 返回 1=歌词行，2=offset 元数据，0=跳过。 */
static int lyric_parse_line(uint32_t *time, char *text, uint32_t size)
{
    char *p = s_lyric.line;
    char *end;
    int32_t offset;

    while (*p == ' ' || *p == '\t') p++;
    if (*p != '[') return 0;
    end = strchr(p, ']');
    if (!end) return 0;
    if ((uint32_t)(end - p) > 8u &&
        strncmp(p + 1, "offset:", 7u) == 0) {
        if (lyric_parse_offset(p + 8, end, &offset)) {
            s_lyric.offset_ms = offset;
            return 2;
        }
        return 0;
    }
    if (!lyric_parse_time(p + 1, end, time)) return 0;
    p = end + 1;
    /* 多时间标签只取第一个；PC 工具已展开重复时间行。 */
    while (*p == '[') {
        end = strchr(p, ']');
        if (!end) break;
        p = end + 1;
    }
    while (*p == ' ' || *p == '\t') p++;
    /* 带时间戳的空行用于结束上一句，不能当作无效行跳过。 */
    lyric_copy_text(text, p, size);
    return 1;
}

static int lyric_read_next(uint32_t *budget)
{
    uint32_t time;
    char text[APP_LYRIC_LINE_BYTES];
    int parsed;

    s_lyric.has_next = 0u;
    for (;;) {
        int line = lyric_read_line(budget);
        if (line <= 0) return line;
        parsed = lyric_parse_line(&time, text, sizeof(text));
        if (parsed == 2) continue;
        if (parsed != 1) continue;
        lyric_copy_text(s_lyric.next, text, sizeof(s_lyric.next));
        s_lyric.next_time = time;
        s_lyric.has_next = 1u;
        return 1;
    }
}

static void lyric_reset_stream(void)
{
    s_lyric.read_len = 0u;
    s_lyric.read_pos = 0u;
    s_lyric.line_len = 0u;
    s_lyric.file_offset = 0u;
    s_lyric.eof = 0u;
    s_lyric.read_error = ERR_OK;
    s_lyric.first_line = 1u;
    s_lyric.offset_ms = 0;
    s_lyric.has_next = 0u;
    s_lyric.has_current = 0u;
    s_lyric.current[0] = '\0';
    s_lyric.next[0] = '\0';
}

/* 同名优先，其次追加网页工具使用的“-歌词”。 */
static int lyric_try_name(uint32_t stem_len)
{
    static const char *const suffixes[] = { ".lrc", ".LRC", "-歌词.lrc", "-歌词.LRC" };
    uint32_t i;
    int rc;
    int missing = ERR_NOT_FOUND;

    for (i = 0u; i < sizeof(suffixes) / sizeof(suffixes[0]); i++) {
        if (stem_len + strlen(suffixes[i]) >= sizeof(s_lyric.path)) {
            missing = ERR_RANGE;
            continue;
        }
        strcpy(s_lyric.path + stem_len, suffixes[i]);
        rc = fs_svc_open(s_lyric.path, FS_MODE_READ, &s_lyric.fd);
        if (rc == ERR_OK) {
            s_lyric.open = 1u;
            return ERR_OK;
        }
        if (rc != ERR_FS_NOENT && rc != ERR_NOT_FOUND) return rc;
    }
    return missing;
}

/* 只替换歌名与歌手之间的分隔符，保留两者内部的空格和连字符。 */
static int lyric_try_pair(uint32_t prefix_len, const char *title, uint32_t title_len,
                          const char *artist, uint32_t artist_len)
{
    static const char *const separators[] = { "-", " ", " - " };
    uint32_t i, separator_len, stem_len;
    char *name = s_lyric.path + prefix_len;
    int rc;
    int missing = ERR_NOT_FOUND;

    while (title_len && *title == ' ') { title++; title_len--; }
    while (title_len && title[title_len - 1u] == ' ') title_len--;
    while (artist_len && *artist == ' ') { artist++; artist_len--; }
    while (artist_len && artist[artist_len - 1u] == ' ') artist_len--;
    if (!title_len || !artist_len) return ERR_NOT_FOUND;
    /* 标签不能改变音频所在目录或盘符。 */
    if (memchr(title, '/', title_len) || memchr(title, '\\', title_len) ||
        memchr(title, ':', title_len) || memchr(artist, '/', artist_len) ||
        memchr(artist, '\\', artist_len) || memchr(artist, ':', artist_len)) return ERR_NOT_FOUND;

    for (i = 0u; i < sizeof(separators) / sizeof(separators[0]); i++) {
        separator_len = (uint32_t)strlen(separators[i]);
        stem_len = prefix_len + title_len + separator_len + artist_len;
        if (stem_len + sizeof(".lrc") > sizeof(s_lyric.path)) {
            missing = ERR_RANGE;
            continue;
        }
        memcpy(name, title, title_len);
        memcpy(name + title_len, separators[i], separator_len);
        memcpy(name + title_len + separator_len, artist, artist_len);
        rc = lyric_try_name(stem_len);
        if (rc == ERR_RANGE) missing = ERR_RANGE;
        else if (rc != ERR_NOT_FOUND) return rc;
    }
    return missing;
}

/* 替换现有歌词流，并在首轮预算内预读首句。 */
int app_lyric_open(const char *audio_path, const char *title, const char *artist)
{
    const char *name, *dot, *end, *split = NULL, *p;
    uint32_t len, prefix_len, stem_len;
    uint32_t budget = LYRIC_STEP_BYTES;
    int rc;

    app_lyric_close();
    if (!audio_path) return ERR_PARAM;
    len = (uint32_t)strlen(audio_path);
    if (!len || len >= sizeof(s_lyric.path)) return ERR_RANGE;
    memcpy(s_lyric.path, audio_path, len + 1u);
    s_lyric.revision_valid = fs_svc_get_revision(audio_path, &s_lyric.revision) == ERR_OK;
    name = fs_svc_path_name(audio_path);
    prefix_len = (uint32_t)(name - audio_path);
    dot = strrchr(name, '.');
    end = dot ? dot : audio_path + len;
    stem_len = (uint32_t)(end - audio_path);
    if (stem_len + sizeof(".lrc") > sizeof(s_lyric.path)) return ERR_RANGE;

    rc = lyric_try_name(stem_len);
    if (rc == ERR_NOT_FOUND || rc == ERR_RANGE) {
        /* 文件名先按最后一个连字符拆分，没有连字符时按最后一个空格。 */
        for (p = name; p < end; p++) if (*p == '-') split = p;
        if (!split) {
            for (p = name; p < end; p++) if (*p == ' ') split = p;
        }
        if (split) {
            int result = lyric_try_pair(prefix_len, name, (uint32_t)(split - name),
                                       split + 1, (uint32_t)(end - split - 1));
            if (result != ERR_NOT_FOUND) rc = result;
        }
    }
    if ((rc == ERR_NOT_FOUND || rc == ERR_RANGE) && title && artist) {
        int result = lyric_try_pair(prefix_len, title, (uint32_t)strlen(title),
                                   artist, (uint32_t)strlen(artist));
        if (result != ERR_NOT_FOUND) rc = result;
    }
    if (rc != ERR_OK) {
        s_lyric.path[0] = '\0';
        return rc;
    }

    lyric_reset_stream();
    rc = lyric_read_next(&budget);
    if (rc == ERR_AGAIN) return rc;
    if (rc == 0 || s_lyric.read_error != ERR_OK) {
        rc = s_lyric.read_error != ERR_OK ? s_lyric.read_error : ERR_FRAME;
        app_lyric_close();
        return rc;
    }
    return ERR_OK;
}

/* 释放句柄并丢弃续读位置。 */
void app_lyric_close(void)
{
    if (s_lyric.open) {
        fs_svc_close(s_lyric.fd);
        s_lyric.open = 0u;
    }
    s_lyric.fd = 0u;
    s_lyric.suspended = 0u;
    s_lyric.revision_valid = 0u;
    s_lyric.path[0] = '\0';
    s_lyric.has_next = 0u;
    s_lyric.has_current = 0u;
    s_lyric.current[0] = '\0';
    s_lyric.next[0] = '\0';
    s_lyric.read_len = 0u;
    s_lyric.read_pos = 0u;
}

/* 释放句柄，保留未解析的缓冲字节。 */
int app_lyric_suspend(void)
{
    int rc;

    if (!s_lyric.open) return ERR_NOT_READY;
    rc = fs_svc_close(s_lyric.fd);
    s_lyric.open = 0u;
    s_lyric.suspended = rc == ERR_OK && s_lyric.revision_valid;
    if (rc != ERR_OK) return rc;
    return s_lyric.suspended ? ERR_OK : ERR_NOT_READY;
}

/* 按保存的文件游标续读，已有缓冲先于新读入的字节解析。 */
int app_lyric_resume(void)
{
    uint32_t revision;
    int rc;

    if (!s_lyric.suspended) return ERR_NOT_READY;
    rc = fs_svc_get_revision(s_lyric.path, &revision);
    if (rc != ERR_OK) return rc;
    if (revision != s_lyric.revision) return ERR_NOT_READY;
    rc = fs_svc_open(s_lyric.path, FS_MODE_READ, &s_lyric.fd);
    if (rc != ERR_OK) return rc;
    s_lyric.open = 1u;
    s_lyric.suspended = 0u;
    rc = fs_svc_seek(s_lyric.fd, s_lyric.file_offset);
    if (rc != ERR_OK) app_lyric_close();
    return rc;
}

/* 大跨度定位可跨多个 UI 周期完成。 */
int app_lyric_update(uint32_t position_ms, uint8_t *changed)
{
    int64_t effective;
    uint32_t budget = LYRIC_STEP_BYTES;
    uint8_t did_change = 0u;

    if (!s_lyric.open) return ERR_NOT_READY;
    if (changed) *changed = 0u;
    effective = (int64_t)position_ms + s_lyric.offset_ms;
    if (effective < 0) effective = 0;
    if (s_lyric.has_current && effective < (int64_t)s_lyric.current_time) {
        int rc = fs_svc_seek(s_lyric.fd, 0u);
        if (rc != ERR_OK) return rc;
        lyric_reset_stream();
        did_change = 1u;
    }
    for (;;) {
        if (!s_lyric.has_next && !s_lyric.eof && lyric_read_next(&budget) == ERR_AGAIN) {
            if (changed) *changed = did_change;
            return ERR_AGAIN;
        }
        if (!s_lyric.has_next || (int64_t)s_lyric.next_time > effective) break;
        lyric_copy_text(s_lyric.current, s_lyric.next, sizeof(s_lyric.current));
        s_lyric.current_time = s_lyric.next_time;
        s_lyric.has_current = 1u;
        did_change = 1u;
        s_lyric.has_next = 0u;
    }
    if (changed) *changed = did_change;
    if (s_lyric.read_error != ERR_OK) return s_lyric.read_error;
    if (s_lyric.eof && !s_lyric.has_current && !s_lyric.has_next) return ERR_FRAME;
    return ERR_OK;
}

/* 返回解析器当前选中的文本。 */
const char *app_lyric_current(void)
{
    return s_lyric.has_current ? s_lyric.current : "";
}

/* 查询已预读的下一句。 */
const char *app_lyric_next(void)
{
    return s_lyric.has_next ? s_lyric.next : "";
}

/* 以选句使用的时间轴计算本句进度，不推进文件游标。 */
int app_lyric_get_timing(uint32_t position_ms, app_lyric_timing_t *timing)
{
    int64_t elapsed;

    if (!timing) return ERR_PARAM;
    if (!s_lyric.open) return ERR_NOT_READY;
    if (s_lyric.read_error != ERR_OK) return s_lyric.read_error;
    if (!s_lyric.has_current) return ERR_NOT_READY;
    elapsed = (int64_t)position_ms + s_lyric.offset_ms - (int64_t)s_lyric.current_time;
    if (elapsed < 0) elapsed = 0;
    if (elapsed > (int64_t)UINT32_MAX) elapsed = UINT32_MAX;
    timing->elapsed_ms = (uint32_t)elapsed;
    timing->duration_ms = s_lyric.has_next && s_lyric.next_time > s_lyric.current_time ?
                          s_lyric.next_time - s_lyric.current_time : 0u;
    return ERR_OK;
}
