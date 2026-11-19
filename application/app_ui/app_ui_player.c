/**
 * @file    app_ui_player.c
 * @brief   音乐文件浏览与播放页面
 */

#include "app_ui_player.h"

#include <stdio.h>
#include <string.h>

#include "common.h"
#include "error_code.h"
#define LOG_TAG "app_ui_player"
#include "log_svc.h"
#include "app_config.h"
#include "app_player.h"
#include "app_favorites.h"
#include "app_lyric.h"
#include "app_power.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "audio_spectrum.h"
#include "os_svc.h"
#if APP_USB_MSC_EN
#include "app_ui_storage.h"
#endif

#if APP_STORAGE_PARAM_EN
#include "app_settings_player.h"
#endif
#include "time_svc.h"
#include "lcd_driver.h"
#include "lcd_wegui_ext_fb.h"
#include "lcd_wegui_menu_mlist.h"
#include "fs_svc.h"

#if APP_SHELL_EN
#include "bsp_i2s.h"
#include "shell.h"
#endif

#if APP_UI_EN && APP_PLAYER_EN

#if APP_SHELL_EN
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
#define PLAYER_UI_SCROLL_MS    40u   /**< 滚动一像素所需时间 */
#define PLAYER_UI_SEEK_REFRESH_MS 100u  /**< 长按预览更新周期 */
#define PLAYER_UI_SEEK_FINE_MS    1000u /**< 10 倍速预览持续时间 */
#define PLAYER_UI_SEEK_FAST_MS    3000u /**< 累计预览到此时进入 60 倍速 */
#define PLAYER_UI_TEXT_HEAD_MS        2500u /**< 标题/歌手句首停留 */
#define PLAYER_UI_TEXT_TAIL_MS        2000u /**< 标题/歌手句尾停留 */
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
static int s_lyric_status = ERR_NOT_READY;
static uint8_t s_lyric_suspended;
static player_lyric_sync_t s_lyric_sync_state;
/* 缺词结果仅在元数据齐全且文件系统版本一致时复用。 */
static uint32_t s_lyric_lookup_revision;
static uint8_t s_lyric_lookup_cached;
static uint32_t s_title_scroll_start;  /**< 标题滚动起点，使用 UI tick */
static uint32_t s_artist_scroll_start; /**< 歌手滚动起点，使用 UI tick */
static uint8_t s_browser_started;   /**< 浏览器已初始化 */
static uint8_t s_browser_blocked;   /**< 进入时读卡器占用，保留空页供手动返回 */
static uint8_t s_resume_browser;    /**< 恢复挂起的目录 */
static uint8_t s_open_player;       /**< 浏览回调已接受播放 */
static int s_error_notice;          /**< 返回浏览器后的错误提示 */
static uint8_t s_stop_notice_pending;
static uint8_t s_browser_kind;      /**< 上一次浏览页面的类型，用于判断能否恢复 */
static uint8_t s_playlist_id;       /**< 正在浏览的歌单 */
static uint8_t s_browser_playlist;  /**< 挂起的曲目列表所属歌单 */
static uint8_t s_playlist_mask;
static uint8_t s_playlist_navigation;
static uint8_t s_playlist_return_history;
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

/* 选择层状态兼作焦点；停止请求提交后保持等待，直到会话结束。 */
enum {
    PLAYER_LEAVE_CLOSED = 0,
    PLAYER_LEAVE_LIST,
    PLAYER_LEAVE_STOP,
    PLAYER_LEAVE_SCREEN_OFF,
    PLAYER_LEAVE_MODE,
    PLAYER_LEAVE_SCOPE,
    PLAYER_LEAVE_TIMER,
    PLAYER_LEAVE_LYRIC,
    PLAYER_LEAVE_EDIT_MODE,
    PLAYER_LEAVE_EDIT_SCOPE,
    PLAYER_LEAVE_STOPPING
};
static uint8_t s_leave;
static uint8_t s_quick_choice;
static uint32_t s_quick_timer_poll;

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
int16_t g_app_player_volume = APP_PLAYER_VOLUME_DEFAULT;
int16_t g_app_player_lyric_offset;
int16_t g_app_player_stereo_strength;
static uint8_t s_effect_save_pending; /**< UI 确认请求等待音频任务结果 */
static int s_effect_error_notice;
int16_t g_app_player_timer_minutes;
uint8_t g_app_player_finish_track;
static int16_t s_timer_edit_initial; /**< 打开滑条时的剩余时间 */
static uint8_t s_timer_edit_changed; /**< 用户实际操作过滑条 */
static uint8_t s_timer_expired;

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
    uint8_t volume;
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
    rc = app_player_get_volume(&volume);
    if (rc == ERR_OK) g_app_player_volume = volume;
    player_settings_error("read player volume", rc);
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

/* 范围是独立维度，但单曲循环和随机暂不跨目录。 */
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

