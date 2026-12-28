/**
 * @file    app_player.c
 * @brief   SD 卡音频播放与曲目切换
 */

#include "app_player.h"

#include <string.h>

#include "common.h"
#include "error_code.h"
#include "app_config.h"
#include "app_player_scan.h"
#include "app_favorites.h"
#include "app_settings_player.h"
#include "audio_svc.h"
#include "event_svc.h"
#include "event_types.h"
#include "fs_svc.h"
#include "fs_vol_svc.h"
#define LOG_TAG "app_player"
#include "log_svc.h"
#include "os_svc.h"

#if APP_PLAYER_EN

#define PLAYER_HISTORY_COUNT 3u

typedef struct {
    char path[APP_MUSIC_PATH_BYTES]; /**< 当前会话独占的路径 */
    uint8_t fd;                /**< 文件描述符 */
    uint8_t opened;            /**< 文件已打开 */
    volatile uint8_t removed;  /**< 介质移除请求 */
    uint8_t card_removed;      /**< 已确认物理拔卡，受快照锁保护 */
} player_source_t;

/* 显式换曲只在播放或暂停时提交；坏曲查找只在音频停下后执行。 */
static char s_transition_path[APP_MUSIC_PATH_BYTES];  /**< 待切换路径或连续失败的首曲 */
static uint8_t s_replace_pending;
static player_source_t s_source;                 /**< 文件数据源 */
static app_player_snapshot_t s_snapshot;          /**< 业务状态副本 */
static app_player_failure_t s_failure;
static audio_dev_base_t *s_dev;                   /**< 注入的输出设备 */
static char s_drive[4];                          /**< 注入的盘符 */
static volatile uint8_t s_busy;                   /**< 会话尚未释放 */
static volatile uint8_t s_cancel;                 /**< 停止整个播放序列 */
enum { PLAYER_STOP_NONE, PLAYER_STOP_PENDING, PLAYER_STOP_READY };
static uint8_t s_stop_state;
static int s_stop_result;
static int8_t s_direction;                      /**< 待执行的切歌方向 */
static uint8_t s_auto_advance;                   /**< 当前曲目由自动连播选中 */
static uint8_t s_playlist_id = APP_PLAYLIST_NONE;
static uint8_t s_pending_playlist;
static uint16_t s_playlist_record;
static uint16_t s_pending_record;
static uint16_t s_playlist_failures;             /**< 连续错误最多检查一轮歌单 */
static app_player_mode_t s_skip_mode;
static app_player_scope_t s_skip_scope;
static uint32_t s_track_id;                      /**< 每次建立新曲目递增 */
static app_player_mode_t s_mode = (app_player_mode_t)APP_PLAYER_MODE_DEFAULT;
static app_player_scope_t s_scope = (app_player_scope_t)APP_PLAYER_SCOPE_DEFAULT;
static uint8_t s_display_flags = APP_PLAYER_DISPLAY_DEFAULT;
static int16_t s_lyric_offset_ms;
static uint32_t s_random = 0x6D2B79F5u;          /**< 仅解码任务使用的选曲伪随机状态 */
static os_mutex_handle_t s_snapshot_mutex;       /**< 任务间保护业务状态 */
static uint8_t s_initialized;                     /**< 业务模块已初始化 */
/* 静态路径记录避免在解码缓冲之间分配小块堆；由快照锁保护。 */
static char s_history[PLAYER_HISTORY_COUNT][APP_MUSIC_PATH_BYTES];
static uint8_t s_history_count;
static uint8_t s_history_size;
static uint32_t s_history_revision;               /**< 清空代次，用于拒绝扫描期间过期的历史写入 */
static int8_t s_history_direction;                /**< 解码失败时沿历史继续查找的方向 */
static uint8_t s_track_started;                   /**< 仅真正开始播放的曲目可进入历史 */

/* 一次性定时；开始播放后按实际经过时间计时，换歌不重置。 */
static struct {
    uint32_t start_ms;
    uint16_t minutes;
    uint8_t running;
    uint8_t finish_track;
} s_stop_timer;
static uint8_t s_timed_stop;

int app_player_hold_idle(void)
{
    if (!s_initialized) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_snapshot_mutex, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    if (!s_busy) return ERR_OK;
    (void)os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_BUSY;
}

void app_player_release_idle(void)
{
    (void)os_svc_mutex_unlock(s_snapshot_mutex);
}

uint8_t app_player_take_timed_stop(void)
{
    uint8_t expired;

    if (app_player_hold_idle() != ERR_OK) return 0u;
    expired = s_timed_stop;
    s_timed_stop = 0u;
    app_player_release_idle();
    return expired;
}

/* 累计已提交的音频进度；定位和新曲重建基线，不把跳转距离计入。 */
static struct {
    uint32_t seconds;
    uint32_t position_ms;
    uint16_t remainder_ms;
    uint8_t tracking;
    uint8_t dirty;
    uint8_t save_pending;
} s_listening;

/* 调用方持有快照锁；保留不足一秒部分，累计上限饱和而不回绕。 */
static void player_listening_sync(void)
{
    uint32_t position, delta, seconds, remainder;

    if (!s_listening.tracking || s_snapshot.seeking) return;
    if (audio_svc_get_position(&position) != ERR_OK) return;
    if (position >= s_listening.position_ms) {
        delta = position - s_listening.position_ms;
        remainder = s_listening.remainder_ms + delta % 1000u;
        seconds = delta / 1000u + remainder / 1000u;
        s_listening.remainder_ms = (uint16_t)(remainder % 1000u);
        if (seconds && s_listening.seconds != UINT32_MAX) {
            s_listening.seconds = seconds > UINT32_MAX - s_listening.seconds ?
                                  UINT32_MAX : s_listening.seconds + seconds;
            s_listening.dirty = 1u;
        }
    }
    s_listening.position_ms = position;
}

/* 调用方持锁并已确认停稳；不从音频任务写 Flash，失败留待下次保存时机。 */
static int player_listening_save(void)
{
    int rc = ERR_OK;

    if (!s_listening.dirty) return ERR_OK;
#if APP_STORAGE_PARAM_EN
    rc = app_settings_player_save_listening(s_listening.seconds);
#endif
    if (rc == ERR_OK) s_listening.dirty = 0u;
    return rc;
}

static void player_audio_event(audio_event_t event, int value);

/* 调用方持快照锁；递增代次，使正在扫描的历史写入失效。 */
static void player_history_clear(void)
{
    s_history_count = 0u;
    s_history_size = 0u;
    s_history_direction = 0;
    s_history_revision++;
}

/* [0, count) 是过去，[count, size) 是前方。当前曲由 s_source 持有。
 * 只在时间线末端随机选中新曲时淘汰最早一首。调用方持快照锁。 */
static void player_history_push(const char *path)
{
    if (s_history_count && strcmp(s_history[s_history_count - 1u], path) == 0) return;
    if (s_history_count == PLAYER_HISTORY_COUNT) {
        memmove(s_history[0], s_history[1], (PLAYER_HISTORY_COUNT - 1u) * sizeof(s_history[0]));
        s_history_count--;
    }
    strcpy(s_history[s_history_count++], path);
    s_history_size = s_history_count;
}

