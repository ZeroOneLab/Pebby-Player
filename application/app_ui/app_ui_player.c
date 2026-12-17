/**
 * @file    app_ui_player.c
 * @brief   音乐文件浏览与播放页面
 */

#include "app_ui_player.h"
#include "app_settings_audio.h"

#include <stdio.h>
#include <string.h>

#include "common.h"
#include "error_code.h"
#define LOG_TAG "app_ui_player"
#include "log_svc.h"
#include "app_config.h"
#include "app_main.h"
#include "app_player.h"
#include "app_settings_player.h"
#include "app_favorites.h"
#include "app_lyric.h"
#include "app_power.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "app_ui_system.h"
#include "audio_spectrum.h"
#include "os_svc.h"
#include "app_ui_storage.h"

#include "time_svc.h"
#include "lcd_driver.h"
#include "lcd_wegui_ext_fb.h"
#include "lcd_wegui_menu_mlist.h"
#include "fs_svc.h"

#if APP_SHELL_EN
#include "bsp_i2s.h"
#include "shell.h"
#if APP_USB_AUDIO_EN
#include "usb_audio_svc.h"
#endif
#endif

#if APP_UI_EN && APP_PLAYER_EN

#if APP_SHELL_EN
typedef enum {
    PLAYER_SHELL_NONE,
    PLAYER_SHELL_PLAY,
    PLAYER_SHELL_VOLUME,
    PLAYER_SHELL_SEEK,
    PLAYER_SHELL_PAUSE,
    PLAYER_SHELL_RESUME
} player_shell_action_t;

static uint8_t s_shell_audio_ready;
static player_shell_action_t s_shell_audio_action;
static union {
    char path[FB_PATH_LEN];
    uint32_t value;
} s_shell_audio_arg;

static void player_poll_shell_audio(void);

static int player_queue_shell_audio(const char *name, player_shell_action_t action,
                                    const char *path, uint32_t value)
{
    Shell *shell = shellGetCurrent();
    size_t prefix_len = path && path[0] == '/' ? sizeof(APP_SD0_DRIVE) - 1u : 0u;
    size_t path_len = path ? strlen(path) : 0u;
    int rc = ERR_OK;

    if (prefix_len + path_len >= sizeof(s_shell_audio_arg.path)) {
        shellPrint(shell, "%s: path too long\r\n", name);
        return ERR_RANGE;
    }

    os_svc_enter_critical();
    if (!s_shell_audio_ready) rc = ERR_NOT_READY;
    else if (s_shell_audio_action != PLAYER_SHELL_NONE) rc = ERR_BUSY;
    else {
        if (path) {
            memcpy(s_shell_audio_arg.path, APP_SD0_DRIVE, prefix_len);
            memcpy(s_shell_audio_arg.path + prefix_len, path, path_len + 1u);
        } else s_shell_audio_arg.value = value;
        s_shell_audio_action = action;
    }
    os_svc_exit_critical();

    shellPrint(shell, "%s: %s\r\n", name, rc == ERR_OK ? "request queued" :
              rc == ERR_BUSY ? "previous request pending" : "UI not ready");
    return rc;
}

static int cmd_audio_play(int argc, char *argv[])
{
    if (argc != 2 || (argv[1][0] != '/' &&
        strncmp(argv[1], APP_SD0_DRIVE "/", sizeof(APP_SD0_DRIVE)) != 0)) {
        shellPrint(shellGetCurrent(), "usage: %s <" APP_SD0_DRIVE "/file or /file>\r\n", argv[0]);
        return ERR_PARAM;
    }
    return player_queue_shell_audio(argv[0], PLAYER_SHELL_PLAY, argv[1], 0u);
}

static int player_parse_shell_number(const char *text, uint32_t limit, uint32_t *value)
{
    uint32_t number = 0u;

    if (!*text) return ERR_PARAM;
    for (; *text; text++) {
        uint64_t next;

        if (*text < '0' || *text > '9') return ERR_PARAM;
        next = (uint64_t)number * 10u + (unsigned)(*text - '0');
        if (next > limit) return ERR_RANGE;
        number = (uint32_t)next;
    }
    *value = number;
    return ERR_OK;
}

static int cmd_audio_control(int argc, char *argv[])
{
    const char *name = argv[0];
    player_shell_action_t action;
    uint32_t value = 0u;
    int rc = ERR_PARAM;

    if (strcmp(name, "audio_volume") == 0) {
        action = PLAYER_SHELL_VOLUME;
        if (argc == 2) rc = player_parse_shell_number(argv[1], AUDIO_DEV_VOLUME_MAX, &value);
        if (rc != ERR_OK) shellPrint(shellGetCurrent(), "usage: %s <0-%u>\r\n",
                                     name, (unsigned)AUDIO_DEV_VOLUME_MAX);
    } else if (strcmp(name, "audio_seek") == 0) {
        action = PLAYER_SHELL_SEEK;
        if (argc == 2) rc = player_parse_shell_number(argv[1], UINT32_MAX, &value);
        if (rc != ERR_OK) shellPrint(shellGetCurrent(), "usage: %s <position_ms>\r\n", name);
    } else {
        action = strcmp(name, "audio_pause") == 0 ? PLAYER_SHELL_PAUSE : PLAYER_SHELL_RESUME;
        if (argc == 1) rc = ERR_OK;
        else shellPrint(shellGetCurrent(), "usage: %s\r\n", name);
    }
    return rc == ERR_OK ? player_queue_shell_audio(name, action, NULL, value) : rc;
}

static int cmd_audio_status(int argc, char *argv[])
{
    static const char *const states[] = {
        [APP_PLAYER_IDLE] = "idle",
        [APP_PLAYER_PREPARING] = "preparing",
        [APP_PLAYER_PLAYING] = "playing",
        [APP_PLAYER_PAUSED] = "paused",
        [APP_PLAYER_STOPPING] = "stopping",
        [APP_PLAYER_COMPLETED] = "completed",
        [APP_PLAYER_ERROR] = "error",
    };
    Shell *shell = shellGetCurrent();
    app_player_snapshot_t snapshot;
    int rc;

    (void)argv;
    if (argc != 1) {
        shellWriteString(shell, "usage: audio_status\r\n");
        return ERR_PARAM;
    }
    rc = app_player_get_snapshot(&snapshot);
    if (rc != ERR_OK) {
        shellPrint(shell, "audio_status: error %d\r\n", rc);
        return rc;
    }
    shellPrint(shell, "audio: %s, position=%lu/%lu ms, volume=%u/%u\r\n",
               states[snapshot.state], (unsigned long)snapshot.position_ms,
               (unsigned long)snapshot.meta.duration_ms, (unsigned)snapshot.volume,
               (unsigned)AUDIO_DEV_VOLUME_MAX);
    if (snapshot.seeking) shellWriteString(shell, "audio_seek: pending\r\n");
    else if (snapshot.seek_error != ERR_OK)
        shellPrint(shell, "audio_seek: error %d\r\n", snapshot.seek_error);
    return ERR_OK;
}

static int cmd_audio_help(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    shellPrint(shellGetCurrent(),
               "audio_play <SD path>\r\naudio_volume <0-%u>\r\naudio_seek <position_ms>\r\n"
               "audio_pause\r\naudio_resume\r\naudio_status\r\n", (unsigned)AUDIO_DEV_VOLUME_MAX);
    return ERR_OK;
}

#define AUDIO_SHELL_CMD (SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) | SHELL_CMD_DISABLE_RETURN)
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio, cmd_audio_help, list audio commands);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_play, cmd_audio_play, play an SD file in the music page);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_volume, cmd_audio_control, set player volume);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_seek, cmd_audio_control, seek to a position in milliseconds);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_pause, cmd_audio_control, pause playback);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_resume, cmd_audio_control, resume playback);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, audio_status, cmd_audio_status, show state volume and position);
SHELL_EXPORT_CMD(AUDIO_SHELL_CMD, play, cmd_audio_play, alias for audio_play);
#undef AUDIO_SHELL_CMD

typedef enum {
    PLAYER_PERF_LIST,
    PLAYER_PERF_OPEN,
    PLAYER_PERF_FAVORITE,
    PLAYER_PERF_FONT,
    PLAYER_PERF_LRC_OPEN,
    PLAYER_PERF_LYRIC,
    PLAYER_PERF_COUNT
} player_perf_section_t;

static uint32_t s_perf_max[PLAYER_PERF_COUNT];

static void player_perf_record(player_perf_section_t section, uint32_t start)
{
    uint32_t elapsed = os_svc_get_tick_ms() - start;

    os_svc_enter_critical();
    if (s_perf_max[section] < elapsed) s_perf_max[section] = elapsed;
    os_svc_exit_critical();
}

static void player_perf(int argc, char *argv[])
{
    uint32_t max[PLAYER_PERF_COUNT];
    uint32_t gaps = 0u, gap_ms = 0u;
    uint8_t reset = argc > 1 && strcmp(argv[1], "reset") == 0;

    os_svc_enter_critical();
    memcpy(max, s_perf_max, sizeof(max));
    if (reset) memset(s_perf_max, 0, sizeof(s_perf_max));
    os_svc_exit_critical();
    (void)bsp_i2s_play_gaps(BOARD_AUDIO_CODEC_0_I2S_CHANNEL, &gaps, &gap_ms, reset);
    if (reset) {
        (void)app_player_read_wait_max(1u);
        shellWriteString(shellGetCurrent(), "player_perf reset\r\n");
        return;
    }
    shellPrint(shellGetCurrent(),
               "max ms: list=%lu open=%lu fav=%lu font=%lu lrc_open=%lu lrc_step=%lu\r\n",
               (unsigned long)max[PLAYER_PERF_LIST], (unsigned long)max[PLAYER_PERF_OPEN],
               (unsigned long)max[PLAYER_PERF_FAVORITE], (unsigned long)max[PLAYER_PERF_FONT],
               (unsigned long)max[PLAYER_PERF_LRC_OPEN],
               (unsigned long)max[PLAYER_PERF_LYRIC]);
    shellPrint(shellGetCurrent(), "audio: fs wait=%lu ms, I2S gaps=%lu max=%lu ms\r\n",
               (unsigned long)app_player_read_wait_max(0u),
               (unsigned long)gaps, (unsigned long)gap_ms);
#if APP_USB_AUDIO_EN
    usb_audio_stats_t usb;
    usb_audio_svc_get_stats(&usb);
    shellPrint(shellGetCurrent(), "usb audio: enabled=%u host=%u output=%u rx=%lu frames=%lu\r\n",
               (unsigned)usb.enabled, (unsigned)usb.host_active, (unsigned)usb.output_on,
               (unsigned long)usb.rx_packets, (unsigned long)usb.rx_frames);
    if (usb.enabled) {
        shellPrint(shellGetCurrent(), "usb faults: underruns=%lu overruns=%lu out_incomplete=%lu invalid=%lu\r\n",
                   (unsigned long)usb.underruns, (unsigned long)usb.overruns,
                   (unsigned long)usb.out_incomplete, (unsigned long)usb.invalid_packets);
        shellPrint(shellGetCurrent(), "usb ring: now=%lu min_at_read=%lu max=%lu bytes\r\n",
                   (unsigned long)usb.fill_bytes, (unsigned long)usb.min_read_bytes,
                   (unsigned long)usb.max_fill_bytes);
        shellPrint(shellGetCurrent(), "usb feedback: sent=%lu done=%lu incomplete=%lu q14=%lu\r\n",
                   (unsigned long)usb.feedback_sent, (unsigned long)usb.feedback_done,
                   (unsigned long)usb.feedback_incomplete, (unsigned long)usb.feedback_q14);
    }
#endif
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN) |
                 SHELL_CMD_DISABLE_RETURN, player_perf, player_perf, show player timings);

#define PLAYER_PERF_START() uint32_t perf_start = os_svc_get_tick_ms()
#define PLAYER_PERF_RECORD(section) player_perf_record(section, perf_start)
#else
#define PLAYER_PERF_START()
#define PLAYER_PERF_RECORD(section)
#endif

#define PLAYER_UI_SPECTRUM_PITCH    8u
#define PLAYER_UI_SPECTRUM_WIDTH    6u

#define PLAYER_UI_TIP_MS       2000u /**< 提示显示时长 */
#define PLAYER_UI_BAR_WIDTH    118u  /**< 进度条内部宽度 */
#define PLAYER_UI_TEXT_PACE_MS 40u   /**< 独立歌手行和歌单确认文字的滚动速度 */
#define PLAYER_UI_SEEK_REFRESH_MS 100u  /**< 长按预览更新周期 */
#define PLAYER_UI_SEEK_FINE_MS    1000u /**< 10 倍速预览持续时间 */
#define PLAYER_UI_SEEK_FAST_MS    3000u /**< 累计预览到此时进入 60 倍速 */
#define PLAYER_UI_TEXT_HEAD_MS        2500u /**< 独立歌手行和歌单确认文字的句首停留 */
#define PLAYER_UI_TEXT_TAIL_MS        2000u /**< 独立歌手行和歌单确认文字的句尾停留 */
#define PLAYER_UI_TITLE_FIRST_HEAD_MS 1000u /**< 每首曲目首轮滚动的句首停留 */
#define PLAYER_UI_TITLE_TAIL_MS       2000u /**< 标题每轮的句尾停留 */
#define PLAYER_UI_TEXT_MOVE_MIN_MS    600u  /**< 轻微溢出时的最短滑动时间 */
#define PLAYER_UI_TEXT_BOUNCE_MAX_MS  6000u /**< 往返模式的单程时长上限 */
#define PLAYER_UI_LYRIC_HEAD_MS       800u  /**< 歌词句首最长停留 */
#define PLAYER_UI_LYRIC_TAIL_MS       1200u /**< 换句前预留的句尾停留 */
#define PLAYER_UI_LYRIC_MOVE_MIN_MS   600u  /**< 轻微溢出时的最短滑动时间 */
#define PLAYER_UI_LYRIC_REPEAT_MS     3000u /**< 再次展示前的句尾停留 */
#define PLAYER_UI_LYRIC_HEAD_PERCENT  15u   /**< 短句句首停留占比 */
#define PLAYER_UI_LYRIC_TAIL_PERCENT  20u   /**< 短句句尾停留占比 */
#define PLAYER_UI_LYRIC_INTERPOLATE_MS 20u /**< 音频位置更新之间的最大插值时长 */