void app_player_ui_volume_change(void)
{
    uint8_t previous;
    int rc = app_player_set_volume((uint8_t)g_app_player_volume);

    if (rc != ERR_OK && app_player_get_volume(&previous) == ERR_OK)
        g_app_player_volume = previous;
    player_settings_error("set player volume", rc);
}

/* 通用滑条只修改临时值；每次打开都覆盖上次取消留下的编辑值。 */
void app_player_ui_stereo_begin(void)
{
    uint8_t strength;
    int rc = app_player_get_stereo_strength(&strength, NULL, NULL);

    if (rc == ERR_OK) {
        g_app_player_stereo_strength = strength;
        wegui.tip.show_Value = strength;
    }
    player_settings_error("read stereo strength", rc);
}

void app_player_ui_stereo_save(void)
{
    int rc = app_player_set_stereo_strength((uint8_t)g_app_player_stereo_strength);

    if (rc == ERR_OK) {
        s_effect_save_pending = 1u;
        s_effect_error_notice = ERR_OK;
    } else player_settings_error("submit stereo strength", rc);
}

static void player_show_stop_result(int result)
{
    uint8_t chinese = wegui.setting.language == zh_CN;

    if (result != ERR_OK) LOG_W("stop playback failed: %d", result);
    wegui_push_message_tip(0, result == ERR_OK ?
                           (chinese ? "已结束播放" : "Playback ended") :
                           (chinese ? "结束播放失败" : "Stop failed"), PLAYER_UI_TIP_MS);
}

static void player_poll_stop_notice(void)
{
    int result;

    if (!s_stop_notice_pending || wegui.tip.state != FREE || app_ui_screen_is_obscured()) return;
    if (app_player_get_stop_result(&result) != ERR_OK) return;
    s_stop_notice_pending = 0u;
    player_show_stop_result(result);
}

/* 只在 UI 任务访问提示和持久化，不从解码任务写 Flash 或操作界面。 */
void app_player_ui_effects_update(void)
{
    uint8_t strength, pending, id;
    app_playlist_action_t action;
    int result;
    int rc;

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
    rc = app_player_get_stereo_strength(&strength, &pending, &result);

    if (rc == ERR_OK && !pending) {
        if (s_effect_save_pending) {
            s_effect_save_pending = 0u;
            if (result == ERR_OK) app_player_ui_settings_save();
        }
        if (result != ERR_OK && result != s_effect_error_notice) {
            if (result == ERR_HW) {
                LOG_W("stereo strength restore unconfirmed; hardware state unknown");
                wegui_push_message_tip(0, "SE state unknown", PLAYER_UI_TIP_MS);
            } else player_settings_error("apply stereo strength", result);
        }
        s_effect_error_notice = result;
    }
    player_poll_stop_notice();
}

void app_player_ui_timer_begin(void)
{
    app_player_timer_t timer = {0};
    int rc = app_player_get_stop_timer(&timer);

    g_app_player_timer_minutes = (int16_t)timer.minutes;
    g_app_player_finish_track = timer.finish_track;
    s_timer_expired = timer.expired;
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

/* 动态提示在 UI 任务的静态缓冲中保留，直到下一次错误提示。 */
char *app_player_ui_error_text(int rc, const audio_reject_info_t *rejection)
{
    static char text[64];
    const char *format = NULL;
    uint8_t chinese = wegui.setting.language == zh_CN;

    if (rc == ERR_NOT_SUPPORT && rejection) {
        switch (rejection->reason) {
        case AUDIO_REJECT_BITS:
            format = chinese ? "不支持位深\n%lubit" : "Unsupported depth\n%lu-bit";
            break;
        case AUDIO_REJECT_RATE:
            format = chinese ? "不支持采样率\n%luHz" : "Unsupported rate\n%lu Hz";
            break;
        case AUDIO_REJECT_CHANNELS:
            format = chinese ? "不支持声道\n%lu" : "Unsupported audio\n%lu channels";
            break;
        case AUDIO_REJECT_BLOCK:
            format = chinese ? "不支持块长\n%lu" : "Unsupported block\n%lu samples";
            break;
        case AUDIO_REJECT_TOTAL_SAMPLES:
            return chinese ? "缺少采样总数" : "No sample count";
        default:
            break;
        }
        if (format) {
            snprintf(text, sizeof(text), format, (unsigned long)rejection->value);
            return text;
        }
    }
    switch (rc) {
    case ERR_NOT_SUPPORT: return chinese ? "暂不支持此格式" : "Unsupported format";
    case ERR_BUSY: return chinese ? "播放器忙" : "Player busy";
    case ERR_RANGE: return chinese ? "文件路径过长" : "Path too long";
    case ERR_NOT_READY: return chinese ? "SD卡未就绪" : "SD not ready";
    case ERR_NO_MEM: return chinese ? "内存不足" : "Out of memory";
    case ERR_NOT_FOUND:
    case ERR_FS_NOENT: return chinese ? "文件不存在" : "File not found";
    default: return chinese ? "播放失败" : "Playback failed";
    }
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
            wegui_push_message_tip(0, app_player_ui_error_text(rc, NULL), PLAYER_UI_TIP_MS);
        return;
    }
    if (favorites) s_favorite_cursor = fb_get_index();
    m_music_play.fatherMenu = wegui.menu;
    s_open_player = 1u;
}