/* 读卡期间释放快照锁。有效记录与当前曲交换，失效记录直接从时间线移除。 */
static int player_history_take(uint8_t playlist, char *path, int step, uint32_t revision)
{
    uint32_t size;
    uint16_t record = 0u;
    uint8_t index;
    int rc;

    for (uint8_t i = 0u; i < PLAYER_HISTORY_COUNT; i++) {
        os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
        if (revision != s_history_revision ||
            (step < 0 ? !s_history_count : s_history_count >= s_history_size)) {
            os_svc_mutex_unlock(s_snapshot_mutex);
            return ERR_EMPTY;
        }
        index = step < 0 ? s_history_count - 1u : s_history_count;
        strcpy(path, s_history[index]);
        os_svc_mutex_unlock(s_snapshot_mutex);
        if (s_cancel || s_source.removed) return ERR_AGAIN;
        rc = fs_svc_stat(path, &size);
        if (rc == ERR_OK && playlist != APP_PLAYLIST_NONE)
            rc = app_playlist_find(playlist, path, NULL, &record);
        /* 访问超时、换卡或列表写入中不代表歌曲已被删除。 */
        if (rc != ERR_OK && rc != ERR_NOT_FOUND && rc != ERR_FS_NOENT) return rc;

        os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
        if (s_cancel || s_source.removed || revision != s_history_revision) {
            os_svc_mutex_unlock(s_snapshot_mutex);
            return s_cancel || s_source.removed ? ERR_AGAIN : ERR_EMPTY;
        }
        if (rc == ERR_OK && s_track_started) {
            strcpy(s_history[index], s_source.path);
            if (step < 0) s_history_count--;
            else s_history_count++;
        } else {
            /* 刚提交的候选若未能开始解码，也不要放回历史。 */
            s_history_size--;
            if (step < 0) s_history_count--;
            if (index < s_history_size)
                memmove(s_history[index], s_history[index + 1u],
                        (s_history_size - index) * sizeof(s_history[0]));
        }
        if (rc == ERR_OK && playlist != APP_PLAYLIST_NONE) s_playlist_record = record;
        os_svc_mutex_unlock(s_snapshot_mutex);
        if (rc == ERR_OK) return ERR_OK;
        LOG_W("history entry unavailable: %d, file=%s", rc, path);
    }
    return ERR_EMPTY;
}

/* 调用方持有快照锁；无符号差值兼容 tick 回绕。 */
static uint8_t player_timer_expired(void)
{
    return s_stop_timer.running && s_stop_timer.minutes &&
        (uint32_t)(os_svc_get_tick_ms() - s_stop_timer.start_ms) >=
        (uint32_t)s_stop_timer.minutes * 60000u;
}

/* 调用方持锁；停止也覆盖切歌扫描与请求提交之间的间隙。 */
static void player_stop_locked(void)
{
    player_history_clear();
    s_stop_timer.minutes = 0u;
    s_stop_timer.running = 0u;
    s_cancel = 1u;
    s_replace_pending = 0u;
    s_direction = 0;
    s_snapshot.state = APP_PLAYER_STOPPING;
    audio_svc_stop();
}

/* 产品当前启用的格式集中登记，切歌与首次播放共用同一判断。 */
static audio_format_t player_format(const char *path)
{
    static const struct {
        const char *extension;
        audio_format_t format;
    } formats[] = {
        {"mp3", AUDIO_FORMAT_MP3},
        {"wav", AUDIO_FORMAT_WAV},
        {"flac", AUDIO_FORMAT_FLAC}
    };
    const char *extension = fs_svc_file_get_type(path);

    if (!extension) return AUDIO_FORMAT_AUTO;
    for (uint32_t i = 0u; i < sizeof(formats) / sizeof(formats[0]); i++) {
        if (fs_svc_path_equal(extension, formats[i].extension)) return formats[i].format;
    }
    return AUDIO_FORMAT_AUTO;
}

/* 递归扫描复用产品格式表；只接收文件名。 */
uint8_t app_player_path_playable(const char *name)
{
    return (uint8_t)(player_format(name) != AUDIO_FORMAT_AUTO);
}

/* 停止、定时到期和拔卡都要求扫描尽快退出。 */
static uint8_t player_scan_aborted(void)
{
    return (uint8_t)(s_cancel || s_source.removed);
}

#if APP_SHELL_EN
/* 解码任务写入，Shell 在临界区内读取或清零。 */
static uint32_t s_max_read_wait_ms;

/* 取出当前统计，并按需开启新的统计区间。 */
uint32_t app_player_read_wait_max(uint8_t reset)
{
    uint32_t result;

    os_svc_enter_critical();
    result = s_max_read_wait_ms;
    if (reset) s_max_read_wait_ms = 0u;
    os_svc_exit_critical();
    return result;
}
#else
/* Shell 关闭时没有采样。 */
uint32_t app_player_read_wait_max(uint8_t reset)
{
    (void)reset;
    return 0u;
}
#endif

/* 读取当前曲目的文件数据，取消后不再读取 */
static int player_read(void *ud, uint8_t *buf, uint32_t want, uint32_t *got)
{
    player_source_t *source = ud;
    if (source->removed) return ERR_NOT_READY;
    if (s_cancel) return ERR_AGAIN;
#if APP_SHELL_EN
    uint32_t wait = 0u;
    int rc = fs_svc_read_timed(source->fd, buf, want, got, &wait);

    if (wait) {
        os_svc_enter_critical();
        if (wait > s_max_read_wait_ms) s_max_read_wait_ms = wait;
        os_svc_exit_critical();
    }
    return rc;
#else
    return fs_svc_read(source->fd, buf, want, got);
#endif
}

/* 处理相对定位，拒绝负位置和超出有符号位置范围的请求 */
static int player_seek(void *ud, int32_t offset, audio_seek_whence_t whence)
{
    player_source_t *source = ud;
    uint32_t base = 0;
    int64_t target;
    int rc = ERR_OK;

    if (source->removed) return ERR_NOT_READY;
    if (s_cancel) return ERR_AGAIN;
    switch (whence) {
    case AUDIO_SEEK_SET: break;
    case AUDIO_SEEK_CUR: rc = fs_svc_tell(source->fd, &base); break;
    case AUDIO_SEEK_END: rc = fs_svc_size(source->fd, &base); break;
    default: return ERR_PARAM;
    }
    if (rc != ERR_OK) return rc;
    target = (int64_t)base + offset;
    if (target < 0 || target > INT32_MAX) return ERR_RANGE;
    rc = fs_svc_seek(source->fd, (uint32_t)target);
    return rc == ERR_OK ? (int)target : rc;
}

/* 在解码任务中打开文件 */
static int player_prepare(void *ud)
{
    player_source_t *source = ud;
    app_player_media_t media;
    int rc;

    if (source->removed) return ERR_NOT_READY;
    if (s_cancel) return ERR_AGAIN;
    rc = app_player_get_media(&media);
    if (rc != ERR_OK) return rc;
    if (media != APP_PLAYER_MEDIA_READY) return ERR_NOT_READY;
    rc = fs_svc_open(source->path, FS_MODE_READ, &source->fd);
    if (rc == ERR_OK) source->opened = 1u;
    return rc;
}

/* 文件关闭与音频缓冲回收在同一任务完成 */
static void player_cleanup(void *ud)
{
    player_source_t *source = ud;
    if (source->opened) {
        fs_svc_close(source->fd);
        source->opened = 0u;
    }
}