static const uint8_t s_image_music_pre[] = {
    0x00,0xFC,0xFC,0x00,0x60,0xF0,0xF0,0xF8,0xF8,0xFC,0xFC,0x00,
    0x00,0x03,0x03,0x00,0x00,0x00,0x00,0x01,0x01,0x03,0x03,0x00,
};

static const uint8_t s_image_music_next[] = {
    0x00,0xFC,0xFC,0xF8,0xF8,0xF0,0xF0,0x60,0x00,0xFC,0xFC,0x00,
    0x00,0x03,0x03,0x01,0x01,0x00,0x00,0x00,0x00,0x03,0x03,0x00,
};

static const uint8_t s_image_pause_bars[] = {
    0x00,0x00,0x00,0xFE,0xFE,0x00,0x00,0xFE,0xFE,0x00,0x00,0x00,
    0x00,0x00,0x00,0x07,0x07,0x00,0x00,0x07,0x07,0x00,0x00,0x00,
};

static const uint8_t s_image_play_triangle[] = {
    0x00,0x00,0x00,0xFE,0xFC,0xFC,0xF8,0xF8,0xF0,0xF0,0x60,0x00,
    0x00,0x00,0x00,0x07,0x03,0x03,0x01,0x01,0x00,0x00,0x00,0x00,
};

/* 按 app_player_mode_t 排列：目录循环、顺序、单曲循环、随机。 */
static const uint8_t s_image_music_modes[APP_PLAYER_MODE_COUNT][24] = {
    {
        0x00,0x30,0x88,0x48,0x08,0x08,0x08,0x08,0x2A,0x1C,0xC8,0x00,
        0x00,0x01,0x03,0x05,0x01,0x01,0x01,0x01,0x01,0x01,0x00,0x00,
    },
    {
        0x00,0x48,0x48,0x48,0x48,0x48,0x00,0x40,0x50,0xE0,0x40,0x00,
        0x00,0x02,0x02,0x02,0x02,0x02,0x00,0x00,0x01,0x00,0x00,0x00,
    },
    {
        0x00,0xF0,0x08,0x04,0x92,0xFA,0x82,0x02,0x14,0x18,0xDC,0x00,
        0x00,0x00,0x01,0x02,0x04,0x04,0x04,0x04,0x02,0x01,0x00,0x00,
    },
    {
        0x00,0x08,0x08,0x08,0x90,0x60,0x60,0x90,0x6A,0x9C,0x08,0x00,
        0x00,0x01,0x01,0x01,0x00,0x00,0x00,0x00,0x05,0x03,0x01,0x00,
    },
};

static const uint8_t s_image_music_volume[] = {
    0x00,0xF0,0xF0,0xF8,0xFC,0xFE,0x00,0x90,0x64,0x08,0xF0,0x00,
    0x00,0x00,0x00,0x01,0x03,0x07,0x00,0x00,0x02,0x01,0x00,0x00,
};

static const uint8_t s_image_music_collect[] = {
    0x00,0x38,0x44,0x84,0x04,0x08,0x08,0x04,0x84,0x44,0x38,0x00,
    0x00,0x00,0x00,0x00,0x01,0x02,0x02,0x01,0x00,0x00,0x00,0x00,
};

static const uint8_t s_image_music_collected[] = {
    0x00,0x38,0x7C,0xFC,0xFC,0xF8,0xF8,0xFC,0xFC,0x7C,0x38,0x00,
    0x00,0x00,0x00,0x00,0x01,0x03,0x03,0x01,0x00,0x00,0x00,0x00,
};

typedef struct {
    uint32_t track_id;              /**< 预览所属曲目 */
    uint32_t target_ms;             /**< 只在界面预览的位置 */
    uint32_t last_step;             /**< 上一次预览推进 tick */
    uint16_t hold_ms;               /**< 已累计加速时长，封顶 3000ms */
    uint8_t key;                    /**< 正在长按的左右键 */
    uint8_t waiting;                /**< 松开后等待一次定位完成 */
} player_seek_preview_t;

static player_seek_preview_t s_seek;
static uint8_t s_spectrum_levels[AUDIO_SPECTRUM_BANDS];
#if APP_POWER_EN
static app_power_status_t s_power;
static int s_power_result = ERR_NOT_READY;
#endif
static app_player_snapshot_t s_view; /**< 当前帧状态副本 */
static char s_title[APP_PLAYER_NAME_LEN]; /**< 歌名或文件名，末尾含格式 */
static char s_heading[APP_PLAYER_NAME_LEN + 64u + 3u]; /**< 同行歌名、歌手及格式 */
static char s_artist[64];

typedef enum {
    PLAYER_LYRIC_SYNCED,
    PLAYER_LYRIC_CATCHING_UP,
    PLAYER_LYRIC_LINE_CHANGED
} player_lyric_sync_t;

/* 追赶期间解析器可能已换句，UI 保留最后一次同步的歌词。 */
static char s_lyric_line[APP_LYRIC_LINE_BYTES];
static app_lyric_timing_t s_lyric_timing;
static uint32_t s_lyric_track_id;
static uint32_t s_lyric_position;      /**< 上次接收的播放位置，含用户偏移，单位 ms */
static uint32_t s_lyric_position_tick; /**< 该位置首次出现的 UI 时刻 */
static uint32_t s_lyric_display_elapsed; /**< 上次绘制的句内时间，单位 ms */
static int s_lyric_status = ERR_AGAIN;
static uint8_t s_lyric_suspended;
static player_lyric_sync_t s_lyric_sync_state;
/* 缺词结果仅在元数据齐全且文件系统版本一致时复用。 */
static uint32_t s_lyric_lookup_revision;
static uint8_t s_lyric_lookup_cached;
static uint32_t s_title_scroll_start;  /**< 标题滚动计时基准，使用 UI tick */
static uint32_t s_artist_scroll_start; /**< 歌手滚动起点，使用 UI tick */
static uint8_t s_title_first_scroll;   /**< 当前曲目尚未完成首轮往返 */
static uint8_t s_browser_started;   /**< 浏览器已初始化 */
static uint8_t s_browser_blocked;   /**< 进入时读卡器占用，保留空页供手动返回 */
static uint8_t s_resume_browser;    /**< 恢复挂起的目录 */
static uint8_t s_reveal_track;      /**< 浏览器就绪后定位选中的曲目 */
static uint8_t s_open_player;       /**< 浏览回调已接受播放 */
static int s_error_notice;          /**< 返回浏览器后的错误提示 */
enum { PLAYER_STOP_NOTICE_SHOWN = 0x80u };
static uint8_t s_stop_pending;      /**< 低位为停止后的操作，高位标记已显示停止结果 */
static uint8_t s_browser_kind;      /**< 上一次浏览页面的类型，用于判断能否恢复 */
static uint8_t s_playlist_id;       /**< 正在浏览的歌单 */
static uint8_t s_browser_playlist;  /**< 挂起的曲目列表所属歌单 */
static uint8_t s_playlist_mask;
static uint8_t s_playlist_navigation;
static uint8_t s_playlist_track_write_pending;
static uint32_t s_playlist_generation;
static uint16_t s_catalog_cursor = 1u;
static uint16_t s_playlist_cursor = 1u;
static uint16_t s_playlist_remove_cursor = 1u;
static uint16_t s_playlist_track_count;
enum { PLAYER_BROWSER_FILES, PLAYER_BROWSER_FAVORITES, PLAYER_BROWSER_CATALOG,
       PLAYER_BROWSER_TRACKS, PLAYER_BROWSER_ADD, PLAYER_BROWSER_REMOVE };
enum { PLAYER_PLAYLIST_STAY, PLAYER_PLAYLIST_OPEN, PLAYER_PLAYLIST_PICK,
       PLAYER_PLAYLIST_OPEN_REMOVE, PLAYER_PLAYLIST_CONFIRM_REMOVE, PLAYER_PLAYLIST_CONFIRM_DELETE };
enum {
    PLAYER_PLAYLIST_ADD_ROW = 1,
    PLAYER_PLAYLIST_REMOVE_ROW,
    PLAYER_PLAYLIST_ACTION_ROWS = PLAYER_PLAYLIST_REMOVE_ROW
};

static const wegui_string_t s_playlist_names[APP_PLAYLIST_MAX] = {
    {.str_zh_CN = "歌单 01", .str_en_US = "Playlist 01"},
    {.str_zh_CN = "歌单 02", .str_en_US = "Playlist 02"},
    {.str_zh_CN = "歌单 03", .str_en_US = "Playlist 03"},
    {.str_zh_CN = "歌单 04", .str_en_US = "Playlist 04"},
    {.str_zh_CN = "歌单 05", .str_en_US = "Playlist 05"},
    {.str_zh_CN = "歌单 06", .str_en_US = "Playlist 06"},
    {.str_zh_CN = "歌单 07", .str_en_US = "Playlist 07"},
    {.str_zh_CN = "歌单 08", .str_en_US = "Playlist 08"}
};
static uint8_t s_favorite_selected;
static uint32_t s_favorite_track_id;
#if APP_STORAGE_PARAM_EN
static uint8_t s_play_volume_dirty;
#endif
static uint8_t s_favorite_refresh;
static uint16_t s_favorite_cursor = 1u;
static uint32_t s_center_click_ms;
static uint32_t s_center_track_id;
static uint8_t s_center_pending;
static uint8_t s_center_down;
static uint8_t s_center_second;
static uint8_t s_play_actions_open;
static uint8_t s_play_action;

enum { PLAYER_ACTION_CONTINUE, PLAYER_ACTION_BACK, PLAYER_ACTION_SCREEN_OFF };

#define PLAYER_UI_DOUBLE_CLICK_MS 300u

static char *player_favorite_error(int rc)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    switch (rc) {
    case ERR_FULL: return chinese ? "收藏128/128" : "Favorites full";
    case ERR_BUSY: return chinese ? "播放器忙" : "Player busy";
    case ERR_FS_CORRUPT: return chinese ? "收藏损坏" : "Favorites damaged";
    case ERR_NO_MEM: return chinese ? "内存不足" : "Out of memory";
    case ERR_NOT_READY: return chinese ? "SD卡未就绪" : "SD not ready";
    default: return chinese ? "收藏失败" : "Favorites failed";
    }
}

static char *player_playlist_error(int rc)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    switch (rc) {
    case ERR_EXIST: return chinese ? "已在歌单" : "Already added";
    case ERR_FULL: return chinese ? "歌单已满" : "Playlist limit";
    case ERR_FS_FULL: return chinese ? "SD卡已满" : "SD card full";
    case ERR_FS_CORRUPT: return chinese ? "歌单损坏" : "Playlist damaged";
    case ERR_NOT_FOUND: return chinese ? "项目不存在" : "Item not found";
    case ERR_BUSY: return chinese ? "播放器忙" : "Player busy";
    case ERR_NO_MEM: return chinese ? "内存不足" : "Out of memory";
    case ERR_NOT_READY: return chinese ? "SD卡未就绪" : "SD not ready";
    default: return chinese ? "歌单操作失败" : "Playlist failed";
    }
}

uint8_t g_app_player_mode_selected[APP_PLAYER_MODE_COUNT];
uint8_t g_app_player_scope_selected[APP_PLAYER_SCOPE_COUNT];
uint8_t g_app_player_inline_selected;
uint8_t g_app_player_lyric_selected;
uint8_t g_app_player_spectrum_selected;
int16_t g_app_player_lyric_offset;
int16_t g_app_player_timer_minutes;
uint8_t g_app_player_finish_track;
static int16_t s_timer_edit_initial; /**< 打开滑条时的剩余时间 */
static uint8_t s_timer_edit_changed; /**< 用户实际操作过滑条 */

static void player_settings_error(const char *operation, int rc)
{
    if (rc == ERR_OK) return;
    LOG_W("%s failed: %d", operation, rc);
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                           "设置失败" : "Settings failed", PLAYER_UI_TIP_MS);
}

static void player_mode_controls(app_player_mode_t mode)
{
    unsigned i;

    for (i = 0u; i < APP_PLAYER_MODE_COUNT; i++)
        g_app_player_mode_selected[i] = i == (unsigned)mode;
}

static void player_scope_controls(app_player_scope_t scope)
{
    unsigned i;

    for (i = 0u; i < APP_PLAYER_SCOPE_COUNT; i++)
        g_app_player_scope_selected[i] = i == (unsigned)scope;
}

static void player_display_controls(uint8_t flags)
{
    g_app_player_inline_selected = (flags & APP_PLAYER_DISPLAY_INLINE) != 0u;
    g_app_player_lyric_selected = (flags & APP_PLAYER_DISPLAY_LYRIC) != 0u;
    g_app_player_spectrum_selected = (flags & APP_PLAYER_DISPLAY_SPECTRUM) != 0u;
}

void app_player_ui_settings_begin(void)
{
    app_player_mode_t mode = (app_player_mode_t)APP_PLAYER_MODE_DEFAULT;
    app_player_scope_t scope = (app_player_scope_t)APP_PLAYER_SCOPE_DEFAULT;
    uint8_t display = APP_PLAYER_DISPLAY_LYRIC;
    int rc;

    rc = app_player_get_mode(&mode);
    player_mode_controls(mode);
    player_settings_error("read play mode", rc);
    rc = app_player_get_scope(&scope);
    player_scope_controls(scope);
    player_settings_error("read play scope", rc);
    rc = app_player_get_display_flags(&display);
    player_display_controls(display);
    player_settings_error("read display mode", rc);
    rc = app_player_get_lyric_offset(&g_app_player_lyric_offset);
    player_settings_error("read lyric offset", rc);
}