void app_player_ui_now_playing(void)
{
    if (!app_player_is_busy()) {
        app_player_get_snapshot(&s_view);
        wegui_push_message_tip(0, s_view.state == APP_PLAYER_ERROR ?
                               app_player_ui_error_text(s_view.error, &s_view.meta.rejection) :
                               (wegui.setting.language == zh_CN ? "暂无播放" : "No playback"),
                               PLAYER_UI_TIP_MS);
        return;
    }
    m_music_play.fatherMenu = &m_music;
    s_playlist_return_history = 0u;
    wegui_enter_menu(&m_music_play);
}

static int player_request_stop(void)
{
    int rc = app_player_request_stop();

    if (rc == ERR_OK) s_stop_notice_pending = 1u;
    else if (rc == ERR_NOT_READY) {
        if (!s_stop_notice_pending)
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ? "暂无播放" : "No playback",
                                   PLAYER_UI_TIP_MS);
    } else {
        player_show_stop_result(rc);
    }
    return rc;
}

void app_player_ui_stop(void)
{
    (void)player_request_stop();
}

/* 浏览器初始化或恢复后，才按已记录的路径定位当前曲目。 */
static char s_jump_path[FB_PATH_LEN];
static uint8_t s_jump_pending;

/* 移出确认借用跳转缓冲；提交请求时存储模块会立即复制路径。 */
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

static void player_playlist_enter(menu_t *menu)
{
    menu_history_t history = {wegui_mlist_get_cursor_id(), mList_par.list_y_offset_target};

    Push_menu_historyPar(history);
    wegui_enter_menu(menu);
}

static void player_playlist_confirm_begin(void)
{
    player_playlist_enter(&m_music_playlist_confirm);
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
    player_playlist_enter(&m_music_playlist_remove_confirm);
    wegui_wait_key_release();
}

/* 记录当前曲目路径；取不到时退回“回到上次浏览位置”。 */
static void player_browse_current(void)
{
    s_jump_pending = 0u;
    if (app_player_copy_path(s_jump_path, sizeof(s_jump_path)) == ERR_OK)
        s_jump_pending = 1u;
}

typedef struct {
    const char *name;
    uint16_t index; /**< 目录序号从 1 起，0 表示未命中 */
} player_find_ctx_t;

static int player_find_visit(const fs_dir_entry_t *entry, void *user_data)
{
    player_find_ctx_t *ctx = (player_find_ctx_t *)user_data;

    if (entry->is_dir || strcmp(entry->name, ctx->name) != 0) return 0;
    if (entry->index > UINT16_MAX) return 0;
    ctx->index = (uint16_t)entry->index;
    return 1;
}

/* 进入浏览器后定位到曲目所在目录；目录不存在时保持原位置。 */
static void player_browse_jump_apply(void)
{
    player_find_ctx_t ctx;
    char *slash;

    if (!s_jump_pending) return;
    s_jump_pending = 0u;

    slash = strrchr(s_jump_path, '/');
    if (!slash || slash == s_jump_path) return;
    *slash = '\0';
    if (fb_select_visible_file(s_jump_path, slash + 1)) return;

    ctx.name  = slash + 1;
    ctx.index = 0u;
    if (fs_svc_dir_walk(s_jump_path, player_find_visit, &ctx) < 0) return;

    /* 文件已改名或删除时只进入目录，光标落在第 1 项。 */
    fb_set_cursor(s_jump_path, ctx.index ? ctx.index : 1u);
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
    strcpy(s_jump_path, path);
    s_playlist_navigation = PLAYER_PLAYLIST_CONFIRM_REMOVE;
}