/* 只在旧资源已释放或首次提交时建立下一首的配置 */
static int player_start(const char *path)
{
    audio_play_config_t cfg;
    int rc;

    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (player_timer_expired()) s_cancel = 1u;
    if (s_cancel || s_source.removed) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_AGAIN;
    }
    strcpy(s_source.path, path);
    memset(&s_snapshot, 0, sizeof(s_snapshot));
    s_snapshot.track_id = ++s_track_id;
    s_snapshot.state = APP_PLAYER_PREPARING;
    s_track_started = 0u;

    memset(&cfg, 0, sizeof(cfg));
    cfg.format = player_format(path);
    cfg.read = player_read;
    cfg.seek = player_seek;
    cfg.user_data = &s_source;
    cfg.dev = s_dev;
    cfg.on_event = player_audio_event;
    cfg.prepare = player_prepare;
    cfg.cleanup = player_cleanup;
    rc = audio_svc_play(&cfg);
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

typedef struct {
    const char *current;
    char *path;
    uint32_t prefix_len;
    int direction;
    uint8_t wrap;
    uint8_t found_current;
    uint8_t found_target;
} player_scan_t;

/* 只保留一个候选文件名；前后切换均在同一次顺序遍历内完成。 */
static int player_scan_entry(const fs_dir_entry_t *entry, void *user_data)
{
    player_scan_t *scan = user_data;
    uint8_t current = app_playlist_same_path(entry->name, scan->current);

    if (s_cancel || s_source.removed) return ERR_AGAIN;
    if (current) {
        scan->found_current = 1u;
        if (scan->direction < 0 && scan->found_target) return 1;
        if (!scan->wrap) return 0;
    }
    if (!scan->wrap && !scan->found_current) return 0;
    if (entry->is_dir || player_format(entry->name) == AUDIO_FORMAT_AUTO) return 0;
    if (scan->prefix_len + strlen(entry->name) >= APP_MUSIC_PATH_BYTES) return 0;
    if (scan->direction > 0 && scan->found_target &&
        (!scan->found_current || current)) return 0;

    strcpy(scan->path + scan->prefix_len, entry->name);
    scan->found_target = 1u;
    return scan->direction > 0 && scan->found_current && !current ? 1 : 0;
}

static int player_prepare_directory(char *path, uint32_t *prefix_len)
{
    int rc;

    /* 父目录和候选文件名共用输出缓冲，遍历结束后将中间的 NUL 还原为斜线。 */
    strcpy(path, s_source.path);
    rc = fs_svc_path_parent(path);
    if (rc != ERR_OK) return rc;
    *prefix_len = (uint32_t)strlen(path) + 1u;
    if (*prefix_len <= 1u || *prefix_len >= APP_MUSIC_PATH_BYTES) return ERR_RANGE;
    return ERR_OK;
}

static int player_find_adjacent(int direction, uint8_t wrap, char *path)
{
    player_scan_t scan = {0};
    int rc;

    rc = player_prepare_directory(path, &scan.prefix_len);
    if (rc != ERR_OK) return rc;
    scan.path = path;
    scan.current = fs_svc_path_name(s_source.path);
    scan.direction = direction;
    scan.wrap = wrap;
    rc = fs_svc_dir_walk(path, player_scan_entry, &scan);
    path[scan.prefix_len - 1u] = '/';
    if (rc != ERR_OK) return rc;
    if (!scan.found_current) return ERR_NOT_FOUND;
    return scan.found_target ? ERR_OK : ERR_EMPTY;
}

/* xorshift32 的状态遍历 1..UINT32_MAX。舍去不足整组的尾部，避免取模偏差。 */
static uint32_t player_draw(uint32_t count)
{
    if (count <= 1u) return 0u;
    const uint32_t limit = UINT32_MAX - UINT32_MAX % count;
    do {
        s_random ^= s_random << 13;
        s_random ^= s_random >> 17;
        s_random ^= s_random << 5;
    } while (s_random > limit);
    return (s_random - 1u) % count;
}

static void player_seed_random(void)
{
    s_random ^= os_svc_get_tick_ms();
    if (!s_random) s_random = 0x6D2B79F5u;
}

typedef struct {
    char *path;
    const char *current;
    uint32_t prefix_len;
    uint32_t candidates;
    uint8_t found_current;
} player_random_scan_t;

/* 只对能播放的文件做蓄水池抽样，当前曲仅在目录里没有别的歌时回放。 */
static int player_random_entry(const fs_dir_entry_t *entry, void *user_data)
{
    player_random_scan_t *scan = user_data;

    if (s_cancel || s_source.removed) return ERR_AGAIN;
    if (entry->is_dir || player_format(entry->name) == AUDIO_FORMAT_AUTO) return 0;
    if (scan->prefix_len + strlen(entry->name) >= APP_MUSIC_PATH_BYTES) return 0;
    if (app_playlist_same_path(entry->name, scan->current)) {
        scan->found_current = 1u;
    } else if (player_draw(++scan->candidates) == 0u) {
        strcpy(scan->path + scan->prefix_len, entry->name);
    }
    return 0;
}

static int player_find_random(char *path)
{
    player_random_scan_t scan = {0};
    int rc;

    rc = player_prepare_directory(path, &scan.prefix_len);
    if (rc != ERR_OK) return rc;
    scan.path = path;
    scan.current = fs_svc_path_name(s_source.path);
    player_seed_random();
    rc = fs_svc_dir_walk(path, player_random_entry, &scan);
    path[scan.prefix_len - 1u] = '/';
    if (rc != ERR_OK) return rc;
    if (!scan.candidates) {
        if (!scan.found_current) return ERR_EMPTY;
        strcpy(path, s_source.path);
    }
    return ERR_OK;
}

static int player_random_scope(const app_player_scan_ops_t *ops, app_player_scope_t scope,
                               uint32_t revision, char *path)
{
    if (scope == APP_PLAYER_SCOPE_FOLDER) return player_find_random(path);
    player_seed_random();
    return app_player_scan_random(ops, s_source.path, revision, player_draw, path);
}

/* 有效 UTF-8 无需再转换，避免对标准标签和中文重复编码 */
static uint8_t player_text_is_utf8(const uint8_t *text)
{
    uint32_t remaining = (uint32_t)strlen((const char *)text);
    uint32_t count, i, code, minimum;

    while (remaining) {
        if (*text < 0x80) { count = 1; code = *text; minimum = 0; }
        else if (*text >= 0xC2 && *text <= 0xDF) {
            count = 2; code = *text & 0x1F; minimum = 0x80;
        } else if (*text >= 0xE0 && *text <= 0xEF) {
            count = 3; code = *text & 0x0F; minimum = 0x800;
        } else if (*text >= 0xF0 && *text <= 0xF4) {
            count = 4; code = *text & 0x07; minimum = 0x10000;
        } else return 0;
        if (count > remaining) return 0;
        for (i = 1; i < count; i++) {
            if ((text[i] & 0xC0) != 0x80) return 0;
            code = (code << 6) | (text[i] & 0x3F);
        }
        if (code < minimum || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) return 0;
        text += count;
        remaining -= count;
    }
    return 1;
}