/* 只读弹窗，不绑定滑条，也不提供普通清零入口。 */
void app_player_ui_listening_time(void)
{
    static char text[40];
    uint32_t seconds;
    int rc = app_player_get_listening_time(&seconds);

    if (rc != ERR_OK) {
        player_settings_error("read listening time", rc);
        return;
    }
    snprintf(text, sizeof(text), wegui.setting.language == zh_CN ?
             "%lu小时%lu分钟" : "%luh %lum",
             (unsigned long)(seconds / 3600u),
             (unsigned long)(seconds / 60u % 60u));
    wegui_push_message_tip(0, text, 4000u);
}

void app_player_ui_settings_save(void)
{
#if APP_STORAGE_PARAM_EN
    player_settings_error("save player settings", app_settings_player_save());
#endif
}

/* 再次确认已选模式仍保持勾选；不允许全部取消或同时选择多个模式。 */
void app_player_ui_mode_change(void)
{
    app_player_mode_t mode = (app_player_mode_t)APP_PLAYER_MODE_DEFAULT;
    app_player_mode_t target;
    unsigned i;
    int rc = app_player_get_mode(&mode);

    if (rc != ERR_OK) {
        player_mode_controls(mode);
        player_settings_error("read play mode", rc);
        return;
    }
    target = mode;
    for (i = 0u; i < APP_PLAYER_MODE_COUNT; i++) {
        if (i != (unsigned)mode && g_app_player_mode_selected[i]) {
            target = (app_player_mode_t)i;
            break;
        }
    }
    rc = app_player_set_mode(target);
    player_mode_controls(rc == ERR_OK ? target : mode);
    player_settings_error("set play mode", rc);
    if (rc == ERR_OK && target != mode) {
        app_player_scope_t scope;

        if (target == APP_PLAYER_MODE_RANDOM &&
            app_player_get_scope(&scope) == ERR_OK &&
            scope == APP_PLAYER_SCOPE_RECURSIVE)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "随机仅当前文件夹" : "Random mode:\ncurrent folder only",
                                   PLAYER_UI_TIP_MS);
        app_player_ui_settings_save();
    }
}

/* 保留所选范围；随机仅在当前文件夹内选歌。 */
void app_player_ui_scope_change(void)
{
    app_player_scope_t scope = (app_player_scope_t)APP_PLAYER_SCOPE_DEFAULT;
    app_player_scope_t target;
    unsigned i;
    int rc = app_player_get_scope(&scope);

    if (rc != ERR_OK) {
        player_scope_controls(scope);
        player_settings_error("read play scope", rc);
        return;
    }
    target = scope;
    for (i = 0u; i < APP_PLAYER_SCOPE_COUNT; i++) {
        if (i != (unsigned)scope && g_app_player_scope_selected[i]) {
            target = (app_player_scope_t)i;
            break;
        }
    }
    rc = app_player_set_scope(target);
    player_scope_controls(rc == ERR_OK ? target : scope);
    player_settings_error("set play scope", rc);
    if (rc == ERR_OK && target != scope) {
        app_player_mode_t mode;

        if (target == APP_PLAYER_SCOPE_RECURSIVE &&
            app_player_get_mode(&mode) == ERR_OK &&
            mode == APP_PLAYER_MODE_RANDOM)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "随机仅当前文件夹" : "Random mode:\ncurrent folder only",
                                   PLAYER_UI_TIP_MS);
        app_player_ui_settings_save();
    }
}

void app_player_ui_display_change(void)
{
    uint8_t previous = APP_PLAYER_DISPLAY_LYRIC;
    uint8_t target;
    uint8_t reduced = 0u;
    int rc = app_player_get_display_flags(&previous);

    if (rc != ERR_OK) {
        player_display_controls(previous);
        player_settings_error("read display flags", rc);
        return;
    }
    target = (g_app_player_inline_selected ? APP_PLAYER_DISPLAY_INLINE : 0u) |
             (g_app_player_lyric_selected ? APP_PLAYER_DISPLAY_LYRIC : 0u) |
             (g_app_player_spectrum_selected ? APP_PLAYER_DISPLAY_SPECTRUM : 0u);
    if (!(target & APP_PLAYER_DISPLAY_INLINE) &&
        (target & APP_PLAYER_DISPLAY_LYRIC) && (target & APP_PLAYER_DISPLAY_SPECTRUM)) {
        if (previous & APP_PLAYER_DISPLAY_INLINE) {
            target &= (uint8_t)~APP_PLAYER_DISPLAY_SPECTRUM;
            reduced = 1u;
        } else if (!(previous & APP_PLAYER_DISPLAY_SPECTRUM)) {
            target &= (uint8_t)~APP_PLAYER_DISPLAY_LYRIC;
        } else {
            target &= (uint8_t)~APP_PLAYER_DISPLAY_SPECTRUM;
        }
    }
    rc = app_player_set_display_flags(target);
    player_display_controls(rc == ERR_OK ? target : previous);
    player_settings_error("set display flags", rc);
    if (rc == ERR_OK && target != previous) {
        if (reduced)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "已关闭频谱" : "Spectrum disabled", PLAYER_UI_TIP_MS);
        app_player_ui_settings_save();
    }
}

void app_player_ui_lyric_offset_change(void)
{
    int16_t previous;
    int rc = app_player_set_lyric_offset(g_app_player_lyric_offset);

    if (rc == ERR_OK) return;
    if (app_player_get_lyric_offset(&previous) == ERR_OK)
        g_app_player_lyric_offset = previous;
    player_settings_error("set lyric offset", rc);
}

static void player_show_stop_result(int result)
{
    uint8_t chinese = wegui.setting.language == zh_CN;

    if (result != ERR_OK) LOG_W("stop playback failed: %d", result);
    wegui_push_message_tip(0, result == ERR_OK ?
                           (chinese ? "已结束播放" : "Playback ended") :
                           (chinese ? "结束播放失败" : "Stop failed"), PLAYER_UI_TIP_MS);
}

static void player_run_stop_action(app_player_ui_stop_action_t action)
{
    switch (action) {
#if APP_USB_MSC_EN
    case APP_PLAYER_UI_STOP_FOR_USB_READER: app_storage_enable_reader(); break;
#endif
#if APP_USB_AUDIO_EN
    case APP_PLAYER_UI_STOP_FOR_USB_AUDIO: app_storage_enable_audio(); break;
#endif
    case APP_PLAYER_UI_STOP_FOR_REBOOT: app_sys_reboot_after_stop(); break;
    default: break;
    }
}

static void player_poll_stop_notice(void)
{
    int result;

    if (!s_stop_pending || wegui.tip.state != FREE || app_ui_screen_is_obscured()) return;
    if (s_stop_pending & PLAYER_STOP_NOTICE_SHOWN) {
        app_player_ui_stop_action_t action =
            (app_player_ui_stop_action_t)(s_stop_pending & ~PLAYER_STOP_NOTICE_SHOWN);

        s_stop_pending = 0u;
        if (app_player_ui_require_stopped()) player_run_stop_action(action);
        return;
    }
    if (app_player_get_stop_result(&result) != ERR_OK) return;
    if (result == ERR_OK && s_stop_pending != APP_PLAYER_UI_STOP_ONLY)
        s_stop_pending |= PLAYER_STOP_NOTICE_SHOWN;
    else
        s_stop_pending = 0u;
    player_show_stop_result(result);
}

/* 播放器的异步结果由 UI 任务显示。 */
void app_player_ui_results_update(void)
{
    uint8_t pending, id;
    app_playlist_action_t action;
    int result;

    if (app_favorites_result(&pending, &result) == ERR_OK) {
        s_favorite_track_id = 0u;
        s_favorite_refresh = 1u;
        if (result != ERR_OK) {
            LOG_W("favorite update failed: %d", result);
            wegui_push_message_tip(0, player_favorite_error(result), PLAYER_UI_TIP_MS);
        } else {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                (pending ? "已收藏" : "取消收藏") :
                (pending ? "Added to favorites" : "Favorite removed"), PLAYER_UI_TIP_MS);
        }
    }
    if (app_playlist_result(&id, &action, &result) == ERR_OK) {
        uint8_t chinese = wegui.setting.language == zh_CN;
        uint8_t refresh = 0u;
        char *tip = player_playlist_error(result);

        if (action == APP_PLAYLIST_CREATE || action == APP_PLAYLIST_DELETE)
            refresh = wegui.menu == &m_music_playlists;
        else if (action == APP_PLAYLIST_ADD || action == APP_PLAYLIST_REMOVE) {
            s_playlist_track_write_pending = 0u;
            refresh = s_playlist_id == id && (wegui.menu == &m_music_playlist_tracks ||
                                              wegui.menu == &m_music_playlist_remove);
        }
        if (result == ERR_OK) {
            switch (action) {
            case APP_PLAYLIST_CREATE: tip = chinese ? "歌单已建立" : "Playlist created"; break;
            case APP_PLAYLIST_DELETE: tip = chinese ? "歌单已删除" : "Playlist deleted"; break;
            case APP_PLAYLIST_REMOVE: tip = chinese ? "已移出歌单" : "Track removed"; break;
            default: tip = chinese ? "已加入歌单" : "Track added"; break;
            }
        } else if (result == ERR_FULL && action == APP_PLAYLIST_CREATE)
            tip = chinese ? "最多8个歌单" : "Max 8 playlists";
        if (refresh) {
            /* 先刷新窗口，再显示结果，避免浏览器刷新盖住写入提示。 */
            if (fb_is_active()) {
                if (wegui.menu == &m_music_playlists) s_catalog_cursor = fb_get_index();
                else if (wegui.menu == &m_music_playlist_remove) s_playlist_remove_cursor = fb_get_index();
                else s_playlist_cursor = fb_get_index();
            }
            s_browser_started = 0u;
            app_player_ui_browser_loop();
        }
        wegui_push_message_tip(0, tip, action == APP_PLAYLIST_ADD && result == ERR_OK ?
                               500u : PLAYER_UI_TIP_MS);
    }
    player_poll_stop_notice();
#if APP_SHELL_EN
    player_poll_shell_audio();
#endif
}

void app_player_ui_timer_begin(void)
{
    app_player_timer_t timer = {0};
    int rc = app_player_get_stop_timer(&timer);

    g_app_player_timer_minutes = (int16_t)timer.minutes;
    g_app_player_finish_track = timer.finish_track;
    m_music_timer_remaining.discribe.str_zh_CN = timer.expired ?
        (timer.finish_track ? "1.播完本曲" : "1.已到时") : "1.剩余分钟";
    m_music_timer_remaining.discribe.str_en_US = timer.expired ?
        (timer.finish_track ? "1.Finishing" : "1.Timer Expired") : "1.Minutes Left";
    player_settings_error("read stop timer", rc);
}

/* 编辑期间仅冻结显示值，播放器中的真实倒计时继续。 */
void app_player_ui_timer_loop(void)
{
    if (wegui.tip.state == FREE) app_player_ui_timer_begin();
}

void app_player_ui_timer_edit_begin(void)
{
    app_player_ui_timer_begin();
    s_timer_edit_initial = g_app_player_timer_minutes;
    s_timer_edit_changed = 0u;
    wegui.tip.show_Value = g_app_player_timer_minutes;
    wegui.tip.change_way = VALUE_DONE_AND_UPDATE;
}

void app_player_ui_timer_edit_change(void)
{
    s_timer_edit_changed = 1u;
}

void app_player_ui_timer_edit_save(void)
{
    app_player_timer_t timer;
    int rc;

    if (!s_timer_edit_changed) return;
    /* 正数改回原值不续期；到时后主动调回 0 则取消等待本曲结束。 */
    if (g_app_player_timer_minutes == s_timer_edit_initial && g_app_player_timer_minutes) return;
    rc = app_player_get_stop_timer(&timer);
    if (rc == ERR_OK)
        rc = app_player_set_stop_timer((uint16_t)g_app_player_timer_minutes, timer.finish_track);
    player_settings_error("set stop timer", rc);
}

void app_player_ui_finish_track_change(void)
{
    int rc = app_player_set_finish_track(g_app_player_finish_track);

    player_settings_error("set finish track", rc);
    app_player_ui_timer_begin();
}

uint8_t app_player_ui_require_stopped(void)
{
    if (!app_player_is_busy()) return 1u;
    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                           "请先结束播放" : "End playback first", PLAYER_UI_TIP_MS);
    return 0u;
}

static char *player_startup_error_text(void)
{
    uint8_t chinese = wegui.setting.language == zh_CN;

    switch (app_player_startup_status()) {
    case APP_PLAYER_STARTUP_AUDIO_FAILED:
        return chinese ? "音频芯片\n初始化失败" : "Audio chip\ninit failed";
    case APP_PLAYER_STARTUP_FAILED:
        return chinese ? "播放器未就绪" : "Player not ready";
    default:
        return NULL;
    }
}

