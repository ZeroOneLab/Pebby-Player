/**
 * @file    app_lyric.c
 * @brief   按播放位置流式读取同名 LRC，只保留当前/下一行
 *
 * 不整文件载入：文件保持打开，播放跨过时间戳时再读后续行。
 * 回退或重新定位时从文件头重扫；正常前进只消耗下一行。
 */

#include "app_lyric.h"

#include <stdlib.h>
#include <string.h>

#include "error_code.h"
#include "fs_svc.h"

#define LOG_TAG "app_lyric"
#include "log_svc.h"

#define LYRIC_PATH_BYTES  128u
#define LYRIC_READ_BYTES  64u
#define LYRIC_RAW_BYTES   (APP_LYRIC_LINE_BYTES + 32u)

typedef struct {
    uint8_t fd;
    uint8_t open;
    uint8_t eof;
    uint8_t first_line;
    uint8_t io_error;
    char path[LYRIC_PATH_BYTES];
    uint8_t read_buf[LYRIC_READ_BYTES];
    uint16_t read_len;
    uint16_t read_pos;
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
        /* 不要截断 UTF-8 多字节序列。 */
        while (len && ((uint8_t)src[len] & 0xC0u) == 0x80u) len--;
        if (len && ((uint8_t)src[len] & 0x80u)) len--;
    }
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static int lyric_getc(void)
{
    uint32_t got = 0u;
    int rc;

    if (!s_lyric.open) return -1;
    if (s_lyric.read_pos >= s_lyric.read_len) {
        rc = fs_svc_read(s_lyric.fd, s_lyric.read_buf, sizeof(s_lyric.read_buf), &got);
        if (rc != ERR_OK) {
            s_lyric.io_error = 1u;
            s_lyric.eof = 1u;
            return -1;
        }
        if (!got) {
            s_lyric.eof = 1u;
            return -1;
        }
        s_lyric.read_len = (uint16_t)got;
        s_lyric.read_pos = 0u;
    }
    return s_lyric.read_buf[s_lyric.read_pos++];
}