static void player_playlist_add_selected(const char *path)
{
    if (!app_player_path_playable(path)) {
        wegui_push_message_tip(0, app_player_ui_error_text(ERR_NOT_SUPPORT, NULL), PLAYER_UI_TIP_MS);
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

static void player_playlist_return(uint8_t id)
{
    if (!s_playlist_return_history) {
        const menu_history_t music = {3u, 0};
        const menu_history_t catalog = {1u, 0};

        /* “返回播放”可从音乐菜单直接进入，补齐歌单的两级返回。 */
        Push_menu_historyPar(music);
        Push_menu_historyPar(catalog);
    }
    s_playlist_id = id;
    wegui_enter_menu(&m_music_playlist_tracks);
}

/* 平铺列表复用浏览器窗口，长按返回时优先定位当前曲目。 */
static int player_favorites_begin(void)
{
    uint16_t index;
    int rc = fb_list_begin(&s_favorite_source);

    if (rc != ERR_OK) return rc;
    if (s_jump_pending) {
        if (app_favorites_find(s_jump_path, &index, NULL) == ERR_OK)
            s_favorite_cursor = index;
        s_jump_pending = 0u;
    }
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
        s_jump_pending = 0u;   /* 读卡器占用时无法定位，丢弃本次请求 */
        fb_set_path(APP_SD0_DRIVE);
        fb_set_callback(NULL);
        fb_begin();
        s_browser_started = 1u;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "关USB读卡器" : "Turn off\nUSB reader", PLAYER_UI_TIP_MS);
    }
#endif
}

/* 统一处理进入、恢复、播放跳转及介质离线 */
void app_player_ui_browser_loop(void)
{
    app_player_media_t media;
    uint32_t generation;
    uint8_t navigation;
    int rc;
    if (s_browser_blocked) return;

    rc = app_player_get_media(&media);
    if (rc == ERR_BUSY) return;
    if (rc != ERR_OK || media != APP_PLAYER_MEDIA_READY) {
        uint8_t absent = rc == ERR_OK && media == APP_PLAYER_MEDIA_ABSENT;
        char *text = wegui.setting.language == zh_CN ?
            (absent ? "未插入SD卡" : "SD卡未就绪") :
            (absent ? "No SD card" : "SD not ready");
        s_error_notice = ERR_OK;
        s_jump_pending = 0u;   /* 未能进入浏览器，丢弃本次定位请求 */
        if (s_browser_kind >= PLAYER_BROWSER_CATALOG) player_playlist_leave_media();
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
        s_playlist_return_history = s_browser_kind == PLAYER_BROWSER_TRACKS;
        wegui_enter_menu(&m_music_play);
        return;
    }
    navigation = s_playlist_navigation;
    s_playlist_navigation = PLAYER_PLAYLIST_STAY;
    switch (navigation) {
    case PLAYER_PLAYLIST_OPEN:
        player_playlist_enter(&m_music_playlist_tracks);
        return;
    case PLAYER_PLAYLIST_PICK:
        player_playlist_enter(&m_music_playlist_add);
        return;
    case PLAYER_PLAYLIST_OPEN_REMOVE:
        s_playlist_remove_cursor = 1u;
        player_playlist_enter(&m_music_playlist_remove);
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
                s_jump_pending = 0u;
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
                s_jump_pending = 0u;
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
        /* 目录已就绪，此时定位才不会被 begin/resume 复位。 */
        if (s_browser_kind == PLAYER_BROWSER_FAVORITES) {
            if (s_jump_pending && app_favorites_find(s_jump_path, &s_favorite_cursor, NULL) == ERR_OK)
                fb_set_cursor(NULL, s_favorite_cursor);
            s_jump_pending = 0u;
            {
                uint16_t count;
                if (app_favorites_count(&count) == ERR_OK && !count)
                    wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                           "暂无收藏" : "No favorites", PLAYER_UI_TIP_MS);
            }
        } else if (s_browser_kind == PLAYER_BROWSER_TRACKS) {
            uint16_t index;
            if (s_jump_pending &&
                app_playlist_find_on_media(s_playlist_id, s_playlist_generation, s_jump_path,
                                           &index, NULL) == ERR_OK)
                fb_set_cursor(NULL, (uint16_t)(index + PLAYER_PLAYLIST_ACTION_ROWS));
            s_jump_pending = 0u;
        } else if (s_browser_kind == PLAYER_BROWSER_FILES) player_browse_jump_apply();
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
                      app_player_ui_error_text(s_error_notice, &s_view.meta.rejection);
        wegui_push_message_tip(0, error, PLAYER_UI_TIP_MS);
        s_error_notice = ERR_OK;
    }
}