static const char *player_error_reason(const app_player_failure_t *failure, char *reason, size_t size)
{
    int rc = failure->error;
    audio_failure_stage_t stage = failure->stage;
    const audio_reject_info_t *rejection = &failure->rejection;
    const char *format = NULL;
    uint8_t chinese = wegui.setting.language == zh_CN;

    if (rc == ERR_NOT_SUPPORT) {
        switch (rejection->reason) {
        case AUDIO_REJECT_BITS:
            format = chinese ? "不支持%lu位音频" : "%lu-bit unsupported";
            break;
        case AUDIO_REJECT_RATE:
            format = chinese ? "不支持%luHz" : "%lu Hz unsupported";
            break;
        case AUDIO_REJECT_CHANNELS:
            format = chinese ? "不支持%lu声道" : "%lu ch unsupported";
            break;
        case AUDIO_REJECT_BLOCK:
            format = chinese ? "不支持块长%lu" : "Bad block size %lu";
            break;
        case AUDIO_REJECT_TOTAL_SAMPLES:
            return chinese ? "缺少采样总数" : "No sample count";
        case AUDIO_REJECT_WAV_ENCODING:
            return chinese ? "WAV仅支持PCM" : "WAV requires PCM";
        case AUDIO_REJECT_WAV_BITS:
            return chinese ? "WAV仅支持16位" : "WAV requires 16-bit";
        default:
            break;
        }
        if (format) {
            snprintf(reason, size, format, (unsigned long)rejection->value);
            return reason;
        }
    }
    if (rc == ERR_NO_MEM) return chinese ? "内存不足" : "Out of memory";
    if (rc == ERR_ACK) return chinese ? "音频芯片无响应" : "Audio chip no reply";
    if (stage == AUDIO_FAILURE_OUTPUT)
        return rc == ERR_TIMEOUT ? (chinese ? "音频输出超时" : "Audio out timed out") :
                                   (chinese ? "音频输出异常" : "Audio output error");
    switch (rc) {
    case ERR_NOT_SUPPORT: return chinese ? "暂不支持此格式" : "Unsupported format";
    case ERR_BUSY: return chinese ? "播放器忙" : "Player busy";
    case ERR_LOCKED:
#if APP_USB_AUDIO_EN
        if (stage == AUDIO_FAILURE_NONE) return chinese ? "请先关声卡" : "Turn off USB audio";
#endif
        return chinese ? "文件占用中" : "File in use";
    case ERR_RANGE:
        if (stage == AUDIO_FAILURE_OPEN) return chinese ? "文件过大" : "File too large";
        if (stage == AUDIO_FAILURE_NONE) return chinese ? "文件路径过长" : "Path too long";
        break;
    case ERR_NOT_READY: {
        app_player_media_t media;

        if (app_player_startup_status() == APP_PLAYER_STARTUP_AUDIO_FAILED)
            return chinese ? "音频芯片初始化失败" : "Audio chip failed";
        if (app_player_get_media(&media) == ERR_OK && media != APP_PLAYER_MEDIA_READY)
            return app_storage_sd_unavailable_text(0u);
        return chinese ? "播放未就绪" : "Playback not ready";
    }
    case ERR_NOT_FOUND:
    case ERR_FS_NOENT: return chinese ? "文件不存在" : "File not found";
    case ERR_PERM: return chinese ? "文件无法访问" : "File access denied";
    case ERR_FS_CORRUPT: return chinese ? "存储数据损坏" : "Data damaged";
    case ERR_IO:
        return stage == AUDIO_FAILURE_OPEN ? (chinese ? "文件打开失败" : "Cannot open file") :
                                             (chinese ? "文件读取失败" : "Cannot read file");
    case ERR_TIMEOUT: return chinese ? "文件访问超时" : "File access timeout";
    case ERR_FRAME:
    case ERR_CRC:
        return stage == AUDIO_FAILURE_HEADER ? (chinese ? "音频文件格式异常" : "Invalid audio file") :
                                              (chinese ? "解码异常" : "Decoding error");
    default: break;
    }
    snprintf(reason, size, chinese ? "错误码 %d" : "Error %d", rc);
    return reason;
}

/* 提示内容由 UI 任务保留到弹窗关闭。 */
char *app_player_ui_error_text(const app_player_failure_t *failure)
{
    char reason[48];
    uint8_t chinese = wegui.setting.language == zh_CN;

    if (failure->card_removed)
        return chinese ? "播放中断\nSD卡已拔出" : "Playback stopped\nSD card removed";
    return app_ui_screen_message_text(chinese ? "播放失败\n%s" : "Playback failed\n%s",
                                      player_error_reason(failure, reason, sizeof(reason)));
}

static char *player_request_error_text(int rc)
{
    app_player_failure_t failure = {0};
    failure.error = rc;
    return app_player_ui_error_text(&failure);
}

/* 浏览回调只提交请求，页面切换延后到 UI 循环 */
static void player_file_selected(const char *path)
{
    uint8_t favorites = wegui.menu == &m_music_favorites;
    uint8_t playlist = wegui.menu == &m_music_playlist_tracks;
    uint32_t size;
    app_player_failure_t failure;
    uint32_t previous_failure = app_player_get_failure(&failure) == ERR_OK ? failure.sequence : 0u;
    int rc = favorites || playlist ? fs_svc_stat(path, &size) : ERR_OK;

    if (rc == ERR_OK) {
        if (playlist) rc = app_player_play_playlist(path, s_playlist_id, s_playlist_generation);
        else rc = favorites ? app_player_play_favorite(path) : app_player_play(path);
    }

    if (rc != ERR_OK) {
        /* 已进入最终失败的请求交给全局提醒，避免页面与后台各弹一次。 */
        if (app_player_get_failure(&failure) != ERR_OK || failure.sequence == previous_failure)
            wegui_push_message_tip(0, player_request_error_text(rc), PLAYER_UI_TIP_MS);
        return;
    }
    if (favorites) s_favorite_cursor = fb_get_index();
    m_music_play.fatherMenu = wegui.menu;
    s_open_player = 1u;
}

void app_player_ui_now_playing(void)
{
    if (!app_player_is_busy()) {
        char *text = player_startup_error_text();

        if (!text) {
            app_player_get_snapshot(&s_view);
            if (s_view.state == APP_PLAYER_ERROR) {
                app_player_failure_t failure = {0};
                failure.error = s_view.error;
                failure.rejection = s_view.meta.rejection;
                failure.stage = s_view.error_stage;
                failure.card_removed = s_view.card_removed;
                text = app_player_ui_error_text(&failure);
            } else {
                text = wegui.setting.language == zh_CN ? "暂无播放" : "No playback";
            }
        }
        wegui_push_message_tip(0, text, PLAYER_UI_TIP_MS);
        return;
    }
    /* 串口可从任意页面打开播放页，返回路径从音乐菜单重新开始。 */
    if (wegui.menu != &m_music) wegui.menuHistoryRing.Lenght = 0u;
    m_music_play.fatherMenu = &m_music;
    wegui_enter_menu(&m_music_play);
}

#if APP_SHELL_EN
static void player_shell_play(const char *path)
{
    app_player_failure_t failure;
    uint32_t previous_failure = app_player_get_failure(&failure) == ERR_OK ? failure.sequence : 0u;
    int rc = fs_svc_is_dir(path);

    if (rc > 0) rc = ERR_PARAM;
    if (rc == ERR_OK) rc = app_player_play(path);
    if (rc == ERR_OK) {
        if (wegui.menu != &m_music_play) app_player_ui_now_playing();
    } else if (app_player_get_failure(&failure) != ERR_OK || failure.sequence == previous_failure) {
        char *text = player_request_error_text(rc);
        LOG_E("audio_play: %s (%d)", text, rc);
        wegui_push_message_tip(0, text, PLAYER_UI_TIP_MS);
    }
}

/* UI 任务串行执行操作，处理完成前拒绝覆盖参数。 */
static void player_poll_shell_audio(void)
{
    player_shell_action_t action;
    int rc;

    os_svc_enter_critical();
    s_shell_audio_ready = 1u;
    action = s_shell_audio_action;
    os_svc_exit_critical();
    if (action == PLAYER_SHELL_NONE) return;

    switch (action) {
    case PLAYER_SHELL_PLAY:
        player_shell_play(s_shell_audio_arg.path);
        break;
    case PLAYER_SHELL_VOLUME:
        rc = app_player_set_volume((uint8_t)s_shell_audio_arg.value);
        if (rc != ERR_OK) LOG_E("audio_volume: error %d", rc);
        break;
    case PLAYER_SHELL_SEEK:
        rc = app_player_seek_current(s_shell_audio_arg.value);
        if (rc == ERR_OK) LOG_I("audio_seek: target %lu ms", (unsigned long)s_shell_audio_arg.value);
        else LOG_E("audio_seek: error %d", rc);
        break;
    case PLAYER_SHELL_PAUSE:
    case PLAYER_SHELL_RESUME: {
        uint8_t pause = action == PLAYER_SHELL_PAUSE;

        rc = app_player_set_paused(pause);
        if (rc == ERR_OK) LOG_I("audio: %s", pause ? "paused" : "playing");
        else LOG_E("%s: error %d", pause ? "audio_pause" : "audio_resume", rc);
        break;
    }
    default:
        break;
    }

    os_svc_enter_critical();
    s_shell_audio_action = PLAYER_SHELL_NONE;
    os_svc_exit_critical();
}
#endif

void app_player_ui_stop_then(app_player_ui_stop_action_t action)
{
    if (s_stop_pending && s_stop_pending != APP_PLAYER_UI_STOP_ONLY) return;
    if (action != APP_PLAYER_UI_STOP_ONLY && !s_stop_pending && !app_player_is_busy()) {
        player_run_stop_action(action);
        return;
    }

    int rc = app_player_request_stop();

    if (rc == ERR_OK || (rc == ERR_NOT_READY && s_stop_pending)) {
        s_stop_pending = (uint8_t)action;
    } else if (rc == ERR_NOT_READY) {
        if (action == APP_PLAYER_UI_STOP_ONLY)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "暂无播放" : "No playback",
                                   PLAYER_UI_TIP_MS);
        else
            player_run_stop_action(action);
    } else {
        player_show_stop_result(rc);
    }
}

void app_player_ui_stop(void)
{
    app_player_ui_stop_then(APP_PLAYER_UI_STOP_ONLY);
}

/* 曲目定位与歌单移出确认互斥，共用路径缓冲区。提交移出时存储模块会复制路径。 */
static char s_browser_action_path[FB_PATH_LEN];
static uint32_t s_playlist_remove_scroll_start;

static uint8_t player_browser_kind(void)
{
    if (wegui.menu == &m_music_favorites) return PLAYER_BROWSER_FAVORITES;
    if (wegui.menu == &m_music_playlists) return PLAYER_BROWSER_CATALOG;
    if (wegui.menu == &m_music_playlist_tracks) return PLAYER_BROWSER_TRACKS;
    if (wegui.menu == &m_music_playlist_add) return PLAYER_BROWSER_ADD;
    if (wegui.menu == &m_music_playlist_remove) return PLAYER_BROWSER_REMOVE;
    return PLAYER_BROWSER_FILES;
}

static void player_playlist_tip(int rc)
{
    if (rc != ERR_OK) wegui_push_message_tip(0, player_playlist_error(rc), PLAYER_UI_TIP_MS);
}

static void player_enter_menu(menu_t *menu)
{
    menu_history_t history = {wegui_mlist_get_cursor_id(), mList_par.list_y_offset_target};

    Push_menu_historyPar(history);
    wegui_enter_menu(menu);
}

static void player_playlist_confirm_begin(void)
{
    player_enter_menu(&m_music_playlist_confirm);
    wegui_mlist_set_cursor_id(1u);
    wegui_wait_key_release();
}

void app_player_ui_playlist_confirm(void)
{
    int rc = app_player_delete_playlist(s_playlist_id, s_playlist_generation);

    if (rc == ERR_OK) {
        (void)Pop_menu_historyPar(); /* 同时退出确认和曲目页。 */
        (void)Pop_menu_historyPar();
        wegui_enter_menu(&m_music_playlists);
    }
    player_playlist_tip(rc);
}

static int player_playlist_write_track(app_playlist_action_t action, const char *path)
{
    int rc = app_playlist_request(s_playlist_id, action, path, s_playlist_generation);

    if (rc == ERR_OK) s_playlist_track_write_pending = 1u;
    return rc;
}

static void player_playlist_open_remove_confirm(void)
{
    m_music_playlist_remove_confirm.fatherMenu = wegui.menu;
    player_enter_menu(&m_music_playlist_remove_confirm);
    wegui_wait_key_release();
}

static int player_favorite_count(uint16_t *count)
{
    int rc = app_favorites_count(count);
    if (rc != ERR_OK) s_error_notice = rc;
    return rc;
}

static int player_favorite_path(uint16_t index, char *path, uint32_t size)
{
    int rc = app_favorites_get(index, path, size, NULL);
    if (rc != ERR_OK) s_error_notice = rc;
    return rc;
}

static const fb_list_source_t s_favorite_source = {
    player_favorite_count, player_favorite_path
};

/* 目录第一行新建，后续按 SD 卡目录位图显示现有歌单。 */
static int player_playlist_catalog_count(uint16_t *count)
{
    uint8_t id;
    int rc = app_playlist_catalog(s_playlist_generation, &s_playlist_mask);

    if (rc != ERR_OK) return rc;
    *count = 1u;
    for (id = 0u; id < APP_PLAYLIST_MAX; id++)
        if (s_playlist_mask & (1u << id)) (*count)++;
    return ERR_OK;
}

static uint8_t player_playlist_catalog_id(uint16_t index)
{
    uint8_t id;

    if (index < 2u) return 0u;
    for (id = 1u; id <= APP_PLAYLIST_MAX; id++)
        if ((s_playlist_mask & (1u << (id - 1u))) && --index == 1u) return id;
    return 0u;
}

static int player_playlist_catalog_path(uint16_t index, char *path, uint32_t size)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    const char *label;

    if (index == 1u)
        label = chinese ? "新建歌单" : "New Playlist";
    else {
        uint8_t id = player_playlist_catalog_id(index);
        if (!id) return ERR_RANGE;
        label = wegui_get_string(s_playlist_names[id - 1u], wegui.setting.language);
    }
    if (strlen(label) >= size) return ERR_RANGE;
    strcpy(path, label);
    return ERR_OK;
}

static void player_playlist_catalog_selected(const char *path)
{
    uint16_t index = fb_get_index();
    uint8_t id;
    (void)path;

    if (index == 1u) {
        player_playlist_tip(app_playlist_request(APP_PLAYLIST_NONE, APP_PLAYLIST_CREATE,
                                                  NULL, s_playlist_generation));
        return;
    }
    id = player_playlist_catalog_id(index);
    if (id) {
        s_playlist_id = id;
        s_playlist_cursor = 1u;
        s_playlist_navigation = PLAYER_PLAYLIST_OPEN;
    }
}

static const fb_list_source_t s_playlist_catalog_source = {
    player_playlist_catalog_count, player_playlist_catalog_path
};

static int player_playlist_song_path(uint16_t index, char *path, uint32_t size)
{
    return app_playlist_get(s_playlist_id, index, path, size, NULL);
}

static int player_playlist_remove_count(uint16_t *count)
{
    int rc = app_playlist_count(s_playlist_id, count);

    if (rc == ERR_OK) {
        uint8_t empty = *count == 0u;
        m_music_playlist_remove.titel.str_zh_CN = empty ? "歌单暂无歌曲" : "移出歌曲";
        m_music_playlist_remove.titel.str_en_US = empty ? "No tracks" : "Remove Tracks";
#if WEGUI_FB_EN
        m_music_playlist_remove.subMenu = empty ? NULL : fb_slots;
#endif
    }
    return rc;
}