/* 仅处理元数据副本：单字节标签优先兼容 GBK，无匹配字节按 Latin-1 保留 */
static void player_normalize_text(char *text)
{
    char converted[sizeof(s_snapshot.meta.title)];
    char character[4];
    const uint8_t *src = (const uint8_t *)text;
    uint32_t out = 0, count, used;
    int bytes;

    if (player_text_is_utf8(src)) return;
    while (*src) {
        used = 1u;
        count = 0u;
        if (src[0] >= 0x81 && src[0] <= 0xFE && src[1] >= 0x40 &&
            src[1] <= 0xFE && src[1] != 0x7F) {
            bytes = fs_svc_gbk_to_utf8(src, 2, character, sizeof(character));
            if (bytes > 0) { count = (uint32_t)bytes; used = 2u; }
        }
        if (!count) {
            if (src[0] < 0x80) { character[0] = (char)src[0]; count = 1u; }
            else {
                character[0] = (char)(0xC0 | (src[0] >> 6));
                character[1] = (char)(0x80 | (src[0] & 0x3F));
                count = 2u;
            }
        }
        if (out + count >= sizeof(converted)) break;
        memcpy(converted + out, character, count);
        out += count;
        src += used;
    }
    converted[out] = '\0';
    strcpy(text, converted);
}

/* 转换并缓存标签，记录播放信息 */
static void player_publish_meta(void)
{
    audio_meta_t info;
    uint32_t size = 0u;

    if (audio_svc_get_info(&info) != ERR_OK) return;
    if (s_source.opened && fs_svc_size(s_source.fd, &size) != ERR_OK) size = 0u;
    player_normalize_text(info.title);
    player_normalize_text(info.artist);
    player_normalize_text(info.album);
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    s_snapshot.meta = info;
    s_snapshot.file_size = size;
    os_svc_mutex_unlock(s_snapshot_mutex);
    LOG_I("file    : %s", s_source.path);
    LOG_I("title   : %s", info.title[0] ? info.title : fs_svc_path_name(s_source.path));
    LOG_I("artist  : %s", info.artist[0] ? info.artist : "-");
    LOG_I("album   : %s", info.album[0] ? info.album : "-");
    LOG_I("audio   : %lu Hz, %u ch, %u bit", (unsigned long)info.sample_rate,
          (unsigned)info.num_channels, (unsigned)info.bits_per_sample);
    LOG_I("bitrate : %lu bps, %s", (unsigned long)info.bitrate_nominal,
          info.vbr ? "VBR" : "CBR");
    LOG_I("duration: %lu ms", (unsigned long)info.duration_ms);
}

/* 结束整个序列后才释放请求槽，停止优先于切歌 */
static void player_finish(audio_event_t event, int rc, int stop_error, audio_failure_stage_t stage)
{
    audio_reject_info_t rejection = {AUDIO_REJECT_NONE, 0u};

    if (rc == ERR_NOT_SUPPORT && stage != AUDIO_FAILURE_NONE)
        audio_svc_get_rejection(&rejection);
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_source.removed) rc = ERR_NOT_READY;
    else if (s_cancel) rc = ERR_OK;
    if (s_stop_state == PLAYER_STOP_PENDING) {
        s_stop_result = stop_error != ERR_OK ? stop_error : rc;
        s_stop_state = PLAYER_STOP_READY;
    }
    if (rc != ERR_OK)
        LOG_E("play failed: %d, stage=%u, file=%s", rc, (unsigned)stage, s_source.path);
    s_listening.save_pending = 1u;
    s_snapshot.seeking = 0u;
    s_snapshot.error = rc;
    s_snapshot.error_stage = stage;
    s_snapshot.card_removed = s_source.card_removed;
    s_snapshot.meta.rejection = rc == ERR_NOT_SUPPORT ? rejection :
                               (audio_reject_info_t){AUDIO_REJECT_NONE, 0u};
    s_snapshot.state = rc != ERR_OK ? APP_PLAYER_ERROR :
        event == AUDIO_EVT_COMPLETED && !s_cancel ? APP_PLAYER_COMPLETED : APP_PLAYER_IDLE;
    if (rc != ERR_OK) {
        if (++s_failure.sequence == 0u) s_failure.sequence = 1u;
        s_failure.error = rc;
        s_failure.rejection = s_snapshot.meta.rejection;
        s_failure.stage = stage;
        s_failure.card_removed = s_source.card_removed;
    }
    s_direction = 0;
    s_replace_pending = 0u;
    s_auto_advance = 0u;
    s_transition_path[0] = '\0';
    s_track_started = 0u;
    s_history_direction = 0;
    s_busy = 0u;
    s_stop_timer.minutes = 0u;
    s_stop_timer.running = 0u;
    os_svc_mutex_unlock(s_snapshot_mutex);
}