/* 进入播放页时保留目录与光标，其他退出释放浏览资源 */
void app_player_ui_browser_quit(void)
{
    if (fb_is_active()) {
        if (s_browser_kind == PLAYER_BROWSER_FAVORITES) s_favorite_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_TRACKS) s_playlist_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_REMOVE) s_playlist_remove_cursor = fb_get_index();
        else if (s_browser_kind == PLAYER_BROWSER_CATALOG) s_catalog_cursor = fb_get_index();
    }
    s_jump_pending = 0u;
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
    if (track_changed || strcmp(s_title, display_title) != 0) {
        strcpy(s_title, display_title);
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
        if (s_view.display_flags & APP_PLAYER_DISPLAY_INLINE)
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
    s_lyric_status = ERR_NOT_READY;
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
        if (rc == ERR_IO || rc == ERR_FRAME) {
            s_lyric_status = rc;
            app_lyric_close();
            s_lyric_line[0] = '\0';
#if WEGUI_FONT_CHINESE_EN == 2
            s_font_dirty = 1u;
#endif
            LOG_W("lyric read failed: %d", rc);
        }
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
    s_leave = PLAYER_LEAVE_CLOSED;
    s_center_pending = 0u;
    s_center_down = 0u;
    s_center_second = 0u;
    audio_spectrum_set_active(0u);
    memset(s_spectrum_levels, 0, sizeof(s_spectrum_levels));
    memset(&s_seek, 0, sizeof(s_seek));
#if APP_POWER_EN
    s_power_result = ERR_NOT_READY;
#endif
    s_open_player = 0u;
    s_title_scroll_start = os_svc_get_tick_ms();
    s_artist_scroll_start = s_title_scroll_start;
    s_title[0] = '\0';
    s_artist[0] = '\0';
    memset(&s_view, 0, sizeof(s_view));
    app_player_get_snapshot(&s_view);
    player_update_texts(1u);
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
        s_lyric_status = ERR_NOT_READY;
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
                                   "定位失败\n请重试" : "Seek failed\nTry again", PLAYER_UI_TIP_MS);
    }
}

/* 等待双击窗口，输入上下文或曲目改变时丢弃待处理单击。 */
static void player_center_update(uint32_t now)
{
    if (!s_center_pending) return;
    if (s_leave != PLAYER_LEAVE_CLOSED ||
        s_view.track_id != s_center_track_id || !app_ui_screen_is_on() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_center_pending = 0u;
        return;
    }
    if (!s_center_down && (uint32_t)(now - s_center_click_ms) >= PLAYER_UI_DOUBLE_CLICK_MS) {
        s_center_pending = 0u;
        app_player_toggle_pause();
    }
}