/* 添加和移出入口在曲目之前，删除整个歌单在末尾。 */
static int player_playlist_track_count(uint16_t *count)
{
    int rc = app_playlist_count(s_playlist_id, count);

    if (rc == ERR_FS_CORRUPT) {
        s_error_notice = rc;
        *count = 0u;  /* 仍提供删除入口，允许重新建立。 */
    } else if (rc != ERR_OK) return rc;
    s_playlist_track_count = *count;
    *count += PLAYER_PLAYLIST_ACTION_ROWS + 1u;
    return ERR_OK;
}

static int player_playlist_track_path(uint16_t index, char *path, uint32_t size)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    const char *label;
    if (index == PLAYER_PLAYLIST_ADD_ROW) label = chinese ? "添加歌曲" : "Add Tracks";
    else if (index == PLAYER_PLAYLIST_REMOVE_ROW) label = chinese ? "移出歌曲" : "Remove Tracks";
    else if (index == s_playlist_track_count + PLAYER_PLAYLIST_ACTION_ROWS + 1u)
        label = chinese ? "删除歌单" : "Delete Playlist";
    else return player_playlist_song_path((uint16_t)(index - PLAYER_PLAYLIST_ACTION_ROWS), path, size);
    if (strlen(label) >= size) return ERR_RANGE;
    strcpy(path, label);
    return ERR_OK;
}

static void player_playlist_track_selected(const char *path)
{
    uint16_t index = fb_get_index();

    if (index == PLAYER_PLAYLIST_ADD_ROW) s_playlist_navigation = PLAYER_PLAYLIST_PICK;
    else if (index == PLAYER_PLAYLIST_REMOVE_ROW) s_playlist_navigation = PLAYER_PLAYLIST_OPEN_REMOVE;
    else if (index == s_playlist_track_count + PLAYER_PLAYLIST_ACTION_ROWS + 1u)
        s_playlist_navigation = PLAYER_PLAYLIST_CONFIRM_DELETE;
    else if (s_playlist_track_write_pending) player_playlist_tip(ERR_BUSY);
    else player_file_selected(path);
}

static void player_playlist_remove_selected(const char *path)
{
    /* 写入结果返回前，列表窗口可能仍显示上一版曲目顺序。 */
    if (s_playlist_track_write_pending) {
        player_playlist_tip(ERR_BUSY);
        return;
    }
    strcpy(s_browser_action_path, path);
    s_playlist_navigation = PLAYER_PLAYLIST_CONFIRM_REMOVE;
}

static void player_playlist_add_selected(const char *path)
{
    if (!app_player_path_playable(path)) {
        wegui_push_message_tip(0, player_request_error_text(ERR_NOT_SUPPORT), PLAYER_UI_TIP_MS);
        return;
    }
    player_playlist_tip(player_playlist_write_track(APP_PLAYLIST_ADD, path));
}

static const fb_list_source_t s_playlist_track_source = {
    player_playlist_track_count, player_playlist_track_path
};

static const fb_list_source_t s_playlist_remove_source = {
    player_playlist_remove_count, player_playlist_song_path
};

static void player_playlist_leave_media(void)
{
    if (s_browser_kind == PLAYER_BROWSER_CATALOG) {
        (void)wegui_mlist_Back_menu();
        return;
    }
    if (s_browser_kind == PLAYER_BROWSER_ADD || s_browser_kind == PLAYER_BROWSER_REMOVE)
        (void)Pop_menu_historyPar();
    (void)Pop_menu_historyPar();
    wegui_enter_menu(&m_music_playlists);
    (void)wegui_mlist_Back_menu();
}

/* 平铺列表复用浏览器窗口与上次光标。 */
static int player_favorites_begin(void)
{
    int rc = fb_list_begin(&s_favorite_source);

    if (rc != ERR_OK) return rc;
    fb_set_cursor(NULL, s_favorite_cursor);
    return ERR_OK;
}

/* 浏览器资源由循环在介质确认就绪后建立 */
void app_player_ui_browser_begin(void)
{
    uint8_t kind = player_browser_kind();
    if (kind != s_browser_kind ||
        (kind == PLAYER_BROWSER_TRACKS && s_playlist_id != s_browser_playlist))
        s_resume_browser = 0u;
    s_browser_kind = kind;
    s_browser_playlist = s_playlist_id;
    s_browser_started = 0u;
    s_open_player = 0u;
    s_browser_blocked = 0u;
    s_playlist_navigation = PLAYER_PLAYLIST_STAY;
    if (kind == PLAYER_BROWSER_CATALOG) s_playlist_generation = 0u;
    else if (kind == PLAYER_BROWSER_TRACKS && s_playlist_id && s_playlist_id <= APP_PLAYLIST_MAX)
        m_music_playlist_tracks.titel = s_playlist_names[s_playlist_id - 1u];
#if APP_USB_MSC_EN
    if (g_app_storage_usb_on) {
        s_browser_blocked = 1u;
        s_resume_browser = 0u;
        s_reveal_track = 0u;
        fb_set_path(APP_SD0_DRIVE);
        fb_set_callback(NULL);
        fb_begin();
        s_browser_started = 1u;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "请从电脑\n安全弹出SD卡" : "Safely eject SD\non the computer", PLAYER_UI_TIP_MS);
    }
#endif
}

/* 统一处理进入、恢复及介质离线 */
void app_player_ui_browser_loop(void)
{
    app_player_media_t media;
    char *text;
    uint32_t generation;
    uint8_t navigation;
    int rc;
    if (s_browser_blocked) return;

    text = player_startup_error_text();
    if (!text) {
        rc = app_player_get_media(&media);
        if (rc == ERR_BUSY) return;
        if (rc != ERR_OK || media != APP_PLAYER_MEDIA_READY)
            text = app_storage_sd_unavailable_text(1u);
    }
    if (text) {
        s_error_notice = ERR_OK;
        if (s_reveal_track) (void)wegui_mlist_Back_menu();
        else if (s_browser_kind >= PLAYER_BROWSER_CATALOG) player_playlist_leave_media();
        else wegui_enter_menu(&m_music);
        wegui_push_message_tip(0, text, PLAYER_UI_TIP_MS);
        return;
    }
    if (s_browser_kind >= PLAYER_BROWSER_CATALOG) {
        rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);
        if (rc != ERR_OK || (s_playlist_generation && s_playlist_generation != generation)) {
            player_playlist_leave_media();
            player_playlist_tip(rc == ERR_OK ? ERR_NOT_READY : rc);
            return;
        }
        s_playlist_generation = generation;
    }
    if (s_open_player) {
        wegui_enter_menu(&m_music_play);
        return;
    }
    navigation = s_playlist_navigation;
    s_playlist_navigation = PLAYER_PLAYLIST_STAY;
    switch (navigation) {
    case PLAYER_PLAYLIST_OPEN:
        player_enter_menu(&m_music_playlist_tracks);
        return;
    case PLAYER_PLAYLIST_PICK:
        player_enter_menu(&m_music_playlist_add);
        return;
    case PLAYER_PLAYLIST_OPEN_REMOVE:
        s_playlist_remove_cursor = 1u;
        player_enter_menu(&m_music_playlist_remove);
        return;
    case PLAYER_PLAYLIST_CONFIRM_REMOVE:
        player_playlist_open_remove_confirm();
        return;
    case PLAYER_PLAYLIST_CONFIRM_DELETE:
        player_playlist_confirm_begin();
        return;
    default:
        break;
    }
    if (!s_browser_started) {
        PLAYER_PERF_START();
        fb_set_callback(s_browser_kind == PLAYER_BROWSER_CATALOG ? player_playlist_catalog_selected :
                        s_browser_kind == PLAYER_BROWSER_TRACKS ? player_playlist_track_selected :
                        s_browser_kind == PLAYER_BROWSER_ADD ? player_playlist_add_selected :
                        s_browser_kind == PLAYER_BROWSER_REMOVE ? player_playlist_remove_selected :
                        player_file_selected);
        if (s_resume_browser) {
            fb_resume();
        } else if (s_browser_kind == PLAYER_BROWSER_FAVORITES) {
            rc = player_favorites_begin();
            if (rc != ERR_OK) {
                s_error_notice = ERR_OK;
                wegui_enter_menu(&m_music);
                wegui_push_message_tip(0, player_favorite_error(rc), PLAYER_UI_TIP_MS);
                return;
            }
        } else if (s_browser_kind == PLAYER_BROWSER_CATALOG ||
                   s_browser_kind == PLAYER_BROWSER_TRACKS || s_browser_kind == PLAYER_BROWSER_REMOVE) {
            const fb_list_source_t *source = &s_playlist_track_source;
            uint16_t cursor = s_playlist_cursor;

            if (s_browser_kind == PLAYER_BROWSER_CATALOG) {
                source = &s_playlist_catalog_source;
                cursor = s_catalog_cursor;
            } else if (s_browser_kind == PLAYER_BROWSER_REMOVE) {
                source = &s_playlist_remove_source;
                cursor = s_playlist_remove_cursor;
            }
            rc = fb_list_begin(source);
            if (rc != ERR_OK) {
                (void)wegui_mlist_Back_menu();
                player_playlist_tip(rc);
                return;
            }
            fb_set_cursor(NULL, cursor);
        } else {
            fb_set_path(APP_SD0_DRIVE);
            fb_begin();
        }
        s_resume_browser = 0u;
        s_browser_started = 1u;
        if (s_reveal_track) {
            s_reveal_track = 0u;
            rc = fb_reveal_file(APP_SD0_DRIVE, s_browser_action_path);
            if (rc != ERR_OK)
                wegui_push_message_tip(0, player_request_error_text(rc), PLAYER_UI_TIP_MS);
        }
        if (s_browser_kind == PLAYER_BROWSER_FAVORITES) {
            uint16_t count;
            if (app_favorites_count(&count) == ERR_OK && !count)
                wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                       "暂无收藏" : "No favorites", PLAYER_UI_TIP_MS);
        }
        PLAYER_PERF_RECORD(PLAYER_PERF_LIST);
    }
    if (s_browser_kind == PLAYER_BROWSER_FAVORITES && s_favorite_refresh) {
        fb_suspend();
        fb_resume();
        s_favorite_refresh = 0u;
    }
    if (s_error_notice) {
        char *error = s_browser_kind == PLAYER_BROWSER_FAVORITES ? player_favorite_error(s_error_notice) :
                      s_browser_kind == PLAYER_BROWSER_TRACKS ? player_playlist_error(s_error_notice) :
                      player_request_error_text(s_error_notice);
        wegui_push_message_tip(0, error, PLAYER_UI_TIP_MS);
        s_error_notice = ERR_OK;
    }
}

/* 进入播放页时保留目录与光标，其他退出释放浏览资源 */
void app_player_ui_browser_quit(void)
{
    s_reveal_track = 0u;
    if (fb_is_active()) {
        if (s_browser_kind == PLAYER_BROWSER_FAVORITES) s_favorite_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_TRACKS) s_playlist_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_REMOVE) s_playlist_remove_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_CATALOG) s_catalog_cursor = fb_get_index();
    }
    if (s_open_player) {
        fb_suspend();
        s_resume_browser = 1u;
    } else {
        fb_quit();
        s_resume_browser = 0u;
    }
    s_browser_started = 0u;
}

/* 当前快照对应的歌名/歌手显示文本（不含拷贝） */
static const char *player_title_text(void)
{
    return s_view.meta.title[0] ? s_view.meta.title : s_view.name;
}

static const char *player_artist_text(void)
{
    return s_view.meta.artist[0] ? s_view.meta.artist :
        (wegui.setting.language == zh_CN ? "未知歌手" : "Unknown artist");
}

/* 优先显示实际解码格式；标签尚未就绪时使用文件扩展名。 */
static const char *player_format_suffix(void)
{
    const char *suffix;

    switch (s_view.meta.format) {
    case AUDIO_FORMAT_MP3: return ".mp3";
    case AUDIO_FORMAT_WAV: return ".wav";
    case AUDIO_FORMAT_PCM: return ".pcm";
    case AUDIO_FORMAT_FLAC: return ".flac";
    default:
        suffix = strrchr(s_view.name, '.');
        return suffix ? suffix : "";
    }
}

static void player_copy_lyric(const char *text)
{
    if (!text) text = "";
    strncpy(s_lyric_line, text, sizeof(s_lyric_line) - 1u);
    s_lyric_line[sizeof(s_lyric_line) - 1u] = '\0';
}

typedef struct {
    const char *text;
    uint16_t y;
    uint16_t width;
    uint16_t offset;
    int16_t x;
} player_text_row_t;

static player_text_row_t s_text_rows[3];
static uint8_t s_text_ready; /**< 熄屏后须重新准备字形再绘制 */
#if WEGUI_FONT_CHINESE_EN == 2
static uint8_t s_font_dirty;
#endif

static void player_update_rows(void);

/* 两行分别重置计时；换曲时即使文本相同，也从句首重新展示。 */
static void player_update_texts(uint8_t track_changed)
{
    const char *title = player_title_text();
    const char *artist = player_artist_text();
    const char *suffix = player_format_suffix();
    const char *dot = strrchr(title, '.');
    char display_title[sizeof(s_title)];
    uint32_t title_len = (uint32_t)strlen(title);
    uint32_t suffix_len = (uint32_t)strlen(suffix);
    uint8_t changed = 0u;

    /* 文件名自带扩展名时先去掉，再把格式统一放到显示内容末尾。 */
    if (dot && (!s_view.meta.title[0] || strcmp(dot, suffix) == 0))
        title_len = (uint32_t)(dot - title);
    if (title_len + suffix_len >= sizeof(s_title)) {
        title_len = sizeof(s_title) - suffix_len - 1u;
        while (title_len && ((uint8_t)title[title_len] & 0xC0u) == 0x80u) title_len--;
    }
    snprintf(display_title, sizeof(display_title), "%.*s%s", (int)title_len, title, suffix);
    if (track_changed) s_title_first_scroll = 1u;
    if (track_changed || strcmp(s_title, display_title) != 0) {
        strcpy(s_title, display_title);
        if (track_changed || !s_title_first_scroll)
            s_title_scroll_start = os_svc_get_tick_ms();
        changed = 1u;
    }
    if (track_changed || strcmp(s_artist, artist) != 0) {
        strcpy(s_artist, artist);
        s_artist_scroll_start = os_svc_get_tick_ms();
        changed = 1u;
    }
    if (changed) {
        snprintf(s_heading, sizeof(s_heading), "%.*s - %s%s", (int)title_len, title, s_artist, suffix);
        if (!s_title_first_scroll && (s_view.display_flags & APP_PLAYER_DISPLAY_INLINE))
            s_title_scroll_start = os_svc_get_tick_ms();
#if WEGUI_FONT_CHINESE_EN == 2
        s_font_dirty = 1u;
#endif
    }
}

