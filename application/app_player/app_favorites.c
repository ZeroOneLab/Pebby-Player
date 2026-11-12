/**
 * @file    app_favorites.c
 * @brief   带校验的收藏追加记录与双文件整理
 */

#include "app_favorites.h"

#include <string.h>

#include "app_config.h"
#include "error_code.h"
#include "fs_svc.h"
#include "os_svc.h"

#if APP_PLAYER_EN

#define FAVORITE_PATH_BYTES 128u
#define FAVORITE_HEADER_BYTES 16u
#define FAVORITE_RECORD_BYTES 136u
#define FAVORITE_COMPACT_RECORDS 384u
#define FAVORITE_RETRY_MS 60000u
#define FAVORITE_ADD UINT32_MAX

/* 头部：8 字节标识、LE32 代次、LE32 CRC；记录：LE32 引用、路径、LE32 CRC。 */
static const uint8_t s_magic[8] = {'P', 'B', 'F', 'A', 'V', '0', '1', 0};
static const char *const s_files[2] = {
    APP_SD_MUSIC_DIR "/FAV0.DAT", APP_SD_MUSIC_DIR "/FAV1.DAT"
};
static os_mutex_handle_t s_mutex;
static uint16_t s_index[APP_FAVORITES_MAX];
static char s_request_path[FAVORITE_PATH_BYTES];
static uint32_t s_generation;
static uint32_t s_sequence;
static uint32_t s_request_generation;
static uint32_t s_retry_ms;
static uint16_t s_count;
static uint16_t s_records;
static uint8_t s_file;
static uint8_t s_loaded;
static uint8_t s_request; /**< 0 空闲、1 待处理、2 结果待领取 */
static uint8_t s_selected;
static int s_result;