/* 非阻塞读取最终失败详情。 */
int app_player_get_failure(app_player_failure_t *failure)
{
    int rc;

    if (!failure) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_snapshot_mutex, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    rc = s_snapshot.state == APP_PLAYER_ERROR ? ERR_OK : ERR_EMPTY;
    if (rc == ERR_OK) *failure = s_failure;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 文件或解码问题可跳过；设备、内存等错误仍结束播放。 */
static uint8_t player_track_error(int rc)
{
    return (uint8_t)(rc == ERR_NOT_SUPPORT || rc == ERR_FRAME || rc == ERR_CRC ||
                     rc == ERR_IO || rc == ERR_NOT_FOUND || rc == ERR_FS_NOENT ||
                     rc == ERR_PERM || rc == ERR_RANGE);
}

/* 歌单按记录选曲；移除当前项后按原追加编号找下一项。 */
static int player_find_playlist(uint8_t id, app_player_mode_t mode, int direction,
                                 uint8_t failed, char *path)
{
    uint16_t count, record;
    int rc = app_playlist_count(id, &count);
    uint8_t wrap = direction || mode != APP_PLAYER_MODE_SEQUENCE;

    if (rc != ERR_OK) return rc;
    if (!count) return ERR_EMPTY;
    if (failed) {
        if (++s_playlist_failures >= count) return ERR_EMPTY;
        rc = app_playlist_adjacent(id, s_playlist_record, 1, wrap, path, &record);
    } else if (mode == APP_PLAYER_MODE_RANDOM) {
        player_seed_random();
        rc = app_playlist_random(id, s_source.path, player_draw, path, &record);
    } else {
        int step = direction ? direction : mode == APP_PLAYER_MODE_SINGLE_LOOP ? 0 : 1;
        rc = app_playlist_adjacent(id, s_playlist_record, step, wrap, path, &record);
        if (rc == ERR_EMPTY && !step)
            rc = app_playlist_adjacent(id, s_playlist_record, 1, 1u, path, &record);
    }
    if (rc == ERR_OK) {
        os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
        s_playlist_record = record;
        os_svc_mutex_unlock(s_snapshot_mutex);
    }
    return rc;
}

/* 结束回调在音频任务清理之后运行，可直接提交相邻歌曲 */
static void player_audio_event(audio_event_t event, int value)
{
    char path[APP_MUSIC_PATH_BYTES];
    uint32_t position, history_revision;
    int rc = value, direction;
    app_player_mode_t mode;
    app_player_scope_t scope;
    app_player_scan_ops_t scan_ops;
    audio_failure_stage_t stage = AUDIO_FAILURE_NONE;
    app_player_media_t media;
    uint8_t card_removed = 0u;
    uint8_t timer_expired, replace_track, skip_failed, playlist;
    int8_t history_step = 0;

    if (event == AUDIO_EVT_META) {
        player_publish_meta();
        return;
    }
    if (event == AUDIO_EVT_SEEKED) {
        os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
        audio_svc_get_position(&s_listening.position_ms);
        s_snapshot.seeking = 0u;
        s_snapshot.seek_error = value;
        os_svc_mutex_unlock(s_snapshot_mutex);
        if (value != ERR_OK) LOG_I("seek unavailable: %d", value);
        return;
    }
    if (event == AUDIO_EVT_STARTED) {
        os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
        s_track_started = 1u;
        s_listening.position_ms = 0u;
        s_listening.tracking = 1u;
        if (player_timer_expired()) {
            s_timed_stop = 1u;
            player_stop_locked();
        }
        else if (s_stop_timer.minutes && !s_stop_timer.running && !s_cancel && !s_source.removed) {
            s_stop_timer.start_ms = os_svc_get_tick_ms();
            s_stop_timer.running = 1u;
        }
        os_svc_mutex_unlock(s_snapshot_mutex);
        return;
    }
    if (event == AUDIO_EVT_ERROR) {
        stage = audio_svc_get_failure_stage();
        if (stage != AUDIO_FAILURE_OUTPUT &&
            (value == ERR_IO || value == ERR_NOT_READY || value == ERR_NOT_FOUND ||
             value == ERR_FS_NOENT) && app_player_get_media(&media) == ERR_OK)
            card_removed = media == APP_PLAYER_MEDIA_ABSENT;
    }
    audio_svc_get_position(&position);
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (card_removed) {
        s_source.removed = 1u;
        s_source.card_removed = 1u;
    }
    player_listening_sync();
    s_listening.tracking = 0u;
    s_snapshot.position_ms = position;
    direction = s_direction;
    mode = s_mode;
    scope = s_scope;
    history_revision = s_history_revision;
    timer_expired = player_timer_expired();
    if (timer_expired && !s_cancel && !s_source.removed &&
        (event == AUDIO_EVT_COMPLETED || event == AUDIO_EVT_STOPPED))
        s_timed_stop = 1u;
    skip_failed = event == AUDIO_EVT_ERROR && stage != AUDIO_FAILURE_OUTPUT &&
                  s_auto_advance && player_track_error(value);
    replace_track = s_replace_pending;
    if (!replace_track && mode == APP_PLAYER_MODE_RANDOM) {
        if (skip_failed) {
            history_step = s_history_direction;
            if (history_step) s_track_started = 0u; /* 不把解码中途失败的曲目放回另一端。 */
        }
        else if (direction < 0) history_step = -1;
        else if (s_history_count < s_history_size) history_step = 1;
    }
    if (replace_track) {
        strcpy(path, s_transition_path);
        s_playlist_id = s_pending_playlist;
        s_playlist_record = s_pending_record;
    }
    playlist = s_playlist_id;
    s_replace_pending = 0u;
    s_direction = 0;
    if (!s_cancel) s_snapshot.state = APP_PLAYER_PREPARING;
    os_svc_mutex_unlock(s_snapshot_mutex);

    scan_ops.root = s_drive;
    scan_ops.is_playable = app_player_path_playable;
    scan_ops.aborted = player_scan_aborted;

    if (!s_cancel && !s_source.removed && !timer_expired && (skip_failed || event == AUDIO_EVT_COMPLETED ||
        (event == AUDIO_EVT_STOPPED && (direction || replace_track)))) {
        if (!skip_failed) {
            s_transition_path[0] = '\0';
            s_playlist_failures = 0u;
        }
        if (replace_track) rc = ERR_OK;
        else if (history_step) {
            rc = player_history_take(playlist, path, history_step, history_revision);
            if (rc == ERR_EMPTY && history_step < 0 && skip_failed) {
                /* 最早一首无法解码，沿原路回到可听的歌曲。 */
                history_step = 1;
                rc = player_history_take(playlist, path, history_step, history_revision);
            }
            if (rc == ERR_EMPTY) {
                if (history_step < 0) {
                    /* 所有旧记录均已删除，音频已停止，只能重新打开原曲。 */
                    strcpy(path, s_source.path);
                    rc = ERR_OK;
                } else {
                    rc = playlist != APP_PLAYLIST_NONE ?
                         player_find_playlist(playlist, mode, 1, 0u, path) :
                         player_random_scope(&scan_ops, scope, history_revision, path);
                }
                history_step = 0;
            }
        }
        else if (playlist != APP_PLAYLIST_NONE)
            rc = player_find_playlist(playlist, mode, direction, skip_failed, path);
        else if (skip_failed) {
            uint8_t wrap = (uint8_t)(mode != APP_PLAYER_MODE_SEQUENCE);

            LOG_W("skip unplayable: %d, file=%s", value, s_source.path);
            if (!s_transition_path[0] || mode != s_skip_mode || scope != s_skip_scope) {
                strcpy(s_transition_path, s_source.path);
                s_skip_mode = mode;
                s_skip_scope = scope;
            }
            /* 失败后顺序查找，避免随机或单曲循环反复选中同一首。 */
            if (scope == APP_PLAYER_SCOPE_RECURSIVE)
                rc = app_player_scan_adjacent(&scan_ops, s_source.path, 1, wrap,
                                              path, sizeof(path));
            else
                rc = player_find_adjacent(1, wrap, path);
            if (rc == ERR_OK && app_playlist_same_path(path, s_transition_path)) rc = ERR_EMPTY;
        } else if (mode == APP_PLAYER_MODE_RANDOM)
            rc = player_random_scope(&scan_ops, scope, history_revision, path);
        else if (direction) {
            /* 手动切歌保持首尾回绕，单曲循环也遵从当前范围。 */
            if (scope == APP_PLAYER_SCOPE_RECURSIVE)
                rc = app_player_scan_adjacent(&scan_ops, s_source.path, direction, 1u,
                                              path, sizeof(path));
            else
                rc = player_find_adjacent(direction, 1u, path);
        } else if (mode == APP_PLAYER_MODE_SINGLE_LOOP) {
            strcpy(path, s_source.path);
            rc = ERR_OK;
        } else {
            uint8_t wrap = (uint8_t)(mode == APP_PLAYER_MODE_DIRECTORY_LOOP);

            if (scope == APP_PLAYER_SCOPE_RECURSIVE)
                rc = app_player_scan_adjacent(&scan_ops, s_source.path, 1, wrap,
                                              path, sizeof(path));
            else
                rc = player_find_adjacent(1, wrap, path);
        }
        if (rc == ERR_EMPTY && !skip_failed && (playlist != APP_PLAYLIST_NONE ||
            (!direction && mode == APP_PLAYER_MODE_SEQUENCE))) {
            player_finish(event, ERR_OK, event == AUDIO_EVT_STOPPED ? value : ERR_OK,
                          AUDIO_FAILURE_NONE);
            return;
        }
        if (rc == ERR_OK) {
            os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
            if (mode == APP_PLAYER_MODE_RANDOM && s_mode == mode &&
                (s_scope == scope || playlist != APP_PLAYLIST_NONE) &&
                s_history_revision == history_revision && !replace_track &&
                !history_step && !skip_failed && direction >= 0 && s_track_started &&
                strcmp(path, s_source.path) != 0)
                player_history_push(s_source.path);
            s_history_direction = s_history_revision == history_revision ? history_step : 0;
            s_auto_advance = history_step || skip_failed ||
                (event == AUDIO_EVT_COMPLETED && !direction && !replace_track);
            os_svc_mutex_unlock(s_snapshot_mutex);
            if (skip_failed)
                LOG_W("skip track: %d, stage=%u, file=%s", value, (unsigned)stage, s_source.path);
            stage = AUDIO_FAILURE_NONE;
            rc = player_start(path);
        }
        if (rc == ERR_OK) return;
        if (skip_failed && rc == ERR_EMPTY) rc = value;
        else stage = AUDIO_FAILURE_NONE;
    }
    player_finish(event, rc, event == AUDIO_EVT_STOPPED ? value : ERR_OK, stage);
}

/* 卷移除通知请求停止，不在事件分发任务中访问 UI 或文件 */
static void player_volume_removed(event_type_t type, const void *data,
                                  uint32_t size, void *user_data)
{
    size_t len = strlen(s_drive) + 1u;
    UNUSED(type);
    UNUSED(user_data);
    if (!data || size < len || memcmp(data, s_drive, len) != 0) return;
    /* USB 读卡器只在本地播放会话释放后接管介质。 */
    app_player_media_lost(APP_PLAYER_MEDIA_ABSENT);
}

/* 装配产品依赖并订阅存储生命周期 */
int app_player_init(audio_dev_base_t *dev, const char *drive)
{
    int rc;

    if (s_initialized) return ERR_OK;
    if (!dev || !drive || !drive[0] || strlen(drive) >= sizeof(s_drive)) return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    s_snapshot_mutex = os_svc_mutex_create();
    if (!s_snapshot_mutex) return ERR_NO_MEM;
    s_dev = dev;
    strcpy(s_drive, drive);
    rc = event_svc_subscribe(EVENT_VOL_REMOVED, player_volume_removed, NULL);
    if (rc != ERR_OK) {
        os_svc_mutex_delete(s_snapshot_mutex);
        s_snapshot_mutex = NULL;
        return rc;
    }
    rc = app_favorites_init();
    if (rc != ERR_OK) LOG_W("favorites unavailable: %d", rc);
    s_initialized = 1u;
    return ERR_OK;
}

/* 将通用卷状态转换为产品界面的介质状态 */
int app_player_get_media(app_player_media_t *media)
{
    uint8_t present, ready;
    int rc;

    if (!media) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    rc = fs_vol_svc_get_state(s_drive, &present, &ready);
    if (rc != ERR_OK) return rc;
    *media = !present ? APP_PLAYER_MEDIA_ABSENT :
             ready ? APP_PLAYER_MEDIA_READY : APP_PLAYER_MEDIA_PENDING;
    return ERR_OK;
}

void app_player_media_lost(app_player_media_t media)
{
    if (!s_initialized || media == APP_PLAYER_MEDIA_READY) return;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_busy) {
        s_source.removed = 1u;
        if (media == APP_PLAYER_MEDIA_ABSENT) s_source.card_removed = 1u;
        if (!s_cancel) player_stop_locked();
    } else {
        player_history_clear();
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
}

#if APP_USB_AUDIO_EN
static uint8_t s_usb_audio_reserved;

int app_player_reserve_usb_audio(uint8_t reserve)
{
    int ret = ERR_OK;

    if (!s_initialized) return ERR_OK;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (reserve && s_busy) ret = ERR_BUSY;
    else s_usb_audio_reserved = reserve;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ret;
}
#endif

/* 同曲只恢复页面；新曲先暂存，等旧会话清理后再建立数据源。 */
static int player_play(const char *path, uint8_t playlist, uint32_t generation)
{
    app_player_media_t media;
    audio_state_t state;
    int rc;
    uint16_t record = APP_FAVORITES_NONE;

    if (!s_initialized) return ERR_NOT_READY;
    if (!path || !path[0]) return ERR_PARAM;
    if (strlen(path) >= sizeof(s_source.path)) return ERR_RANGE;
    if (strncmp(path, s_drive, strlen(s_drive)) != 0) return ERR_PARAM;
    if (player_format(path) == AUDIO_FORMAT_AUTO) return ERR_NOT_SUPPORT;
    rc = app_player_get_media(&media);
    if (rc != ERR_OK) return rc;
    if (media != APP_PLAYER_MEDIA_READY) return ERR_NOT_READY;

    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
#if APP_USB_AUDIO_EN
    if (s_usb_audio_reserved) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_LOCKED;
    }
#endif
    if (s_busy) {
        audio_svc_get_state(&state);
        if (s_cancel || s_source.removed ||
            (state != AUDIO_STATE_PLAYING && state != AUDIO_STATE_PAUSED)) rc = ERR_BUSY;
        else if (app_playlist_same_path(path, s_source.path)) {
            rc = playlist == APP_PLAYLIST_NONE ? ERR_OK :
                app_playlist_find_on_media(playlist, generation, path, NULL, &record);
            if (rc == ERR_OK) {
                if (playlist != s_playlist_id) player_history_clear();
                s_playlist_id = playlist;
                s_playlist_record = record;
                s_playlist_failures = 0u;
            }
        }
        else if (player_timer_expired()) rc = ERR_BUSY;
        else {
            rc = playlist == APP_PLAYLIST_NONE ? ERR_OK :
                app_playlist_find_on_media(playlist, generation, path, NULL, &record);
            if (rc == ERR_OK) rc = audio_svc_stop();
            if (rc == ERR_OK) {
                player_history_clear();
                strcpy(s_transition_path, path);
                s_replace_pending = 1u;
                s_pending_playlist = playlist;
                s_pending_record = record;
                s_direction = 0;
            }
        }
        os_svc_mutex_unlock(s_snapshot_mutex);
        return rc;
    }
    rc = playlist == APP_PLAYLIST_NONE ? ERR_OK :
        app_playlist_find_on_media(playlist, generation, path, NULL, &record);
    if (rc != ERR_OK) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return rc;
    }
    s_replace_pending = 0u;
    player_history_clear();
    s_playlist_id = playlist;
    s_playlist_record = record;
    s_playlist_failures = 0u;
    s_busy = 1u;
    s_timed_stop = 0u;
    s_cancel = 0u;
    s_direction = 0;
    s_source.removed = 0u;
    s_source.card_removed = 0u;
    s_auto_advance = 0u;
    s_transition_path[0] = '\0';
    os_svc_mutex_unlock(s_snapshot_mutex);
    rc = player_start(path);
    if (rc != ERR_OK) player_finish(AUDIO_EVT_ERROR, rc, ERR_OK, AUDIO_FAILURE_NONE);
    return rc;
}