static void player_lyric_sync(void)
{
    char path[128];
    int rc;

#if WEGUI_FONT_CHINESE_EN == 2
    s_font_dirty = 1u;
#endif
    s_lyric_sync_state = PLAYER_LYRIC_SYNCED;
    s_lyric_suspended = 0u;
    s_lyric_lookup_cached = 0u;
    s_lyric_track_id = s_view.track_id;
    s_lyric_position = UINT32_MAX;
    s_lyric_display_elapsed = 0u;
    memset(&s_lyric_timing, 0, sizeof(s_lyric_timing));
    s_lyric_line[0] = '\0';
    s_lyric_status = ERR_AGAIN;
    if (!s_view.track_id || !(s_view.display_flags & APP_PLAYER_DISPLAY_LYRIC)) {
        app_lyric_close();
        return;
    }
    rc = app_player_copy_path(path, sizeof(path));
    if (rc != ERR_OK) {
        app_lyric_close();
        s_lyric_status = rc;
        return;
    }
    {
        PLAYER_PERF_START();
        if (s_view.meta.title[0] && s_view.meta.artist[0])
            s_lyric_lookup_cached =
                fs_svc_get_revision(path, &s_lyric_lookup_revision) == ERR_OK;
        rc = app_lyric_open(path, s_view.meta.title, s_view.meta.artist);
        PLAYER_PERF_RECORD(PLAYER_PERF_LRC_OPEN);
    }
    s_lyric_lookup_cached &= rc == ERR_NOT_FOUND;
    s_lyric_status = rc == ERR_AGAIN ? ERR_OK : rc;
    if (rc == ERR_AGAIN) s_lyric_sync_state = PLAYER_LYRIC_CATCHING_UP;
    if (s_lyric_status != ERR_OK && rc != ERR_NOT_FOUND)
        LOG_W("lyric open failed: %d", rc);
}

static void player_lyric_update(void)
{
    uint8_t changed = 0u;
    int64_t position;
    uint64_t duration;
    int rc;
    uint32_t now;

    if (s_lyric_status != ERR_OK) return;
    position = (int64_t)s_view.position_ms + s_view.lyric_offset_ms;
    if (position < 0) position = 0;
    if (position > (int64_t)UINT32_MAX) position = UINT32_MAX;
    {
        PLAYER_PERF_START();
        rc = app_lyric_update((uint32_t)position, &changed);
        PLAYER_PERF_RECORD(PLAYER_PERF_LYRIC);
    }
    if (rc != ERR_OK && rc != ERR_AGAIN) {
        s_lyric_status = rc;
        app_lyric_close();
        s_lyric_line[0] = '\0';
#if WEGUI_FONT_CHINESE_EN == 2
        s_font_dirty = 1u;
#endif
        LOG_W("lyric read failed: %d", rc);
        return;
    }
    if (rc == ERR_AGAIN) {
        if (changed) {
            s_lyric_sync_state = PLAYER_LYRIC_LINE_CHANGED;
        } else if (s_lyric_sync_state == PLAYER_LYRIC_SYNCED) {
            s_lyric_sync_state = PLAYER_LYRIC_CATCHING_UP;
        }
        return;
    }
    changed |= s_lyric_sync_state == PLAYER_LYRIC_LINE_CHANGED;
#if WEGUI_FONT_CHINESE_EN == 2
    if (s_lyric_sync_state != PLAYER_LYRIC_SYNCED) s_font_dirty = 1u;
#endif
    s_lyric_sync_state = PLAYER_LYRIC_SYNCED;
    memset(&s_lyric_timing, 0, sizeof(s_lyric_timing));
    rc = app_lyric_get_timing((uint32_t)position, &s_lyric_timing);
    if (rc == ERR_OK && !s_lyric_timing.duration_ms &&
        s_view.meta.duration_ms > s_view.position_ms) {
        /* 末句没有后继时间戳，用未叠加偏移的音频剩余时间。 */
        duration = (uint64_t)s_lyric_timing.elapsed_ms +
                   s_view.meta.duration_ms - s_view.position_ms;
        s_lyric_timing.duration_ms = duration > UINT32_MAX ? UINT32_MAX : (uint32_t)duration;
    }
    now = os_svc_get_tick_ms();
    if ((uint32_t)position < s_lyric_position) s_lyric_display_elapsed = 0u;
    if (s_lyric_position != (uint32_t)position || s_view.state != APP_PLAYER_PLAYING ||
        s_view.seeking || changed) {
        s_lyric_position = (uint32_t)position;
        s_lyric_position_tick = now;
    }
    /* 补足解码块之间的显示时间，换句仍由实际播放位置触发。 */
    if (rc == ERR_OK && s_view.state == APP_PLAYER_PLAYING && !s_view.seeking) {
        uint32_t advance = MIN(now - s_lyric_position_tick, PLAYER_UI_LYRIC_INTERPOLATE_MS);
        uint32_t limit = s_lyric_timing.duration_ms ?
                         s_lyric_timing.duration_ms - 1u : UINT32_MAX;

        if (s_lyric_timing.elapsed_ms < limit)
            s_lyric_timing.elapsed_ms += MIN(advance, limit - s_lyric_timing.elapsed_ms);
        if (!changed)
            s_lyric_timing.elapsed_ms = MAX(s_lyric_timing.elapsed_ms,
                                          MIN(s_lyric_display_elapsed, limit));
    }
    s_lyric_display_elapsed = s_lyric_timing.elapsed_ms;
    if (!changed) return;
    player_copy_lyric(app_lyric_current());
#if WEGUI_FONT_CHINESE_EN == 2
    s_font_dirty = 1u;
#endif
}

/* 初始化播放页和选择层状态，输入由端口的松键门禁保护。 */
void app_player_ui_play_begin(void)
{
    PLAYER_PERF_START();
    uint32_t track_id = s_view.track_id;

    s_center_pending = 0u;
    s_center_down = 0u;
    s_center_second = 0u;
    s_play_actions_open = 0u;
    audio_spectrum_set_active(0u);
    memset(s_spectrum_levels, 0, sizeof(s_spectrum_levels));
    memset(&s_seek, 0, sizeof(s_seek));
#if APP_POWER_EN
    s_power_result = ERR_NOT_READY;
#endif
    s_open_player = 0u;
    s_title[0] = '\0';
    s_artist[0] = '\0';
    memset(&s_view, 0, sizeof(s_view));
    app_player_get_snapshot(&s_view);
    player_update_texts(s_view.track_id != track_id);
    if (s_lyric_lookup_cached && s_lyric_track_id == s_view.track_id) {
        uint32_t revision;
        if (fs_svc_get_revision(APP_SD0_DRIVE, &revision) != ERR_OK ||
            revision != s_lyric_lookup_revision) s_lyric_track_id = 0u;
    }
    if (s_lyric_track_id != s_view.track_id ||
        !(s_view.display_flags & APP_PLAYER_DISPLAY_LYRIC)) {
        app_lyric_close();
        s_lyric_suspended = 0u;
        s_lyric_lookup_cached = 0u;
        s_lyric_sync_state = PLAYER_LYRIC_SYNCED;
        s_lyric_track_id = 0u;
        s_lyric_line[0] = '\0';
        s_lyric_status = ERR_AGAIN;
    }
    player_update_rows();
    if (s_favorite_track_id != s_view.track_id) s_favorite_selected = 0u;
    lcd_clear_gram();
    PLAYER_PERF_RECORD(PLAYER_PERF_OPEN);
}

/* 按真实间隔分段累计 10/30/60 倍速；延迟更新跨档时仍按各档时长计算。 */
static void player_seek_step(uint32_t now)
{
    uint32_t elapsed = now - s_seek.last_step;
    uint32_t limit = s_view.meta.duration_ms ? s_view.meta.duration_ms - 1u : 0u;
    uint32_t span;
    uint64_t step = 0u;

    if (s_seek.hold_ms < PLAYER_UI_SEEK_FINE_MS) {
        span = PLAYER_UI_SEEK_FINE_MS - s_seek.hold_ms;
        if (span > elapsed) span = elapsed;
        step += span * 10u;
        s_seek.hold_ms += (uint16_t)span;
        elapsed -= span;
    }
    if (s_seek.hold_ms < PLAYER_UI_SEEK_FAST_MS) {
        span = PLAYER_UI_SEEK_FAST_MS - s_seek.hold_ms;
        if (span > elapsed) span = elapsed;
        step += span * 30u;
        s_seek.hold_ms += (uint16_t)span;
        elapsed -= span;
    }
    step += (uint64_t)elapsed * 60u;
    if (s_seek.key == 2u)
        s_seek.target_ms = step >= s_seek.target_ms ? 0u :
                           s_seek.target_ms - (uint32_t)step;
    else if (s_seek.target_ms >= limit || step >= limit - s_seek.target_ms)
        s_seek.target_ms = limit;
    else s_seek.target_ms += (uint32_t)step;
    s_seek.last_step = now;
}

/* 预览不会跨越曲目；定位事件只回写业务快照，由 UI 决定提示 */
static void player_update_seek_preview(void)
{
    if (!s_seek.key && !s_seek.waiting) return;
    if (s_view.track_id != s_seek.track_id ||
        (s_view.state != APP_PLAYER_PLAYING && s_view.state != APP_PLAYER_PAUSED)) {
        memset(&s_seek, 0, sizeof(s_seek));
        return;
    }
    if (s_seek.key) {
        uint32_t now = os_svc_get_tick_ms();
        if (now - s_seek.last_step >= PLAYER_UI_SEEK_REFRESH_MS) player_seek_step(now);
    }
    if (s_seek.waiting && !s_view.seeking) {
        s_seek.waiting = 0u;
        if (s_view.seek_error == ERR_NOT_SUPPORT)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "定位失败\n此曲不支持定位" : "Seek failed\nTrack not seekable", PLAYER_UI_TIP_MS);
    }
}

/* 等待双击窗口，输入上下文或曲目改变时丢弃待处理单击。 */
static void player_center_update(uint32_t now)
{
    if (!s_center_pending) return;
    if (s_view.track_id != s_center_track_id || !app_ui_screen_is_on() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_center_pending = 0u;
        return;
    }
    if (!s_center_down && (uint32_t)(now - s_center_click_ms) >= PLAYER_UI_DOUBLE_CLICK_MS) {
        s_center_pending = 0u;
        app_player_toggle_pause();
    }
}

/* 按播放快照推进页面，会话结束后回到进入播放页的位置。 */
void app_player_ui_play_loop(void)
{
    app_player_media_t media;
    uint32_t now = os_svc_get_tick_ms();
    uint32_t track_id = s_view.track_id;
    uint8_t display_flags = s_view.display_flags;
    uint8_t lyric_meta_ready = s_view.meta.title[0] && s_view.meta.artist[0];
    int rc = app_player_get_media(&media);

    if (rc == ERR_OK && media != APP_PLAYER_MEDIA_READY)
        app_player_media_lost(media);
    app_player_get_snapshot(&s_view);
    if (s_view.track_id != track_id) s_center_pending = 0u;
    if (s_play_actions_open && app_ui_screen_is_obscured()) {
        s_play_actions_open = 0u;
        s_center_down = 0u;
    }
    player_center_update(now);
    player_update_seek_preview();
    /* 熄屏仍处理定位、拔卡和会话结束。亮屏后按最新位置分批追齐歌词。 */
    if (!app_ui_screen_is_on()) {
        audio_spectrum_set_active(0u);
        s_text_ready = 0u;
        if (s_view.track_id != track_id || display_flags != s_view.display_flags ||
            (!lyric_meta_ready && s_view.meta.title[0] && s_view.meta.artist[0])) {
            app_lyric_close();
            s_lyric_suspended = 0u;
            s_lyric_track_id = 0u;
            s_lyric_status = ERR_AGAIN;
        }
        goto check_session;
    }
    if (s_favorite_track_id != s_view.track_id) {
        PLAYER_PERF_START();
        s_favorite_selected = 0u;
        if (s_view.track_id)
            (void)app_player_favorite_status(s_view.track_id, &s_favorite_selected);
        s_favorite_track_id = s_view.track_id;
        PLAYER_PERF_RECORD(PLAYER_PERF_FAVORITE);
    }
    audio_spectrum_set_active((s_view.display_flags & APP_PLAYER_DISPLAY_SPECTRUM) &&
                              s_view.state == APP_PLAYER_PLAYING && !s_view.seeking);
    audio_spectrum_read(s_spectrum_levels);
#if APP_POWER_EN
    s_power_result = app_power_get_status(&s_power);
#endif
    player_update_texts(!s_text_ready || s_view.track_id != track_id);
    if (!s_title_first_scroll && ((display_flags ^ s_view.display_flags) & APP_PLAYER_DISPLAY_INLINE))
        s_title_scroll_start = os_svc_get_tick_ms();
    if (s_view.track_id != s_lyric_track_id ||
        ((display_flags ^ s_view.display_flags) & APP_PLAYER_DISPLAY_LYRIC) ||
        ((s_lyric_status == ERR_NOT_FOUND || s_lyric_status == ERR_RANGE) && !lyric_meta_ready &&
         s_view.meta.title[0] && s_view.meta.artist[0])) {
        player_lyric_sync();
    } else if (s_lyric_suspended) {
        PLAYER_PERF_START();
        int rc = app_lyric_resume();
        PLAYER_PERF_RECORD(PLAYER_PERF_LRC_OPEN);
        s_lyric_suspended = 0u;
        if (rc != ERR_OK) player_lyric_sync();
    }
    if (s_view.display_flags & APP_PLAYER_DISPLAY_LYRIC) player_lyric_update();
#if WEGUI_FONT_CHINESE_EN == 2
    if (display_flags != s_view.display_flags) s_font_dirty = 1u;
#endif
    player_update_rows();
check_session:
    if (s_view.state == APP_PLAYER_ERROR || s_view.state == APP_PLAYER_COMPLETED ||
        s_view.state == APP_PLAYER_IDLE) {
        menu_t *destination = m_music_play.fatherMenu;

        /* 卷离线时直接返回音乐菜单，最终失败由全局提醒显示。 */
        if (s_view.state == APP_PLAYER_ERROR &&
            (s_view.card_removed || (s_view.error == ERR_NOT_READY && rc == ERR_OK &&
                                     media != APP_PLAYER_MEDIA_READY)) &&
            (destination == &m_music_browse || destination == &m_music_favorites ||
             destination == &m_music_playlist_tracks))
            destination = &m_music;
        wegui_enter_menu(destination);
    }
}