/* 读取一行，去掉 CR/LF；超长部分丢弃，保证静态缓冲不溢出。 */
static int lyric_read_line(void)
{
    uint16_t len = 0u;
    int ch;

    if (!s_lyric.open) return 0;
    for (;;) {
        ch = lyric_getc();
        if (ch < 0 || ch == '\n') break;
        if (ch == '\r') continue;
        if (len < sizeof(s_lyric.line) - 1u) s_lyric.line[len++] = (char)ch;
    }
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

/* 读到下一条有效歌词；offset 在首行前生效。 */
static int lyric_read_next(void)
{
    uint32_t time;
    char text[APP_LYRIC_LINE_BYTES];
    int parsed;

    while (lyric_read_line()) {
        parsed = lyric_parse_line(&time, text, sizeof(text));
        if (parsed == 2) continue;
        if (parsed != 1) continue;
        lyric_copy_text(s_lyric.next, text, sizeof(s_lyric.next));
        s_lyric.next_time = time;
        s_lyric.has_next = 1u;
        return 1;
    }
    s_lyric.has_next = 0u;
    return 0;
}

static void lyric_reset_stream(void)
{
    s_lyric.read_len = 0u;
    s_lyric.read_pos = 0u;
    s_lyric.eof = 0u;
    s_lyric.io_error = 0u;
    s_lyric.first_line = 1u;
    s_lyric.offset_ms = 0;
    s_lyric.has_next = 0u;
    s_lyric.has_current = 0u;
    s_lyric.current[0] = '\0';
    s_lyric.next[0] = '\0';
}

static int lyric_try_path(const char *path)
{
    int rc;

    rc = fs_svc_open(path, FS_MODE_READ, &s_lyric.fd);
    if (rc != ERR_OK) return rc;
    s_lyric.open = 1u;
    return ERR_OK;
}

static int lyric_rewind(uint32_t position, uint8_t *changed)
{
    int rc;

    if (!s_lyric.open) return ERR_NOT_READY;
    rc = fs_svc_seek(s_lyric.fd, 0u);
    if (rc != ERR_OK) return ERR_IO;
    lyric_reset_stream();
    /* 回到首句之前也要通知 UI 清除旧文本。 */
    if (changed) *changed = 1u;
    if (!lyric_read_next()) {
        return s_lyric.io_error ? ERR_IO : ERR_FRAME;
    }
    while (s_lyric.has_next && s_lyric.next_time <= position) {
        lyric_copy_text(s_lyric.current, s_lyric.next, sizeof(s_lyric.current));
        s_lyric.current_time = s_lyric.next_time;
        s_lyric.has_current = 1u;
        if (changed) *changed = 1u;
        if (!lyric_read_next()) break;
    }
    return s_lyric.io_error ? ERR_IO : ERR_OK;
}

int app_lyric_open(const char *audio_path)
{
    char *dot;
    char *extension;
    uint32_t len;
    int rc;

    app_lyric_close();
    if (!audio_path) return ERR_PARAM;
    len = (uint32_t)strlen(audio_path);
    if (!len || len >= sizeof(s_lyric.path)) return ERR_RANGE;
    memcpy(s_lyric.path, audio_path, len + 1u);
    dot = strrchr(s_lyric.path, '.');
    if (!dot || strchr(dot, '/') || strchr(dot, '\\')) {
        if (len + 4u >= sizeof(s_lyric.path)) return ERR_RANGE;
        extension = s_lyric.path + len;
    } else {
        extension = dot;
    }
    if ((uint32_t)(extension - s_lyric.path) + 4u >= sizeof(s_lyric.path)) return ERR_RANGE;
    strcpy(extension, ".lrc");
    rc = lyric_try_path(s_lyric.path);
    if (rc != ERR_OK) {
        strcpy(extension, ".LRC");
        rc = lyric_try_path(s_lyric.path);
    }
    if (rc != ERR_OK) {
        s_lyric.path[0] = '\0';
        return (rc == ERR_FS_NOENT || rc == ERR_NOT_FOUND) ? ERR_NOT_FOUND : rc;
    }

    lyric_reset_stream();
    if (!lyric_read_next()) {
        rc = s_lyric.io_error ? ERR_IO : ERR_FRAME;
        app_lyric_close();
        return rc;
    }
    return ERR_OK;
}

void app_lyric_close(void)
{
    if (s_lyric.open) {
        fs_svc_close(s_lyric.fd);
        s_lyric.open = 0u;
    }
    s_lyric.fd = 0u;
    s_lyric.path[0] = '\0';
    s_lyric.has_next = 0u;
    s_lyric.has_current = 0u;
    s_lyric.current[0] = '\0';
    s_lyric.next[0] = '\0';
    s_lyric.read_len = 0u;
    s_lyric.read_pos = 0u;
}

int app_lyric_update(uint32_t position_ms, uint8_t *changed)
{
    int64_t effective;
    uint8_t did_change = 0u;

    if (!s_lyric.open) return ERR_NOT_READY;
    if (changed) *changed = 0u;
    effective = (int64_t)position_ms + s_lyric.offset_ms;
    if (effective < 0) effective = 0;
    if (s_lyric.has_current && effective < (int64_t)s_lyric.current_time) {
        return lyric_rewind((uint32_t)effective, changed);
    }
    while (s_lyric.has_next && (int64_t)s_lyric.next_time <= effective) {
        lyric_copy_text(s_lyric.current, s_lyric.next, sizeof(s_lyric.current));
        s_lyric.current_time = s_lyric.next_time;
        s_lyric.has_current = 1u;
        did_change = 1u;
        if (!lyric_read_next()) break;
    }
    if (changed) *changed = did_change;
    return s_lyric.io_error ? ERR_IO : ERR_OK;
}

const char *app_lyric_current(void)
{
    return s_lyric.has_current ? s_lyric.current : "";
}

/* 预读行由更新过程维护，查询不移动文件游标。 */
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
    if (s_lyric.io_error) return ERR_IO;
    if (!s_lyric.has_current) return ERR_NOT_READY;
    elapsed = (int64_t)position_ms + s_lyric.offset_ms - (int64_t)s_lyric.current_time;
    if (elapsed < 0) elapsed = 0;
    if (elapsed > (int64_t)UINT32_MAX) elapsed = UINT32_MAX;
    timing->elapsed_ms = (uint32_t)elapsed;
    timing->duration_ms = s_lyric.has_next && s_lyric.next_time > s_lyric.current_time ?
                          s_lyric.next_time - s_lyric.current_time : 0u;
    return ERR_OK;
}