/* 文件浏览选择显式恢复普通目录选曲来源。 */
int app_player_play(const char *path)
{
    return player_play(path, APP_PLAYLIST_NONE, 0u);
}

/* 收藏来源与当前页面独立，切页、熄屏和返回播放不改变它。 */
int app_player_play_favorite(const char *path)
{
    return player_play(path, APP_PLAYLIST_FAVORITES, 0u);
}

int app_player_play_playlist(const char *path, uint8_t id, uint32_t generation)
{
    if (!id || id > APP_PLAYLIST_MAX || !generation) return ERR_PARAM;
    return player_play(path, id, generation);
}

int app_player_delete_playlist(uint8_t id, uint32_t generation)
{
    int rc;

    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_busy && (s_playlist_id == id ||
        (s_replace_pending && s_pending_playlist == id))) rc = ERR_BUSY;
    else rc = app_playlist_request(id, APP_PLAYLIST_DELETE, NULL, generation);
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 快照锁固定会话路径，收藏模块不会反向获取此锁。 */
int app_player_favorite_status(uint32_t track_id, uint8_t *selected)
{
    int rc;
    if (!selected) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (!track_id || track_id != s_snapshot.track_id) rc = ERR_NOT_READY;
    else {
        rc = app_favorites_find(s_source.path, NULL, NULL);
        if (rc == ERR_OK || rc == ERR_NOT_FOUND) {
            *selected = rc == ERR_OK;
            rc = ERR_OK;
        }
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 双击只提交受会话编号保护的路径，不从 UI 写卡。 */
int app_player_favorite_request(uint32_t track_id)
{
    audio_state_t state;
    int rc;

    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    audio_svc_get_state(&state);
    if (!track_id || track_id != s_snapshot.track_id || !s_busy || s_cancel ||
        s_source.removed || (state != AUDIO_STATE_PLAYING && state != AUDIO_STATE_PAUSED))
        rc = ERR_NOT_READY;
    else rc = app_favorites_request(s_source.path);
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

uint8_t app_player_is_busy(void)
{
    uint8_t busy;

    if (!s_initialized) return 0u;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    busy = s_busy;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return busy;
}

/* 包括切歌间隙在内都记录取消请求，由音频任务确认结束。 */
static int player_request_stop(uint8_t report_result)
{
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (!s_busy) {
        /* 尚未开播的定时预设与空闲时的停止请求无关。 */
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_NOT_READY;
    }
    if (report_result) s_stop_state = PLAYER_STOP_PENDING;
    player_stop_locked();
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

int app_player_stop(void)
{
    return player_request_stop(0u);
}

int app_player_request_stop(void)
{
    return player_request_stop(1u);
}

int app_player_get_stop_result(int *result)
{
    int rc;

    if (!result) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    if (os_svc_mutex_lock(s_snapshot_mutex, OS_NO_WAIT) != ERR_OK) return ERR_BUSY;
    if (s_stop_state == PLAYER_STOP_READY) {
        *result = s_stop_result;
        rc = ERR_OK;
    } else {
        rc = s_stop_state == PLAYER_STOP_PENDING ? ERR_AGAIN : ERR_EMPTY;
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 在快照锁内处理到期的定时停止，仅播放中可等当前曲目播完。 */
static void player_check_stop_timer(void)
{
    audio_state_t state;

    if (s_busy && !s_cancel && player_timer_expired()) {
        audio_svc_get_state(&state);
        if (!s_stop_timer.finish_track || state != AUDIO_STATE_PLAYING) {
            s_timed_stop = 1u;
            player_stop_locked();
        }
    }
}

/* 听歌时长在播放会话结束后统一保存。 */
void app_player_update(void)
{
    if (!s_initialized) return;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    player_listening_sync();
    player_check_stop_timer();
    if (s_listening.save_pending && !s_busy) {
        int rc = player_listening_save();
        s_listening.save_pending = 0u;
        if (rc != ERR_OK) LOG_W("save listening time failed: %d", rc);
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    app_favorites_update();
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    /* 快照锁阻止整理期间开始新会话，记录编号只在无播放时改变。 */
    if (!s_busy) app_favorites_compact();
    os_svc_mutex_unlock(s_snapshot_mutex);
}

int app_player_set_stop_timer(uint16_t minutes, uint8_t finish_track)
{
    audio_state_t state;
    uint8_t running;

    if (minutes > APP_PLAYER_TIMER_MAX_MINUTES || finish_track > 1u) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_busy && (s_cancel || s_source.removed)) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_BUSY;
    }
    audio_svc_get_state(&state);
    running = minutes && s_busy && (s_stop_timer.running ||
              state == AUDIO_STATE_PLAYING || state == AUDIO_STATE_PAUSED);
    s_stop_timer.minutes = minutes;
    s_stop_timer.finish_track = finish_track;
    s_stop_timer.running = running;
    s_stop_timer.start_ms = os_svc_get_tick_ms();
    os_svc_mutex_unlock(s_snapshot_mutex);
    LOG_I("stop timer: %u min, finish track=%u", (unsigned)minutes, (unsigned)finish_track);
    return ERR_OK;
}

/* 只修改到期策略，不重置剩余时间。 */
int app_player_set_finish_track(uint8_t finish_track)
{
    if (finish_track > 1u) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    s_stop_timer.finish_track = finish_track;
    os_svc_mutex_unlock(s_snapshot_mutex);
    app_player_update();
    return ERR_OK;
}

int app_player_get_stop_timer(app_player_timer_t *timer)
{
    uint32_t duration, elapsed;

    if (!timer) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    duration = (uint32_t)s_stop_timer.minutes * 60000u;
    elapsed = s_stop_timer.running ? os_svc_get_tick_ms() - s_stop_timer.start_ms : 0u;
    timer->minutes = elapsed < duration ? (uint16_t)((duration - elapsed + 59999u) / 60000u) : 0u;
    timer->expired = duration && elapsed >= duration;
    timer->running = s_stop_timer.running;
    timer->finish_track = s_stop_timer.finish_track;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 记录切歌方向，等音频会话停止并释放资源后再扫描目录。 */
static int player_request_switch(int direction)
{
    audio_state_t state;
    int rc = ERR_NOT_READY;

    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    audio_svc_get_state(&state);
    if (s_busy && !s_cancel &&
        (state == AUDIO_STATE_PLAYING || state == AUDIO_STATE_PAUSED)) {
        if (direction < 0 && s_mode == APP_PLAYER_MODE_RANDOM && !s_history_count)
            rc = ERR_EMPTY; /* 不停解码，不改变进度或暂停状态。 */
        else {
            rc = audio_svc_stop();
            if (rc == ERR_OK) s_direction = (int8_t)direction;
        }
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

int app_player_next(void)
{
    return player_request_switch(1);
}

int app_player_prev(void)
{
    return player_request_switch(-1);
}

/* 暂停、恢复和定时停止共用快照锁。 */
static int player_change_pause(uint8_t paused, uint8_t toggle, uint32_t track_id)
{
    audio_state_t state;
    int rc = ERR_NOT_READY;

    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    player_check_stop_timer();
    if (!s_busy || s_cancel || (track_id && s_snapshot.track_id != track_id)) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_NOT_READY;
    }
    audio_svc_get_state(&state);
    if (state == AUDIO_STATE_PLAYING && (paused || toggle)) {
        rc = audio_svc_pause();
        if (rc == ERR_OK) player_listening_sync();
    } else if (state == AUDIO_STATE_PAUSED && (!paused || toggle)) {
        rc = audio_svc_resume();
    } else if (state == AUDIO_STATE_PLAYING || state == AUDIO_STATE_PAUSED) {
        rc = ERR_OK;
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

int app_player_toggle_pause(void)
{
    return player_change_pause(0u, 1u, 0u);
}

int app_player_toggle_track(uint32_t track_id)
{
    return track_id ? player_change_pause(0u, 1u, track_id) : ERR_NOT_READY;
}

int app_player_set_paused(uint8_t paused)
{
    return player_change_pause(paused, 0u, 0u);
}

/* 与曲目切换共用任务锁，拒绝旧界面的定位请求。 */
static int player_request_seek(uint32_t track_id, uint32_t position_ms, uint8_t match_track)
{
    int rc;

    if (!s_initialized) return ERR_NOT_READY;

    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (!s_busy || s_cancel || (match_track && track_id != s_snapshot.track_id)) rc = ERR_NOT_READY;
    else {
        player_listening_sync();
        rc = audio_svc_seek(position_ms);
        if (rc == ERR_OK) {
            s_snapshot.seeking = 1u;
            s_snapshot.seek_error = ERR_OK;
        }
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

int app_player_seek(uint32_t track_id, uint32_t position_ms)
{
    return player_request_seek(track_id, position_ms, 1u);
}

int app_player_seek_current(uint32_t position_ms)
{
    return player_request_seek(0u, position_ms, 0u);
}

/* 查询也同步当前进度；不依赖播放页面是否打开。 */
int app_player_get_listening_time(uint32_t *seconds)
{
    if (!seconds) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    player_listening_sync();
    *seconds = s_listening.seconds;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 仅供启动加载；会话占用期间不能覆盖累计值。 */
int app_player_restore_listening_time(uint32_t seconds)
{
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_busy) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_BUSY;
    }
    memset(&s_listening, 0, sizeof(s_listening));
    s_listening.seconds = seconds;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 软件重启前使用；不允许在连播间隙落盘。 */
int app_player_save_listening_time(void)
{
    int rc;

    /* 播放器未初始化时没有累计数据，不阻止系统原有的重启入口。 */
    if (!s_initialized) return ERR_OK;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    rc = s_busy ? ERR_BUSY : player_listening_save();
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 删除记录和清零共用快照锁，防止旧的待保存值在删除后重新写回。 */
int app_player_reset_listening_time(void)
{
    int rc = ERR_OK;

    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    if (s_busy) rc = ERR_BUSY;
#if APP_STORAGE_PARAM_EN
    else rc = app_settings_player_reset_listening();
#endif
    if (rc == ERR_OK) memset(&s_listening, 0, sizeof(s_listening));
    os_svc_mutex_unlock(s_snapshot_mutex);
    return rc;
}

/* 参数请求由音频任务串行应用，不进入歌曲启停和定位流程。 */
int app_player_set_stereo_strength(uint8_t strength)
{
    if (!s_initialized) return ERR_NOT_READY;
    return audio_svc_set_stereo_strength(strength);
}

/* 配置与结果在音频服务内原子复制。 */
int app_player_get_stereo_strength(uint8_t *strength, uint8_t *pending, int *result)
{
    if (!strength) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    return audio_svc_get_stereo_strength(strength, pending, result);
}

/* 写入统一音量状态 */
int app_player_set_volume(uint8_t volume)
{
    uint8_t previous;
    int rc;

    audio_svc_get_volume(&previous);
    rc = audio_svc_set_volume(volume);
    if (rc == ERR_OK && previous != volume)
        LOG_I("volume target: %u/%u", (unsigned)volume, (unsigned)AUDIO_DEV_VOLUME_MAX);
    return rc;
}

/* 读取当前逻辑音量（供参数持久化保存） */
int app_player_get_volume(uint8_t *volume)
{
    if (!volume) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    return audio_svc_get_volume(volume);
}

/* 模式与结束回调共用快照锁，不改变当前会话的生命周期。 */
int app_player_set_mode(app_player_mode_t mode)
{
    app_player_mode_t previous;

    if ((unsigned)mode >= APP_PLAYER_MODE_COUNT) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    previous = s_mode;
    if (previous != mode) player_history_clear();
    s_mode = mode;
    os_svc_mutex_unlock(s_snapshot_mutex);
    if (previous != mode) LOG_I("play mode: %u", (unsigned)mode);
    return ERR_OK;
}

int app_player_get_mode(app_player_mode_t *mode)
{
    if (!mode) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    *mode = s_mode;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 范围只影响后续切歌；当前歌曲和暂停状态不变。 */
int app_player_set_scope(app_player_scope_t scope)
{
    app_player_scope_t previous;

    if ((unsigned)scope >= APP_PLAYER_SCOPE_COUNT) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    previous = s_scope;
    if (previous != scope && s_playlist_id == APP_PLAYLIST_NONE) player_history_clear();
    s_scope = scope;
    os_svc_mutex_unlock(s_snapshot_mutex);
    if (previous != scope) LOG_I("play scope: %u", (unsigned)scope);
    return ERR_OK;
}

int app_player_get_scope(app_player_scope_t *scope)
{
    if (!scope) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    *scope = s_scope;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 持久化的是用户的同行偏好。歌词和频谱同时显示时只在渲染快照中强制同行。 */
int app_player_set_display_flags(uint8_t flags)
{
    uint8_t previous;

    if (flags & ~APP_PLAYER_DISPLAY_MASK) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    previous = s_display_flags;
    s_display_flags = flags;
    os_svc_mutex_unlock(s_snapshot_mutex);
    if (previous != flags) LOG_I("display flags: %u", (unsigned)flags);
    return ERR_OK;
}

/* 读取归一化后的显示选择。 */
int app_player_get_display_flags(uint8_t *flags)
{
    if (!flags) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    *flags = s_display_flags;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

int app_player_set_lyric_offset(int16_t offset_ms)
{
    if (offset_ms < -APP_PLAYER_LYRIC_OFFSET_MAX_MS ||
        offset_ms > APP_PLAYER_LYRIC_OFFSET_MAX_MS) return ERR_RANGE;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    s_lyric_offset_ms = offset_ms;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

int app_player_get_lyric_offset(int16_t *offset_ms)
{
    if (!offset_ms) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    *offset_ms = s_lyric_offset_ms;
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

int app_player_copy_path(char *path, uint32_t size)
{
    return app_player_copy_track_path(path, size, 0u);
}

int app_player_copy_track_path(char *path, uint32_t size, uint32_t track_id)
{
    uint32_t length;

    if (!path || !size) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    length = (uint32_t)strlen(s_source.path);
    if (!length || (track_id && track_id != s_snapshot.track_id)) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_NOT_FOUND;
    }
    if (length >= size) {
        os_svc_mutex_unlock(s_snapshot_mutex);
        return ERR_RANGE;
    }
    memcpy(path, s_source.path, length + 1u);
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

/* 任务锁保护快照复制，复制期间保持中断响应。 */
int app_player_get_snapshot(app_player_snapshot_t *snapshot)
{
    audio_state_t state;

    if (!snapshot) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    os_svc_mutex_lock(s_snapshot_mutex, OS_WAIT_FOREVER);
    *snapshot = s_snapshot;
    snapshot->mode = s_mode;
    snapshot->scope = s_scope;
    snapshot->display_flags = s_display_flags;
    if ((s_display_flags & APP_PLAYER_DISPLAY_CONTENT) == APP_PLAYER_DISPLAY_CONTENT)
        snapshot->display_flags |= APP_PLAYER_DISPLAY_INLINE;
    snapshot->favorites = s_playlist_id == APP_PLAYLIST_FAVORITES;
    snapshot->playlist_id = s_playlist_id == APP_PLAYLIST_NONE ? 0u : s_playlist_id;
    snapshot->lyric_offset_ms = s_lyric_offset_ms;
    audio_svc_get_volume(&snapshot->volume);
    audio_svc_get_state(&state);
    if (s_busy && !s_cancel && state != AUDIO_STATE_IDLE) {
        audio_svc_get_position(&snapshot->position_ms);
        switch (state) {
        case AUDIO_STATE_PREPARING: snapshot->state = APP_PLAYER_PREPARING; break;
        case AUDIO_STATE_PLAYING: snapshot->state = APP_PLAYER_PLAYING; break;
        case AUDIO_STATE_PAUSED: snapshot->state = APP_PLAYER_PAUSED; break;
        case AUDIO_STATE_STOPPING: snapshot->state = APP_PLAYER_STOPPING; break;
        default: break;
        }
    }
    os_svc_mutex_unlock(s_snapshot_mutex);
    return ERR_OK;
}

#endif /* APP_PLAYER_EN */