/* 清理播放页资源；播放会话和停止定时由播放器管理。 */
void app_player_ui_play_quit(void)
{
    s_center_pending = 0u;
    s_center_down = 0u;
    s_center_second = 0u;
    s_play_actions_open = 0u;
    audio_spectrum_set_active(0u);
    memset(s_spectrum_levels, 0, sizeof(s_spectrum_levels));
    memset(&s_seek, 0, sizeof(s_seek));
    if (s_lyric_status == ERR_OK && app_lyric_suspend() == ERR_OK) {
        s_lyric_suspended = 1u;
    } else if (!s_lyric_lookup_cached) {
        app_lyric_close();
        s_lyric_status = ERR_AGAIN;
        s_lyric_line[0] = '\0';
        s_lyric_track_id = 0u;
    }
    s_text_ready = 0u;
    memset(&s_lyric_timing, 0, sizeof(s_lyric_timing));
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_clear();
#endif
#if APP_STORAGE_PARAM_EN
    if (s_play_volume_dirty) {
        int rc = app_settings_audio_save_volume();
        if (rc == ERR_OK) s_play_volume_dirty = 0u;
        else LOG_W("audio volume save failed: %d", rc);
    }
#endif
    lcd_clear_gram();
}

static uint16_t player_text_scroll_cycle_offset(uint32_t distance, uint32_t move, uint32_t elapsed,
                                                uint32_t head_ms, uint32_t tail_ms)
{
    if (elapsed <= head_ms) return 0u;
    elapsed -= head_ms;
    if (elapsed < move) return (uint16_t)((uint64_t)distance * elapsed / move);
    elapsed -= move;
    if (elapsed <= tail_ms) return (uint16_t)distance;
    elapsed -= tail_ms;
    return (uint16_t)(distance - (uint64_t)distance * elapsed / move);
}

/* 普通溢出往返，超长文本停在句尾后复位。 */
static uint16_t player_text_scroll_offset(uint16_t length, uint16_t width, uint32_t elapsed,
                                          uint32_t pace_ms, uint32_t head_ms, uint32_t tail_ms)
{
    uint32_t distance;
    uint32_t move;
    uint32_t cycle;

    if (length <= width) return 0u;
    distance = (uint32_t)length - width;
    move = MAX(distance * pace_ms, PLAYER_UI_TEXT_MOVE_MIN_MS);
    cycle = head_ms + move + tail_ms;
    if (move <= PLAYER_UI_TEXT_BOUNCE_MAX_MS) cycle += move;
    return player_text_scroll_cycle_offset(distance, move, elapsed % cycle, head_ms, tail_ms);
}

static uint16_t player_title_scroll_offset(uint16_t length, uint16_t width, uint32_t now)
{
    uint32_t pace_ms = (uint32_t)g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_PACE];
    uint32_t wait_ms = (uint32_t)g_app_player_scroll[APP_PLAYER_SCROLL_TITLE_WAIT] * 1000u;
    uint32_t elapsed = now - s_title_scroll_start;

    if (length <= width) return 0u;
    if (s_title_first_scroll) {
        uint32_t distance = (uint32_t)length - width;
        uint32_t move = MAX(distance * pace_ms, PLAYER_UI_TEXT_MOVE_MIN_MS);
        uint32_t cycle = PLAYER_UI_TITLE_FIRST_HEAD_MS + 2u * move + PLAYER_UI_TITLE_TAIL_MS;

        if (elapsed < cycle)
            return player_text_scroll_cycle_offset(distance, move, elapsed,
                                                   PLAYER_UI_TITLE_FIRST_HEAD_MS, PLAYER_UI_TITLE_TAIL_MS);

        /* 首轮完整往返后，常规周期从句首等待开始。 */
        elapsed -= cycle;
        s_title_scroll_start += cycle;
        s_title_first_scroll = 0u;
    }
    return player_text_scroll_offset(length, width, elapsed, pace_ms, wait_ms, PLAYER_UI_TITLE_TAIL_MS);
}

/* 只计算可见窗口的位移；按播放进度求值，暂停和定位不依赖系统 tick。 */
static uint16_t player_lyric_scroll_offset(uint16_t length, uint16_t width,
                                         const app_lyric_timing_t *timing)
{
    uint32_t distance;
    uint32_t head = PLAYER_UI_LYRIC_HEAD_MS;
    uint32_t tail = PLAYER_UI_LYRIC_TAIL_MS;
    uint32_t move;
    uint32_t elapsed = timing->elapsed_ms;
    uint32_t repeat;

    if (length <= width) return 0u;
    distance = length - width;
    move = MAX(distance * (uint32_t)g_app_player_scroll[APP_PLAYER_SCROLL_LYRIC_PACE],
               PLAYER_UI_LYRIC_MOVE_MIN_MS);
    if (timing->duration_ms) {
        head = MIN(head, (uint32_t)((uint64_t)timing->duration_ms *
                                   PLAYER_UI_LYRIC_HEAD_PERCENT / 100u));
        tail = MIN(tail, (uint32_t)((uint64_t)timing->duration_ms *
                                   PLAYER_UI_LYRIC_TAIL_PERCENT / 100u));
        move = MIN(move, timing->duration_ms - head - tail);
        repeat = head + move + PLAYER_UI_LYRIC_REPEAT_MS;
        /* 不为重播加速；能完整容纳第二轮及句尾停留时，才复位一次。 */
        if (timing->duration_ms >= repeat + head + move + tail && elapsed >= repeat)
            elapsed -= repeat;
    }
    if (elapsed <= head) return 0u;
    elapsed -= head;
    if (elapsed >= move) return (uint16_t)distance;
    return (uint16_t)((uint64_t)distance * elapsed / move);
}

static const char *player_lyric_text(void)
{
    if (s_lyric_status == ERR_OK) return s_lyric_line;
    uint8_t chinese = wegui.setting.language == zh_CN;
    switch (s_lyric_status) {
    case ERR_NOT_FOUND:
    case ERR_FS_NOENT: return chinese ? "未找到歌词" : "No lyrics";
    case ERR_FRAME: return chinese ? "歌词格式错误" : "Invalid lyrics";
    case ERR_RANGE: return chinese ? "歌词路径过长" : "Lyric path too long";
    case ERR_PERM: return chinese ? "歌词无法访问" : "Lyric access denied";
    case ERR_TIMEOUT: return chinese ? "歌词读取超时" : "Lyric read timeout";
    case ERR_AGAIN: return "";
    case ERR_NOT_READY: return chinese ? "歌词暂不可读" : "Lyrics unavailable";
    default: return chinese ? "歌词读取失败" : "Lyric read failed";
    }
}

#if WEGUI_FONT_CHINESE_EN == 2
static void player_prepare_rows(uint8_t lyric_row)
{
    int rc;
    PLAYER_PERF_START();

    if (s_font_dirty || !s_text_ready) {
        /* 当前歌词优先，随后预读标题和另一行。 */
        const char *texts[3] = {
            s_text_rows[lyric_row].text,
            s_text_rows[0].text,
            s_text_rows[3u - lyric_row].text
        };

        fb_text_schedule(texts, 3u);
        s_font_dirty = 0u;
    }
    rc = fb_text_update();
    PLAYER_PERF_RECORD(PLAYER_PERF_FONT);
    if (rc != ERR_OK && rc != ERR_NOT_FOUND && rc != ERR_FS_NOENT)
        LOG_W("player external font unavailable: %d", rc);
}
#endif

/* 每轮统一确定文本、裁剪区和位移；绘制只消费已准备的窗口，不访问文件。 */
static void player_update_rows(void)
{
    uint8_t flags = s_view.display_flags;
    uint8_t inline_heading = (flags & APP_PLAYER_DISPLAY_INLINE) != 0u;
    uint8_t lyric = (flags & APP_PLAYER_DISPLAY_LYRIC) != 0u;
    uint8_t spectrum = (flags & APP_PLAYER_DISPLAY_SPECTRUM) != 0u;
    uint8_t row = inline_heading ? 1u : 2u;
    uint16_t length;
    uint32_t now = os_svc_get_tick_ms();

    memset(s_text_rows, 0, sizeof(s_text_rows));
    s_text_rows[0].text = inline_heading ? s_heading : s_title;
    s_text_rows[0].width = 74u;
    length = lcd_get_utf8_string_xlen((char *)s_text_rows[0].text);
    s_text_rows[0].offset = player_title_scroll_offset(length, s_text_rows[0].width, now);
    if (!inline_heading) {
        s_text_rows[1].text = s_artist;
        s_text_rows[1].y = 12u;
        s_text_rows[1].width = 128u;
        length = lcd_get_utf8_string_xlen(s_artist);
        s_text_rows[1].offset = player_text_scroll_offset(length, 128u, now - s_artist_scroll_start,
                                                         PLAYER_UI_TEXT_PACE_MS, PLAYER_UI_TEXT_HEAD_MS,
                                                         PLAYER_UI_TEXT_TAIL_MS);
    }
    if (lyric) {
        s_text_rows[row].text = player_lyric_text();
        s_text_rows[row].y = inline_heading ? 12u : 24u;
        s_text_rows[row].width = 128u;
        if (s_lyric_status == ERR_OK) {
            length = lcd_get_utf8_string_xlen(s_lyric_line);
            s_text_rows[row].offset = player_lyric_scroll_offset(length, 128u, &s_lyric_timing);
        }
        if (inline_heading && !spectrum && s_lyric_status == ERR_OK) {
            s_text_rows[2].text = app_lyric_next();
            s_text_rows[2].y = 24u;
            s_text_rows[2].width = 128u;
        }
    } else if (!spectrum) {
        s_text_rows[row].text = wegui.setting.language == zh_CN ?
            "歌词/频谱已关闭" : "Text & spectrum off";
        s_text_rows[row].y = inline_heading ? 18u : 24u;
        s_text_rows[row].width = 128u;
        length = lcd_get_utf8_string_xlen((char *)s_text_rows[row].text);
        if (length < 128u) s_text_rows[row].x = (int16_t)((128u - length) / 2u);
    }
#if WEGUI_FONT_CHINESE_EN == 2
    player_prepare_rows(row);
#endif
    s_text_ready = 1u;
}

static void player_draw_row(const player_text_row_t *row)
{
    if (!row->text || !row->text[0]) return;
    lcd_set_driver_box(0, row->y, row->width - 1u, row->y + 11u);
    lcd_set_driver_mode(write_1_inBox);
#if WEGUI_FONT_CHINESE_EN == 2
    fb_text_draw(row->x - (int16_t)row->offset, (int16_t)row->y, row->text);
#else
    lcd_draw_utf8_string(row->x - (int16_t)row->offset, (int16_t)row->y, (char *)row->text);
#endif
    lcd_set_driver_mode(write_1);
    lcd_set_driver_box(0, 0, 127, 63);
}

static void player_playlist_remove_confirm_begin(void)
{
#if WEGUI_FONT_CHINESE_EN == 2
    const char *name = fs_svc_path_name(s_browser_action_path);
    fb_text_schedule(&name, 1u);
#endif
    s_playlist_remove_scroll_start = os_svc_get_tick_ms();
}

#if WEGUI_FONT_CHINESE_EN == 2
static void player_playlist_remove_confirm_loop(void)
{
    (void)fb_text_update();
}
#endif

static uint8_t player_playlist_remove_confirm_refresh(uint8_t frames, uint16_t time_count)
{
    const char *name = fs_svc_path_name(s_browser_action_path);
    uint16_t length = lcd_get_utf8_string_xlen((char *)name);
    player_text_row_t row = {name, 38u, SCREEN_WIDTH, 0u, 0};

    UNUSED(frames);
    UNUSED(time_count);
    if (!app_ui_screen_is_on()) return 0u;
    if (length < row.width) row.x = (int16_t)((row.width - length) / 2u);
    row.offset = player_text_scroll_offset(length, row.width,
                                           os_svc_get_tick_ms() - s_playlist_remove_scroll_start,
                                           PLAYER_UI_TEXT_PACE_MS, PLAYER_UI_TEXT_HEAD_MS, PLAYER_UI_TEXT_TAIL_MS);
    lcd_clear_gram();
    app_ui_draw_options_hint();
    app_ui_draw_centered_text(20, wegui.setting.language == zh_CN ? "移出歌曲？" : "Remove track?");
    player_draw_row(&row);
    return 1u;
}

struct menu_t m_music_playlist_remove_confirm = {
    .menuType = mPorgram,
    .menuPar.mPorgram_Par = {
        .begin_fun = player_playlist_remove_confirm_begin,
        .refresh_fun = player_playlist_remove_confirm_refresh,
#if WEGUI_FONT_CHINESE_EN == 2
        .loop_fun = player_playlist_remove_confirm_loop,
        .quit_fun = fb_text_clear,
#endif
    },
};