/* 按播放快照推进页面，显式停止待会话清理完成后返回音乐菜单。 */
void app_player_ui_play_loop(void)
{
    app_player_media_t media;
    uint32_t now = os_svc_get_tick_ms();
    uint32_t track_id = s_view.track_id;
    uint8_t display_flags = s_view.display_flags;
    uint8_t lyric_meta_ready = s_view.meta.title[0] && s_view.meta.artist[0];
    int rc = app_player_get_media(&media);

    if (rc == ERR_OK && media != APP_PLAYER_MEDIA_READY) {
        s_error_notice = ERR_NOT_READY;
        app_player_stop();
    }
    app_player_get_snapshot(&s_view);
    if (s_view.track_id != track_id) s_center_pending = 0u;
    player_center_update(now);
    if (s_leave >= PLAYER_LEAVE_LIST && s_leave <= PLAYER_LEAVE_LYRIC &&
        wegui.tip.state == FREE && now - s_quick_timer_poll >= 1000u) {
        s_quick_timer_poll = now;
        app_player_ui_timer_begin();
    }
    if (s_favorite_track_id != s_view.track_id) {
        PLAYER_PERF_START();
        s_favorite_selected = 0u;
        if (s_view.track_id)
            (void)app_player_favorite_status(s_view.track_id, &s_favorite_selected);
        s_favorite_track_id = s_view.track_id;
        PLAYER_PERF_RECORD(PLAYER_PERF_FAVORITE);
    }
    player_update_seek_preview();
    audio_spectrum_set_active((s_view.display_flags & APP_PLAYER_DISPLAY_SPECTRUM) &&
                              s_view.state == APP_PLAYER_PLAYING && !s_view.seeking &&
                              app_ui_screen_is_on());
    audio_spectrum_read(s_spectrum_levels);
#if APP_POWER_EN
    s_power_result = app_power_get_status(&s_power);
#endif
    player_update_texts(s_view.track_id != track_id);
    if ((display_flags ^ s_view.display_flags) & APP_PLAYER_DISPLAY_INLINE)
        s_title_scroll_start = os_svc_get_tick_ms();
    if (s_view.track_id != s_lyric_track_id ||
        ((display_flags ^ s_view.display_flags) & APP_PLAYER_DISPLAY_LYRIC) ||
        (s_lyric_status == ERR_NOT_FOUND && !lyric_meta_ready &&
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
    if (app_ui_screen_is_on()) player_update_rows();
    else s_text_ready = 0u;
    if (s_view.state == APP_PLAYER_ERROR || s_view.state == APP_PLAYER_COMPLETED ||
        s_view.state == APP_PLAYER_IDLE) {
        /* 先保存退出目标，页面退出回调会清除选择层状态。 */
        menu_t *destination = s_leave == PLAYER_LEAVE_STOPPING ?
                              &m_music : m_music_play.fatherMenu;

        if (destination == &m_music && s_playlist_return_history) {
            (void)Pop_menu_historyPar();
            (void)Pop_menu_historyPar();
        }
        wegui_enter_menu(destination);
        if (destination != &m_music_browse && destination != &m_music_favorites &&
            destination != &m_music_playlist_tracks && s_error_notice) {
            wegui_push_message_tip(0, app_player_ui_error_text(s_error_notice, &s_view.meta.rejection), PLAYER_UI_TIP_MS);
            s_error_notice = ERR_OK;
        }
    }
}

/* 清理播放页资源；播放会话和停止定时由播放器管理。 */
void app_player_ui_play_quit(void)
{
    s_leave = PLAYER_LEAVE_CLOSED;
    s_center_pending = 0u;
    s_center_down = 0u;
    s_center_second = 0u;
    audio_spectrum_set_active(0u);
    memset(s_spectrum_levels, 0, sizeof(s_spectrum_levels));
    memset(&s_seek, 0, sizeof(s_seek));
    if (s_lyric_status == ERR_OK && app_lyric_suspend() == ERR_OK) {
        s_lyric_suspended = 1u;
    } else if (!s_lyric_lookup_cached) {
        app_lyric_close();
        s_lyric_status = ERR_NOT_READY;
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
        int rc = app_settings_player_save();
        if (rc == ERR_OK) s_play_volume_dirty = 0u;
        else LOG_W("player settings save failed: %d", rc);
    }
#endif
    lcd_clear_gram();
}

/* 普通溢出往返，超长文本停在句尾后复位；首尾均留出静止阅读时间。 */
static uint16_t player_text_scroll_offset(uint16_t length, uint16_t width, uint32_t elapsed)
{
    uint32_t distance;
    uint32_t move;
    uint32_t cycle;

    if (length <= width) return 0u;
    distance = (uint32_t)length - width;
    move = MAX(distance * PLAYER_UI_SCROLL_MS, PLAYER_UI_TEXT_MOVE_MIN_MS);
    cycle = PLAYER_UI_TEXT_HEAD_MS + move + PLAYER_UI_TEXT_TAIL_MS;
    if (move <= PLAYER_UI_TEXT_BOUNCE_MAX_MS) cycle += move;
    elapsed %= cycle;
    if (elapsed <= PLAYER_UI_TEXT_HEAD_MS) return 0u;
    elapsed -= PLAYER_UI_TEXT_HEAD_MS;
    if (elapsed < move) return (uint16_t)((uint64_t)distance * elapsed / move);
    elapsed -= move;
    if (move > PLAYER_UI_TEXT_BOUNCE_MAX_MS || elapsed <= PLAYER_UI_TEXT_TAIL_MS)
        return (uint16_t)distance;
    elapsed -= PLAYER_UI_TEXT_TAIL_MS;
    return (uint16_t)(distance - (uint64_t)distance * elapsed / move);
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
    move = MAX(distance * PLAYER_UI_SCROLL_MS, PLAYER_UI_LYRIC_MOVE_MIN_MS);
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
    if (s_lyric_status == ERR_FRAME) return chinese ? "歌词格式错误" : "Invalid lyrics";
    if (s_lyric_status == ERR_IO) return chinese ? "歌词读取失败" : "Lyric read failed";
    return chinese ? "未找到歌词" : "No lyrics";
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
    s_text_rows[0].offset = player_text_scroll_offset(length, 74u, now - s_title_scroll_start);
    if (!inline_heading) {
        s_text_rows[1].text = s_artist;
        s_text_rows[1].y = 12u;
        s_text_rows[1].width = 128u;
        length = lcd_get_utf8_string_xlen(s_artist);
        s_text_rows[1].offset = player_text_scroll_offset(length, 128u, now - s_artist_scroll_start);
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
    const char *name = fs_svc_path_name(s_jump_path);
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
    const char *name = fs_svc_path_name(s_jump_path);
    uint16_t length = lcd_get_utf8_string_xlen((char *)name);
    player_text_row_t row = {name, 38u, SCREEN_WIDTH, 0u, 0};

    UNUSED(frames);
    UNUSED(time_count);
    if (!app_ui_screen_is_on()) return 0u;
    if (length < row.width) row.x = (int16_t)((row.width - length) / 2u);
    row.offset = player_text_scroll_offset(length, row.width,
                                           os_svc_get_tick_ms() - s_playlist_remove_scroll_start);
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

static char *const s_quick_modes[2][APP_PLAYER_MODE_COUNT] = {
    {"Loop dir", "Sequence", "Loop one", "Random"},
    {"目录循环", "顺序播放", "单曲循环", "随机播放"},
};
static char *const s_quick_scopes[2][APP_PLAYER_SCOPE_COUNT] = {
    {"Folder", "All files"}, {"当前目录", "全部歌曲"},
};

static void player_draw_leave(void)
{
    static char *const labels[2][PLAYER_LEAVE_LYRIC] = {
        {"Back to list", "Stop playback", "Screen Off", "Play mode", "Scope", "Stop timer", "Lyrics"},
        {"返回列表", "停止播放", "立即熄屏", "播放模式", "播放范围", "定时停止", "歌词"},
    };
    uint8_t chinese = wegui.setting.language == zh_CN;
    uint8_t first;

    lcd_clear_gram();
    if (s_leave == PLAYER_LEAVE_EDIT_MODE || s_leave == PLAYER_LEAVE_EDIT_SCOPE) {
        uint8_t mode = s_leave == PLAYER_LEAVE_EDIT_MODE;
        char *const *choices = mode ? s_quick_modes[chinese] : s_quick_scopes[chinese];
        uint8_t count = mode ? APP_PLAYER_MODE_COUNT : APP_PLAYER_SCOPE_COUNT;
        char *title = labels[chinese][(mode ? PLAYER_LEAVE_MODE : PLAYER_LEAVE_SCOPE) - 1u];

        app_ui_draw_text_row(0, chinese ? "<返回" : "<Back", title, chinese ? "确定>" : "OK>");
        lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
        for (uint8_t i = 0u; i < count; i++)
            app_ui_draw_option_row(i, choices[i], NULL, s_quick_choice == i);
        return;
    }

    app_ui_draw_text_row(0, chinese ? "<返回" : "<Back", chinese ? "播放选项" : "Options",
                         chinese ? "确定>" : "OK>");
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
    first = s_leave > 4u ? (uint8_t)(s_leave - 3u) : PLAYER_LEAVE_LIST;
    for (uint8_t row = 0u; row < 4u && first + row <= PLAYER_LEAVE_LYRIC; row++) {
        uint8_t item = first + row;
        char timer_text[12];
        char *value = NULL;

        if (item == PLAYER_LEAVE_MODE && (unsigned)s_view.mode < APP_PLAYER_MODE_COUNT)
            value = s_quick_modes[chinese][s_view.mode];
        else if (item == PLAYER_LEAVE_SCOPE && (unsigned)s_view.scope < APP_PLAYER_SCOPE_COUNT)
            value = s_quick_scopes[chinese][s_view.scope];
        else if (item == PLAYER_LEAVE_TIMER) {
            if (g_app_player_timer_minutes > 0) {
                snprintf(timer_text, sizeof(timer_text), chinese ? "%d分" : "%d min", (int)g_app_player_timer_minutes);
                value = timer_text;
            } else if (s_timer_expired) {
                value = g_app_player_finish_track ? (chinese ? "播完本曲" : "Finishing") :
                                                    (chinese ? "已到时" : "Expired");
            } else value = chinese ? "关" : "Off";
        } else if (item == PLAYER_LEAVE_LYRIC)
            value = s_view.display_flags & APP_PLAYER_DISPLAY_LYRIC ?
                (chinese ? "开" : "On") : (chinese ? "关" : "Off");
        app_ui_draw_option_row(row, labels[chinese][item - 1u], value, item == s_leave);
    }
    app_ui_draw_list_scrollbar(first - 1u, PLAYER_LEAVE_LYRIC, 4u);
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
    if (s_leave >= PLAYER_LEAVE_LIST && s_leave < PLAYER_LEAVE_STOPPING) {
        player_draw_leave();
        return 1u;
    }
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
    app_ui_draw_power(APP_UI_POWER_X, APP_UI_POWER_Y,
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

/* 按当前语言显示四行格式说明，统一弹窗位置和停留时间。 */
static void player_show_format_info(char *zh, char *en)
{
    wegui_push_message_tip(4, wegui.setting.language == zh_CN ? zh : en, 8000u);
}

/* 显示 MP3 格式说明，码率字段采用常规 Layer III 上限。 */
void app_player_ui_mp3_info(void)
{
    player_show_format_info("MP3 <=320kbps\n采样 <=48kHz\n位宽 输出16bit\n声道 单/双声道",
                            "MP3 <=320kbps\nRate: <=48kHz\nBits: 16bit out\nCh: mono/stereo");
}

/* 显示 FLAC 格式说明，区分源位宽和 16-bit 输出位宽。 */
void app_player_ui_flac_info(void)
{
    player_show_format_info("FLAC 可变码率\n采样 <=48kHz\n位宽 16/24转16bit\n声道 单/双声道",
                            "FLAC variable kbps\nRate: <=48kHz\nBits:16/24->16bit\nCh: mono/stereo");
}

/* 显示 WAV PCM16 格式说明，码率字段为未压缩 PCM 数据率。 */
void app_player_ui_wav_info(void)
{
    player_show_format_info("WAV <=3072kbps\n采样 <=96kHz\n位宽 PCM16bit\n声道 单/双声道",
                            "WAV <=3072kbps\nRate: <=96kHz\nBits: PCM16bit\nCh: mono/stereo");
}

/* 选择层独占五键，确认不参与播放页的单击和双击识别。 */
static void player_leave_key(uint8_t key, Key_return_t event)
{
    int rc;

    if (s_leave == PLAYER_LEAVE_STOPPING || event != start_short_press) return;
    if (s_leave == PLAYER_LEAVE_EDIT_MODE || s_leave == PLAYER_LEAVE_EDIT_SCOPE) {
        uint8_t mode = s_leave == PLAYER_LEAVE_EDIT_MODE;
        uint8_t count = mode ? APP_PLAYER_MODE_COUNT : APP_PLAYER_SCOPE_COUNT;

        if (key == 1u && s_quick_choice) s_quick_choice--;
        else if (key == 3u && s_quick_choice + 1u < count) s_quick_choice++;
        else if (key == 2u || key == 4u) {
            if (key == 4u) {
                if (mode) {
                    player_mode_controls((app_player_mode_t)s_quick_choice);
                    app_player_ui_mode_change();
                } else {
                    player_scope_controls((app_player_scope_t)s_quick_choice);
                    app_player_ui_scope_change();
                }
            }
            s_leave = mode ? PLAYER_LEAVE_MODE : PLAYER_LEAVE_SCOPE;
            wegui_wait_key_release();
        }
        return;
    }
    if (key == 1u && s_leave > PLAYER_LEAVE_LIST) s_leave--;
    else if (key == 3u && s_leave < PLAYER_LEAVE_LYRIC) s_leave++;
    else if (key == 2u) {
        s_leave = PLAYER_LEAVE_CLOSED;
        wegui_wait_key_release();
    } else if (key == 4u) {
        if (s_leave == PLAYER_LEAVE_LIST) {
            player_browse_current();
            if (s_view.playlist_id) {
                int status = fs_svc_get_generation(APP_SD0_DRIVE, &s_playlist_generation);
                if (status != ERR_OK) {
                    if (s_playlist_return_history) {
                        (void)Pop_menu_historyPar();
                        (void)Pop_menu_historyPar();
                    }
                    wegui_enter_menu(&m_music);
                    player_playlist_tip(status);
                } else player_playlist_return(s_view.playlist_id);
            } else wegui_enter_menu(s_view.favorites ? &m_music_favorites : &m_music_browse);
        } else if (s_leave == PLAYER_LEAVE_SCREEN_OFF) {
            s_leave = PLAYER_LEAVE_CLOSED;
            app_ui_screen_off_now();
        } else if (s_leave == PLAYER_LEAVE_STOP) {
            rc = player_request_stop();
            if (rc == ERR_OK || rc == ERR_NOT_READY) s_leave = PLAYER_LEAVE_STOPPING;
        } else if (s_leave == PLAYER_LEAVE_MODE) {
            s_quick_choice = (uint8_t)s_view.mode;
            s_leave = PLAYER_LEAVE_EDIT_MODE;
        } else if (s_leave == PLAYER_LEAVE_SCOPE) {
            s_quick_choice = (uint8_t)s_view.scope;
            s_leave = PLAYER_LEAVE_EDIT_SCOPE;
        } else if (s_leave == PLAYER_LEAVE_TIMER) {
            wegui_enter_menu(&m_music_timer_remaining);
        } else if (s_leave == PLAYER_LEAVE_LYRIC) {
            player_display_controls(s_view.display_flags);
            g_app_player_lyric_selected ^= 1u;
            app_player_ui_display_change();
        }
        wegui_wait_key_release();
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
                                               s_jump_path, sizeof(s_jump_path));
            if (rc == ERR_OK) player_playlist_open_remove_confirm();
            else player_playlist_tip(rc);
        }
    }
}

/* 五键由播放页自行解释，菜单返回逻辑不介入 */
void app_player_ui_key(uint8_t key, Key_return_t event)
{
    uint8_t volume = s_view.volume;
    uint32_t now;

    /* 空扫描不算其他按键操作，不能清除中键的单击/双击等待。 */
    if (event == key_return_none) return;
    if (wegui.menu == &m_music_playlist_remove_confirm) {
        if (event == start_short_press && key == 2u) {
            (void)wegui_mlist_Back_menu();
            wegui_wait_key_release();
        } else if (event == start_short_press && key == 4u) {
            int rc = player_playlist_write_track(APP_PLAYLIST_REMOVE, s_jump_path);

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

    if (s_leave != PLAYER_LEAVE_CLOSED) {
        player_leave_key(key, event);
        return;
    }
    if (key == 5u && event == start_long_press) {
        s_center_pending = 0u;
        s_center_down = 0u;
        s_center_second = 0u;
        memset(&s_seek, 0, sizeof(s_seek));
        s_leave = PLAYER_LEAVE_LIST;
        s_quick_timer_poll = now;
        app_player_ui_timer_begin();
        wegui_wait_key_release();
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