static uint32_t favorite_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
           (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void favorite_put_u32(uint8_t *p, uint32_t value)
{
    uint32_t i;
    for (i = 0u; i < 4u; i++) p[i] = (uint8_t)(value >> (i * 8u));
}

static uint32_t favorite_crc(const uint8_t *p, uint32_t size)
{
    uint32_t crc = UINT32_MAX, i;

    while (size--) {
        crc ^= *p++;
        for (i = 0u; i < 8u; i++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

static uint32_t favorite_offset(uint16_t record)
{
    return FAVORITE_HEADER_BYTES + (uint32_t)record * FAVORITE_RECORD_BYTES;
}

static uint8_t favorite_path_valid(const char *path)
{
    size_t prefix = sizeof(APP_SD0_DRIVE) - 1u;
    return path && strlen(path) < FAVORITE_PATH_BYTES &&
           strncmp(path, APP_SD0_DRIVE, prefix) == 0 &&
           path[prefix] == '/' && path[prefix + 1u] != '\0';
}

static uint8_t favorite_same_path(const char *a, const char *b)
{
    while (*a && *b) {
        uint8_t left = (uint8_t)*a++, right = (uint8_t)*b++;
        if (left >= 'A' && left <= 'Z') left += 'a' - 'A';
        if (right >= 'A' && right <= 'Z') right += 'a' - 'A';
        if (left != right) return 0u;
    }
    return (uint8_t)(*a == *b);
}

static int favorite_header(uint8_t file, uint32_t *sequence, uint8_t *buffer)
{
    uint32_t got;
    int rc = fs_svc_read_at(s_files[file], s_generation, 0u,
                            buffer, FAVORITE_HEADER_BYTES, &got);

    /* 首次使用尚未建立收藏目录，按空收藏处理。 */
    if (rc == ERR_FS_NOENT) return ERR_NOT_FOUND;
    if (rc != ERR_OK) return rc;
    if (got != FAVORITE_HEADER_BYTES || memcmp(buffer, s_magic, sizeof(s_magic)) ||
        favorite_u32(buffer + 12u) != favorite_crc(buffer, 12u)) return ERR_FS_CORRUPT;
    *sequence = favorite_u32(buffer + 8u);
    return *sequence ? ERR_OK : ERR_FS_CORRUPT;
}

static void favorite_make_header(uint32_t sequence, uint8_t *buffer)
{
    memcpy(buffer, s_magic, sizeof(s_magic));
    favorite_put_u32(buffer + 8u, sequence);
    favorite_put_u32(buffer + 12u, favorite_crc(buffer, 12u));
}

/* 扫描只恢复编号索引；最后一条短写或 CRC 错误留给下次追加覆盖。 */
static int favorite_load(uint8_t *buffer)
{
    uint32_t sequences[2] = {0u, 0u}, got, reference;
    int results[2], rc;
    uint16_t i;

    s_count = 0u;
    s_records = 0u;
    results[0] = favorite_header(0u, &sequences[0], buffer);
    results[1] = favorite_header(1u, &sequences[1], buffer);
    for (i = 0u; i < 2u; i++) {
        if (results[i] != ERR_OK && results[i] != ERR_NOT_FOUND &&
            results[i] != ERR_FS_CORRUPT) return results[i];
    }
    if (results[0] == ERR_NOT_FOUND && results[1] == ERR_NOT_FOUND) {
        s_file = 0u;
        s_sequence = 0u;
        return ERR_OK;
    }
    if (results[0] != ERR_OK && results[1] != ERR_OK) return ERR_FS_CORRUPT;
    s_file = results[1] == ERR_OK &&
             (results[0] != ERR_OK || sequences[1] > sequences[0]) ? 1u : 0u;
    s_sequence = sequences[s_file];
    for (;;) {
        rc = fs_svc_read_at(s_files[s_file], s_generation, favorite_offset(s_records),
                            buffer, FAVORITE_RECORD_BYTES, &got);
        if (rc != ERR_OK) return rc;
        if (got < FAVORITE_RECORD_BYTES) return ERR_OK;
        if (favorite_u32(buffer + 132u) != favorite_crc(buffer, 132u)) {
            rc = fs_svc_read_at(s_files[s_file], s_generation,
                                favorite_offset(s_records) + FAVORITE_RECORD_BYTES,
                                buffer, 1u, &got);
            return rc == ERR_OK && got ? ERR_FS_CORRUPT : rc;
        }
        if (s_records == APP_FAVORITES_NONE) return ERR_FULL;
        reference = favorite_u32(buffer);
        if (reference == FAVORITE_ADD) {
            if (!memchr(buffer + 4u, 0, FAVORITE_PATH_BYTES) ||
                !favorite_path_valid((const char *)buffer + 4u)) return ERR_FS_CORRUPT;
            if (s_count == APP_FAVORITES_MAX) return ERR_FULL;
            s_index[s_count++] = s_records;
        } else {
            if (reference >= s_records) return ERR_FS_CORRUPT;
            for (i = 0u; i < s_count && s_index[i] != reference; i++) {}
            if (i < s_count) {
                memmove(s_index + i, s_index + i + 1u,
                        (s_count - i - 1u) * sizeof(s_index[0]));
                s_count--;
            }
        }
        s_records++;
    }
}

/* 所有入口先锁收藏，再短时锁文件；不从此模块反向调用播放器或卷服务。 */
static int favorite_ready(uint8_t *buffer)
{
    uint32_t generation;
    int rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);

    if (rc != ERR_OK) { s_loaded = 0u; return rc; }
    if (s_loaded && generation == s_generation) return ERR_OK;
    s_generation = generation;
    s_loaded = 0u;
    rc = favorite_load(buffer);
    if (rc == ERR_OK) s_loaded = 1u;
    else s_count = 0u;
    return rc;
}

static int favorite_lock(void)
{
    if (!s_mutex) return ERR_NOT_READY;
    return os_svc_mutex_lock(s_mutex, OS_WAIT_FOREVER);
}

static int favorite_read(uint16_t record, uint8_t *buffer)
{
    uint32_t got;
    int rc = fs_svc_read_at(s_files[s_file], s_generation, favorite_offset(record),
                            buffer, FAVORITE_RECORD_BYTES, &got);

    if (rc != ERR_OK) return rc;
    if (got != FAVORITE_RECORD_BYTES || favorite_u32(buffer) != FAVORITE_ADD ||
        favorite_u32(buffer + 132u) != favorite_crc(buffer, 132u) ||
        !memchr(buffer + 4u, 0, FAVORITE_PATH_BYTES)) return ERR_FS_CORRUPT;
    return ERR_OK;
}

static int favorite_find(const char *path, uint16_t *index, uint8_t *buffer)
{
    uint16_t i;
    int rc;

    for (i = 0u; i < s_count; i++) {
        rc = favorite_read(s_index[i], buffer);
        if (rc != ERR_OK) return rc;
        if (favorite_same_path(path, (const char *)buffer + 4u)) {
            *index = i;
            return ERR_OK;
        }
    }
    return ERR_NOT_FOUND;
}

/* 初始化只分配互斥锁；索引固定有界，临时记录复用调用任务的栈，不缓存全部路径。 */
int app_favorites_init(void)
{
    if (!s_mutex) s_mutex = os_svc_mutex_create();
    return s_mutex ? ERR_OK : ERR_NO_MEM;
}

/* 数量查询的合法零值与介质错误明确区分。 */
int app_favorites_count(uint16_t *count)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    int rc;
    if (!count) return ERR_PARAM;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    rc = favorite_ready(buffer);
    if (rc == ERR_OK) *count = s_count;
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* 仅复制一条完整路径，调用方不保留内部记录缓冲区。 */
int app_favorites_get(uint16_t index, char *path, uint32_t size, uint16_t *record)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    int rc;
    if (!path || !size) return ERR_PARAM;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    rc = favorite_ready(buffer);
    if (rc == ERR_OK && (!index || index > s_count)) rc = ERR_RANGE;
    if (rc == ERR_OK) rc = favorite_read(s_index[index - 1u], buffer);
    if (rc == ERR_OK) {
        if (strlen((const char *)buffer + 4u) >= size) rc = ERR_RANGE;
        else {
            strcpy(path, (const char *)buffer + 4u);
            if (record) *record = s_index[index - 1u];
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* 完整路径去重，中文 UTF-8 字节保持原样。 */
int app_favorites_find(const char *path, uint16_t *index, uint16_t *record)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    uint16_t found;
    int rc;
    if (!favorite_path_valid(path)) return ERR_PARAM;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    rc = favorite_ready(buffer);
    if (rc == ERR_OK) rc = favorite_find(path, &found, buffer);
    if (rc == ERR_OK) {
        if (index) *index = found + 1u;
        if (record) *record = s_index[found];
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* 索引按追加位置递增；移除当前项后仍能按编号找到邻项。 */
int app_favorites_adjacent(uint16_t current, int direction, uint8_t wrap,
                            char *path, uint16_t *record)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    uint16_t i;
    int rc;
    if (!path || !record) return ERR_PARAM;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    rc = favorite_ready(buffer);
    if (rc == ERR_OK) {
        if (direction < 0) {
            for (i = s_count; i > 0u && s_index[i - 1u] >= current; i--) {}
            i = i ? i - 1u : wrap && s_count ? s_count - 1u : s_count;
        } else {
            for (i = 0u; i < s_count && (direction ? s_index[i] <= current :
                 s_index[i] != current); i++) {}
            if (i == s_count && wrap && direction) i = 0u;
        }
        if (i >= s_count) rc = ERR_EMPTY;
        else {
            rc = favorite_read(s_index[i], buffer);
            if (rc == ERR_OK) {
                strcpy(path, (const char *)buffer + 4u);
                *record = s_index[i];
            }
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* 请求在识别按键时绑定挂载编号，卡更换后不重放到新卡。 */
int app_favorites_request(const char *path)
{
    int rc;
    if (!favorite_path_valid(path)) return ERR_RANGE;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    if (s_request) rc = ERR_BUSY;
    else {
        rc = fs_svc_get_generation(APP_SD0_DRIVE, &s_request_generation);
        if (rc == ERR_OK) {
            strcpy(s_request_path, path);
            s_request = 1u;
        }
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

static int favorite_toggle(uint8_t *buffer)
{
    uint16_t found = 0u;
    int rc = favorite_ready(buffer);

    if (rc != ERR_OK) return rc;
    if (s_generation != s_request_generation) return ERR_NOT_READY;
    rc = favorite_find(s_request_path, &found, buffer);
    if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
    s_selected = rc == ERR_NOT_FOUND;
    if (s_selected && s_count == APP_FAVORITES_MAX) return ERR_FULL;
    if (s_records == APP_FAVORITES_NONE) return ERR_FULL;
    if (!s_sequence) {
        rc = fs_svc_mkdir(APP_SD_SYSTEM_DIR, s_generation);
        if (rc == ERR_OK) rc = fs_svc_mkdir(APP_SD_MUSIC_DIR, s_generation);
        if (rc != ERR_OK) return rc;
        favorite_make_header(1u, buffer);
        rc = fs_svc_write_at(s_files[s_file], s_generation, 0u,
                             buffer, FAVORITE_HEADER_BYTES, 1u);
        if (rc != ERR_OK) return rc;
        s_sequence = 1u;
    }
    memset(buffer, 0, FAVORITE_RECORD_BYTES);
    favorite_put_u32(buffer, s_selected ? FAVORITE_ADD : s_index[found]);
    if (s_selected) strcpy((char *)buffer + 4u, s_request_path);
    favorite_put_u32(buffer + 132u, favorite_crc(buffer, 132u));
    rc = fs_svc_write_at(s_files[s_file], s_generation, favorite_offset(s_records),
                         buffer, FAVORITE_RECORD_BYTES, 1u);
    if (rc != ERR_OK) { s_loaded = 0u; return rc; }
    if (s_selected) s_index[s_count++] = s_records;
    else {
        memmove(s_index + found, s_index + found + 1u,
                (s_count - found - 1u) * sizeof(s_index[0]));
        s_count--;
    }
    s_records++;
    return ERR_OK;
}

/* 处理一项请求后保留结果，UI 领取前拒绝下一项。 */
void app_favorites_update(void)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    if (favorite_lock() != ERR_OK) return;
    if (s_request == 1u) {
        s_result = favorite_toggle(buffer);
        s_request = 2u;
    }
    os_svc_mutex_unlock(s_mutex);
}

/* 完成结果仅领取一次，失败时 selected 不表示已落盘状态。 */
int app_favorites_result(uint8_t *selected, int *result)
{
    int rc;
    if (!selected || !result) return ERR_PARAM;
    rc = favorite_lock();
    if (rc != ERR_OK) return rc;
    if (s_request != 2u) rc = ERR_AGAIN;
    else {
        *selected = s_selected;
        *result = s_result;
        s_request = 0u;
    }
    os_svc_mutex_unlock(s_mutex);
    return rc;
}

/* 新文件先写无效头，完整复制后最后提交更高代次；旧文件始终保留。 */
void app_favorites_compact(void)
{
    uint8_t buffer[FAVORITE_RECORD_BYTES];
    uint16_t i;
    uint8_t target;
    uint32_t now = os_svc_get_tick_ms();
    int rc;

    if (favorite_lock() != ERR_OK) return;
    if (!s_loaded || s_request || s_records < FAVORITE_COMPACT_RECORDS ||
        (s_retry_ms && (uint32_t)(now - s_retry_ms) < FAVORITE_RETRY_MS)) {
        os_svc_mutex_unlock(s_mutex);
        return;
    }
    rc = favorite_ready(buffer);
    if (rc == ERR_OK && s_records < FAVORITE_COMPACT_RECORDS) {
        os_svc_mutex_unlock(s_mutex);
        return;
    }
    if (rc == ERR_OK && s_sequence == UINT32_MAX) rc = ERR_RANGE;
    target = (uint8_t)(s_file ^ 1u);
    if (rc == ERR_OK) {
        memset(buffer, 0, FAVORITE_HEADER_BYTES);
        rc = fs_svc_write_at(s_files[target], s_generation, 0u,
                             buffer, FAVORITE_HEADER_BYTES, 1u);
    }
    for (i = 0u; rc == ERR_OK && i < s_count; i++) {
        rc = favorite_read(s_index[i], buffer);
        if (rc == ERR_OK)
            rc = fs_svc_write_at(s_files[target], s_generation, favorite_offset(i),
                                 buffer, FAVORITE_RECORD_BYTES, 1u);
        os_svc_task_delay(1u);
    }
    if (rc == ERR_OK) {
        favorite_make_header(s_sequence + 1u, buffer);
        rc = fs_svc_write_at(s_files[target], s_generation, 0u,
                             buffer, FAVORITE_HEADER_BYTES, 0u);
    }
    if (rc == ERR_OK) {
        s_file = target;
        s_sequence++;
        s_records = s_count;
        for (i = 0u; i < s_count; i++) s_index[i] = i;
        s_retry_ms = 0u;
    } else s_retry_ms = now ? now : 1u;
    os_svc_mutex_unlock(s_mutex);
}

#endif /* APP_PLAYER_EN */