/* 只调整柱高，不改变频带或分析负载；静音时不绘制底柱。 */
static void player_draw_spectrum(uint16_t y, uint16_t area_height)
{
    for (uint32_t i = 0u; i < AUDIO_SPECTRUM_BANDS; i++) {
        uint32_t height = ((uint32_t)s_spectrum_levels[i] * area_height +
                           254u) / 255u;
        uint32_t x = 1u + i * PLAYER_UI_SPECTRUM_PITCH;

        if (height)
            lcd_fill_box((int16_t)x, (int16_t)(y + area_height - height),
                         (int16_t)(x + PLAYER_UI_SPECTRUM_WIDTH - 1u),
                         (int16_t)(y + area_height - 1u));
    }
}

/* 长音频改用时:分，保持计时字段宽度 */
static void player_format_time(char *text, uint32_t size, uint32_t ms)
{
    uint32_t seconds = ms / 1000u;

    if (seconds < 6000u)
        snprintf(text, size, "%02lu:%02lu", (unsigned long)(seconds / 60u),
                 (unsigned long)(seconds % 60u));
    else
        snprintf(text, size, "%lu:%02lu", (unsigned long)(seconds / 3600u),
                 (unsigned long)(seconds / 60u % 60u));
}

/* 全部范围用右下角 2x2 角标提示；随模式图标一起绘制，图内该区域为空。 */
static void player_draw_mode_icon(int16_t x, int16_t y, app_player_mode_t mode,
                                  app_player_scope_t scope, uint8_t favorites)
{
    static const uint8_t s_scope_badge[2] = {0x03,0x03};
    static const uint8_t s_favorite_badge[3] = {0x03,0x06,0x03};

    lcd_draw_bitmap(x, y, 12, 12, s_image_music_modes[mode]);
    if (favorites)
        lcd_draw_bitmap((int16_t)(x + 9), (int16_t)(y + 9), 3, 3, s_favorite_badge);
    else if (scope == APP_PLAYER_SCOPE_RECURSIVE &&
        (mode == APP_PLAYER_MODE_SEQUENCE || mode == APP_PLAYER_MODE_DIRECTORY_LOOP))
        lcd_draw_bitmap((int16_t)(x + 10), (int16_t)(y + 9), 2, 2, s_scope_badge);
}

/* 绘制只使用当前快照，不阻塞、不访问播放文件 */
uint8_t app_player_ui_play_refresh(uint8_t frames, uint16_t time_count)
{
    char text[16];
    uint8_t hour, minute, second;
    uint32_t width = 0;
    uint32_t position = s_seek.key || s_seek.waiting ? s_seek.target_ms : s_view.position_ms;

    UNUSED(frames);
    UNUSED(time_count);
    if (!app_ui_screen_is_on()) return 0u;
    if (!s_text_ready) return 0u;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);

    /* 三行文本保留各自裁剪区域，不覆盖时钟和电量。 */
    for (uint8_t i = 0u; i < 3u; i++) player_draw_row(&s_text_rows[i]);
    if (time_svc_get_time(&hour, &minute, &second) == ERR_OK)
        snprintf(text, sizeof(text), "%02u:%02u", (unsigned)hour, (unsigned)minute);
    else
        strcpy(text, "--:--");
    lcd_draw_utf8_string(78, 0, text);
#if APP_POWER_EN
    app_ui_draw_battery(APP_UI_POWER_X, APP_UI_POWER_Y,
                        s_power_result == ERR_OK ? &s_power : NULL);
#endif
    if (s_view.display_flags & APP_PLAYER_DISPLAY_SPECTRUM) {
        uint8_t tall = (s_view.display_flags & APP_PLAYER_DISPLAY_INLINE) &&
                       !(s_view.display_flags & APP_PLAYER_DISPLAY_LYRIC);

        player_draw_spectrum(tall ? 12u : 24u, tall ? 24u : 12u);
    }

    /* 进度条与播放时间。 */
    if (s_view.meta.duration_ms) {
        width = (uint32_t)((uint64_t)position * PLAYER_UI_BAR_WIDTH /
                           s_view.meta.duration_ms);
        if (width > PLAYER_UI_BAR_WIDTH) width = PLAYER_UI_BAR_WIDTH;
    }
    lcd_draw_box(4, 37, 123, 39);
    if (width) lcd_fill_box(5, 38, (int16_t)(4u + width), 38);
    player_format_time(text, sizeof(text), position);
    lcd_draw_utf8_string(4, 40, text);
    if (s_view.meta.bitrate_nominal)
        snprintf(text, sizeof(text), "%lukbps", (unsigned long)(s_view.meta.bitrate_nominal / 1000u));
    else
        strcpy(text, "--kbps");
    lcd_draw_utf8_string((int16_t)(64 - lcd_get_utf8_string_xlen(text) / 2 + 3), 40, text);
    if (s_view.meta.duration_ms)
        player_format_time(text, sizeof(text), s_view.meta.duration_ms);
    else
        strcpy(text, "--:--");
    lcd_draw_utf8_string((int16_t)(124 - lcd_get_utf8_string_xlen(text)), 40, text);

    /* 七个等距单元，中央播放键；音量数字占最右侧一格。 */
    lcd_draw_bitmap(4, 52, 12, 12, s_favorite_selected ?
                    s_image_music_collected : s_image_music_collect);
    player_draw_mode_icon(22, 52, s_view.mode, s_view.scope, s_view.favorites);
    lcd_draw_bitmap(40, 52, 12, 12, s_image_music_pre);
    lcd_draw_bitmap(58, 52, 12, 12, s_view.state == APP_PLAYER_PLAYING ?
                    s_image_pause_bars : s_image_play_triangle);
    lcd_draw_bitmap(76, 52, 12, 12, s_image_music_next);
    lcd_draw_bitmap(94, 52, 12, 12, s_image_music_volume);
    snprintf(text, sizeof(text), "%02u", (unsigned)s_view.volume);
    lcd_draw_utf8_string(112, 52, text);
    if (s_play_actions_open) {
        const uint8_t chinese = wegui.setting.language == zh_CN;
        char *choices[] = {chinese ? "继续" : "Stay", chinese ? "上级" : "Back",
                           chinese ? "熄屏" : "Off"};

        app_ui_draw_action_panel(chinese ? "播放操作" : "Playback", choices, 3u, s_play_action);
    }
    return 1u;
}

/* 长按预览、松开只提交一次；短按仍由原分支切歌 */
static void player_seek_key(uint8_t key, Key_return_t event)
{
    uint32_t now = os_svc_get_tick_ms();
    int rc;

    if (event == start_long_press) {
        if (s_seek.key || s_seek.waiting || s_view.seeking) return;
        if ((s_view.state != APP_PLAYER_PLAYING && s_view.state != APP_PLAYER_PAUSED) ||
            !s_view.meta.duration_ms || !s_view.meta.seekable) {
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "当前不可定位" : "Seek unavailable", PLAYER_UI_TIP_MS);
            return;
        }
        s_seek.track_id = s_view.track_id;
        s_seek.target_ms = s_view.position_ms < s_view.meta.duration_ms ?
                           s_view.position_ms : s_view.meta.duration_ms - 1u;
        s_seek.last_step = now;
        s_seek.hold_ms = 0u;
        s_seek.key = key;
    } else if (s_seek.key == key && event == end_long_press) {
        player_seek_step(now); /* 补齐末尾不足一个更新周期的实际按住时长。 */
        rc = app_player_seek(s_seek.track_id, s_seek.target_ms);
        s_seek.key = 0u;
        s_seek.waiting = rc == ERR_OK;
        if (rc != ERR_OK)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "当前不可定位" : "Seek unavailable", PLAYER_UI_TIP_MS);
    }
}

static void player_list_key(uint8_t key, Key_return_t event)
{
    if (key != 5u) return;
    if (event == end_short_press) {
        static const char *const labels[APP_PLAYER_MODE_COUNT][2] = {
            {"列表循环", "List loop"}, {"顺序播放", "Sequential"},
            {"单曲循环", "Repeat one"}, {"随机播放", "Random"}
        };
        app_player_mode_t mode;

        if (app_player_get_mode(&mode) != ERR_OK) return;
        mode = (app_player_mode_t)(((unsigned)mode + 1u) % APP_PLAYER_MODE_COUNT);
        if (app_player_set_mode(mode) == ERR_OK) {
            player_mode_controls(mode);
            app_player_ui_settings_save();
            wegui_push_message_tip(0, (char *)labels[mode][wegui.setting.language == zh_CN ? 0 : 1],
                                   PLAYER_UI_TIP_MS);
        }
    } else if (event == start_long_press && wegui.menu == &m_music_playlist_tracks) {
        uint16_t index = fb_get_index();

        if (index > PLAYER_PLAYLIST_ACTION_ROWS &&
            index <= s_playlist_track_count + PLAYER_PLAYLIST_ACTION_ROWS) {
            uint32_t generation;
            int rc;

            if (s_playlist_track_write_pending) {
                player_playlist_tip(ERR_BUSY);
                return;
            }
            rc = fs_svc_get_generation(APP_SD0_DRIVE, &generation);
            if (rc == ERR_OK && generation != s_playlist_generation) rc = ERR_NOT_READY;
            if (rc == ERR_OK)
                rc = player_playlist_song_path((uint16_t)(index - PLAYER_PLAYLIST_ACTION_ROWS),
                                               s_browser_action_path, sizeof(s_browser_action_path));
            if (rc == ERR_OK) player_playlist_open_remove_confirm();
            else player_playlist_tip(rc);
        }
    }
}

/* 浏览页离开时已挂起窗口，按来源返回可恢复原目录或歌单光标。 */
static void player_return_to_source(void)
{
    menu_t *source = m_music_play.fatherMenu;

    wegui_enter_menu(source);
    if (source == &m_music) wegui_mlist_set_cursor_id(4u); /* 返回播放 */
}

void app_player_ui_reveal_current_track(void)
{
    if (!app_player_is_busy() ||
        app_player_copy_path(s_browser_action_path, sizeof(s_browser_action_path)) != ERR_OK) {
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "暂无播放" : "No playback", PLAYER_UI_TIP_MS);
        return;
    }
    s_reveal_track = 1u;
    player_enter_menu(&m_music_browse);
    wegui_wait_key_release();
}

static void player_open_actions(void)
{
    s_center_pending = 0u;
    s_center_down = 0u;
    s_center_second = 0u;
    s_seek.key = 0u;
    s_play_action = PLAYER_ACTION_CONTINUE;
    s_play_actions_open = 1u;
    wegui_wait_key_release();
}

static void player_actions_key(uint8_t key, Key_return_t event)
{
    if (event == start_short_press) {
        if (key == 2u && s_play_action > PLAYER_ACTION_CONTINUE) s_play_action--;
        else if (key == 4u && s_play_action < PLAYER_ACTION_SCREEN_OFF) s_play_action++;
        else if (key == 5u) s_center_down = 1u;
    } else if (key == 5u) {
        if (event == end_short_press && s_center_down) {
            s_play_actions_open = 0u;
            if (s_play_action == PLAYER_ACTION_BACK) player_return_to_source();
            else if (s_play_action == PLAYER_ACTION_SCREEN_OFF) app_ui_screen_off_now();
            wegui_wait_key_release();
        }
        s_center_down = 0u;
    }
}

void app_player_ui_key(uint8_t key, Key_return_t event)
{
    uint32_t now;

    /* 空扫描不算其他按键操作，不能清除中键的单击/双击等待。 */
    if (event == key_return_none) return;
    if (wegui.menu == &m_music_playlist_remove_confirm) {
        if (event == start_short_press && key == 2u) {
            (void)wegui_mlist_Back_menu();
            wegui_wait_key_release();
        } else if (event == start_short_press && key == 4u) {
            int rc = player_playlist_write_track(APP_PLAYLIST_REMOVE, s_browser_action_path);

            if (rc == ERR_OK) (void)wegui_mlist_Back_menu();
            player_playlist_tip(rc);
            wegui_wait_key_release();
        }
        return;
    }
    now = os_svc_get_tick_ms();

    if (wegui.menu == &m_music_favorites || wegui.menu == &m_music_playlist_tracks) {
        player_list_key(key, event);
        return;
    }

    if (s_play_actions_open) {
        player_actions_key(key, event);
        return;
    }
    if (key == 5u && event == start_long_press) {
        player_open_actions();
        return;
    }
    if (key == 5u) {
        if (event == start_short_press) {
            player_center_update(now);
            s_center_second = s_center_pending &&
                (uint32_t)(now - s_center_click_ms) < PLAYER_UI_DOUBLE_CLICK_MS;
            s_center_down = 1u;
        } else if (event == end_short_press) {
            s_center_down = 0u;
            if (s_center_pending && s_center_second && s_center_track_id == s_view.track_id) {
                int rc;
                s_center_pending = 0u;
                s_center_second = 0u;
                rc = app_player_favorite_request(s_view.track_id);
                if (rc != ERR_OK)
                    wegui_push_message_tip(0, player_favorite_error(rc), PLAYER_UI_TIP_MS);
            } else {
                s_center_click_ms = now;
                s_center_track_id = s_view.track_id;
                s_center_pending = 1u;
            }
        }
        return;
    }
    s_center_pending = 0u;
    if ((key == 2u || key == 4u) && event != end_short_press) {
        player_seek_key(key, event);
        return;
    }
    if (event == end_short_press) {
        if (s_seek.key || s_seek.waiting) return;
        if (key == 2u) app_player_prev();
        else if (key == 4u) app_player_next();
        return;
    }
    if (event != start_short_press && event != start_long_press &&
        event != long_press_trig && event != long_long_press_trig) return;
    uint8_t volume;
    if (app_player_get_volume(&volume) != ERR_OK) return;
    if (key == 1u && volume < AUDIO_DEV_VOLUME_MAX) volume++;
    else if (key == 3u && volume > 0u) volume--;
    else return;
    if (app_player_set_volume(volume) == ERR_OK) {
        s_view.volume = volume;
#if APP_STORAGE_PARAM_EN
        s_play_volume_dirty = 1u;
#endif
    }
}

#endif /* APP_UI_EN && APP_PLAYER_EN */
