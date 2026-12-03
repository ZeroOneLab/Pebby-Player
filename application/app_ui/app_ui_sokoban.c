/**
 * @file    app_ui_sokoban.c
 * @brief   小地图推箱子、有限撤销与本地关卡进度
 */
#include "app_ui_sokoban.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_ui_menu.h"
#include "app_ui.h"
#include "app_ui_screen.h"
#include "error_code.h"
#include "lcd_driver.h"
#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"
#include "os_svc.h"
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"
#endif

#define LOG_TAG "app_sokoban"
#include "log_svc.h"

#define SOKOBAN_COLS          8u
#define SOKOBAN_ROWS          8u
#define SOKOBAN_CELLS         (SOKOBAN_COLS * SOKOBAN_ROWS)
#define SOKOBAN_UNDO          32u
#define SOKOBAN_DOUBLE_CLICK_MS 280u
#define SOKOBAN_WALL          1u
#define SOKOBAN_GOAL          2u
#define SOKOBAN_BOX           4u
#define SOKOBAN_PUSH          4u
#define SOKOBAN_RECORD_KEY    "game.sokoban.square.v1"
#define SOKOBAN_RECORD_BYTES  (12u + APP_SOKOBAN_LEVELS * 4u)

enum { SOKOBAN_PLAY, SOKOBAN_PAUSED, SOKOBAN_WIN,
       SOKOBAN_REVIEW, SOKOBAN_MENU_LEVEL_SELECT };

/* 固定八列八行。# 墙、. 目标、$ 箱、@ 人，* 与 + 为目标上的箱与人。 */
static const char s_levels[APP_SOKOBAN_LEVELS][SOKOBAN_CELLS + 1u] = {
    "########"
    "#      #"
    "#  .   #"
    "#      #"
    "#  $   #"
    "#  @   #"
    "#      #"
    "########",
    "########"
    "#      #"
    "# .#   #"
    "# $    #"
    "#  ##  #"
    "#    @ #"
    "#      #"
    "########",
    "########"
    "#@  # .#"
    "# #    #"
    "# #$ # #"
    "#   #  #"
    "###   $#"
    "#  .#  #"
    "########",
    "########"
    "#  #   #"
    "#  #.  #"
    "# $    #"
    "# @##  #"
    "#   $  #"
    "# .    #"
    "########",
    "########"
    "# $   .#"
    "# ## # #"
    "#      #"
    "#  ##  #"
    "# $    #"
    "#    @.#"
    "########",
    "########"
    "#  #   #"
    "#@ #$  #"
    "#    # #"
    "# #  $.#"
    "#  . # #"
    "# ##   #"
    "########",
    "########"
    "#      #"
    "#.###  #"
    "#  $ #$#"
    "#  $  .#"
    "## #   #"
    "#@  .  #"
    "########",
    "########"
    "#  @#  #"
    "# #    #"
    "#   # .#"
    "# $$  ##"
    "# #    #"
    "# $ .. #"
    "########",
};

/* 仅 UI 任务持有；棋盘位标志与撤销环独立，撤销不会丢失目标格。 */
typedef struct {
    uint32_t best[APP_SOKOBAN_LEVELS]; /**< 各关最少步数，零表示未通关 */
    uint32_t moves;
    uint32_t center_click_ms;
    int record_error;
    int save_error;
    uint8_t board[SOKOBAN_CELLS];
    uint8_t undo[SOKOBAN_UNDO]; /**< 低两位为方向，第三位表示曾推箱 */
    uint8_t player;
    uint8_t level;
    uint8_t undo_head;
    uint8_t undo_count;
    uint8_t state;
    uint8_t focus;
    uint8_t center_down;
    uint8_t center_pending;
    uint8_t dirty;
    uint8_t progress_dirty;
} sokoban_ui_t;

typedef char sokoban_state_fits_budget[(sizeof(sokoban_ui_t) <= APP_UI_GAME_BYTES) ? 1 : -1];
static sokoban_ui_t *s_sokoban;

#if APP_STORAGE_PARAM_EN
static uint32_t sokoban_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static void sokoban_put_u32(uint8_t *data, uint32_t value)
{
    for (uint8_t i = 0u; i < 4u; i++) data[i] = (uint8_t)(value >> (i * 8u));
}

static uint32_t sokoban_crc(const uint8_t *data, uint32_t size)
{
    uint32_t crc = UINT32_MAX;

    while (size--) {
        crc ^= *data++;
        for (uint8_t bit = 0u; bit < 8u; bit++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

/* 先完整校验再使用；损坏或读取失败的记录仅由显式清空操作删除。 */
static int sokoban_load(uint32_t *best, uint8_t *level)
{
    uint8_t data[SOKOBAN_RECORD_BYTES] = {0};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_get_blob(store, SOKOBAN_RECORD_KEY, data, sizeof(data));
    if (rc == ERR_NOT_FOUND) return ERR_OK;
    if (rc != ERR_OK) return rc;
    if (memcmp(data, "SKB\x01", 4u) || data[4] >= APP_SOKOBAN_LEVELS ||
        data[5] || data[6] || data[7] ||
        sokoban_u32(data + sizeof(data) - 4u) != sokoban_crc(data, sizeof(data) - 4u))
        return ERR_FS_CORRUPT;
    for (uint8_t i = 0u; i < APP_SOKOBAN_LEVELS; i++)
        best[i] = sokoban_u32(data + 8u + i * 4u);
    if (level) *level = data[4];
    return ERR_OK;
}

static int sokoban_save(void)
{
    uint8_t data[SOKOBAN_RECORD_BYTES] = {'S', 'K', 'B', 1u};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);

    if (!store) return ERR_NOT_READY;
    data[4] = s_sokoban->level;
    for (uint8_t i = 0u; i < APP_SOKOBAN_LEVELS; i++)
        sokoban_put_u32(data + 8u + i * 4u, s_sokoban->best[i]);
    sokoban_put_u32(data + sizeof(data) - 4u, sokoban_crc(data, sizeof(data) - 4u));
    return nvs_svc_set_blob(store, SOKOBAN_RECORD_KEY, data, sizeof(data));
}
#else
static int sokoban_load(uint32_t *best, uint8_t *level)
{
    (void)best;
    (void)level;
    return ERR_OK;
}
static int sokoban_save(void) { return ERR_OK; }
#endif

static void sokoban_flush(void)
{
    if (!s_sokoban->progress_dirty) return;
    s_sokoban->save_error = s_sokoban->record_error == ERR_OK ?
                            sokoban_save() : s_sokoban->record_error;
    if (s_sokoban->save_error == ERR_OK) s_sokoban->progress_dirty = 0u;
    else LOG_W("progress not saved: %d", s_sokoban->save_error);
}

/* 行首尾不相连，棋盘外返回无效格编号。 */
static uint8_t sokoban_neighbor(uint8_t cell, uint8_t direction)
{
    switch (direction) {
    case 0u: return cell >= SOKOBAN_COLS ? (uint8_t)(cell - SOKOBAN_COLS) : SOKOBAN_CELLS;
    case 1u: return cell % SOKOBAN_COLS + 1u < SOKOBAN_COLS ? (uint8_t)(cell + 1u) : SOKOBAN_CELLS;
    case 2u: return cell + SOKOBAN_COLS < SOKOBAN_CELLS ? (uint8_t)(cell + SOKOBAN_COLS) : SOKOBAN_CELLS;
    case 3u: return cell % SOKOBAN_COLS ? (uint8_t)(cell - 1u) : SOKOBAN_CELLS;
    default: return SOKOBAN_CELLS;
    }
}

static void sokoban_start(void)
{
    for (uint8_t i = 0u; i < SOKOBAN_CELLS; i++) {
        char cell = s_levels[s_sokoban->level][i];

        s_sokoban->board[i] = (cell == '#' || cell == '_') ? SOKOBAN_WALL :
            (uint8_t)(((cell == '.' || cell == '*' || cell == '+') ? SOKOBAN_GOAL : 0u) |
                      ((cell == '$' || cell == '*') ? SOKOBAN_BOX : 0u));
        if (cell == '@' || cell == '+') s_sokoban->player = i;
    }
    s_sokoban->moves = 0u;
    s_sokoban->undo_head = 0u;
    s_sokoban->undo_count = 0u;
    s_sokoban->state = SOKOBAN_PLAY;
    s_sokoban->center_down = 0u;
    s_sokoban->center_pending = 0u;
    s_sokoban->dirty = 1u;
}

static void sokoban_move(uint8_t direction)
{
    uint8_t next = sokoban_neighbor(s_sokoban->player, direction);
    uint8_t entry = direction;

    if (next >= SOKOBAN_CELLS || (s_sokoban->board[next] & SOKOBAN_WALL) ||
        s_sokoban->moves == UINT32_MAX) return;
    if (s_sokoban->board[next] & SOKOBAN_BOX) {
        uint8_t beyond = sokoban_neighbor(next, direction);

        if (beyond >= SOKOBAN_CELLS ||
            (s_sokoban->board[beyond] & (SOKOBAN_WALL | SOKOBAN_BOX))) return;
        s_sokoban->board[next] &= (uint8_t)~SOKOBAN_BOX;
        s_sokoban->board[beyond] |= SOKOBAN_BOX;
        entry |= SOKOBAN_PUSH;
    }
    s_sokoban->undo[s_sokoban->undo_head] = entry;
    s_sokoban->undo_head = (uint8_t)((s_sokoban->undo_head + 1u) % SOKOBAN_UNDO);
    if (s_sokoban->undo_count < SOKOBAN_UNDO) s_sokoban->undo_count++;
    s_sokoban->player = next;
    s_sokoban->moves++;
    s_sokoban->dirty = 1u;
    for (uint8_t i = 0u; i < SOKOBAN_CELLS; i++)
        if ((s_sokoban->board[i] & SOKOBAN_BOX) && !(s_sokoban->board[i] & SOKOBAN_GOAL)) return;
    s_sokoban->state = SOKOBAN_REVIEW;
    s_sokoban->focus = s_sokoban->level + 1u < APP_SOKOBAN_LEVELS ? 1u : 2u;
    s_sokoban->center_down = 0u;
    if (!s_sokoban->best[s_sokoban->level] || s_sokoban->moves < s_sokoban->best[s_sokoban->level]) {
        s_sokoban->best[s_sokoban->level] = s_sokoban->moves;
        s_sokoban->progress_dirty = 1u;
    }
    sokoban_flush();
    wegui_wait_key_release();
}

static void sokoban_undo(void)
{
    uint8_t entry, previous;

    if (!s_sokoban->undo_count) return;
    s_sokoban->undo_head = (uint8_t)((s_sokoban->undo_head + SOKOBAN_UNDO - 1u) % SOKOBAN_UNDO);
    entry = s_sokoban->undo[s_sokoban->undo_head];
    previous = sokoban_neighbor(s_sokoban->player, (uint8_t)((entry & 3u) ^ 2u));
    if (entry & SOKOBAN_PUSH) {
        uint8_t box = sokoban_neighbor(s_sokoban->player, (uint8_t)(entry & 3u));

        s_sokoban->board[box] &= (uint8_t)~SOKOBAN_BOX;
        s_sokoban->board[s_sokoban->player] |= SOKOBAN_BOX;
    }
    s_sokoban->player = previous;
    s_sokoban->moves--;
    s_sokoban->undo_count--;
    s_sokoban->dirty = 1u;
}

static uint8_t sokoban_open(void)
{
    s_sokoban = app_ui_game_acquire(sizeof(*s_sokoban));
    if (!s_sokoban) { LOG_W("game workspace unavailable"); return 0u; }
    memset(s_sokoban, 0, sizeof(*s_sokoban));
    s_sokoban->record_error = sokoban_load(s_sokoban->best, &s_sokoban->level);
    if (s_sokoban->record_error != ERR_OK)
        LOG_W("progress unavailable: %d", s_sokoban->record_error);
    s_sokoban->dirty = 1u;
    return 1u;
}

/* 从上次保存的选关位置开始，局中棋盘不持久化。 */
void app_sokoban_ui_begin(void)
{
    if (sokoban_open()) sokoban_start();
}

/* 关卡均可直接选择，通关数与最佳步数独立展示。 */
void app_sokoban_ui_levels_begin(void)
{
    if (sokoban_open()) s_sokoban->state = SOKOBAN_MENU_LEVEL_SELECT;
}

int app_sokoban_ui_read_records(uint32_t *best)
{
    return sokoban_load(best, NULL);
}

/* 保存变化的选关位置并归还游戏区。 */
void app_sokoban_ui_quit(void)
{
    if (s_sokoban) sokoban_flush();
    app_ui_game_release(s_sokoban);
    s_sokoban = NULL;
    lcd_clear_gram();
}

static void sokoban_pause(void)
{
    s_sokoban->state = SOKOBAN_PAUSED;
    s_sokoban->focus = 0u;
    s_sokoban->center_down = 0u;
    s_sokoban->center_pending = 0u;
    s_sokoban->dirty = 1u;
    wegui_wait_key_release();
}

static uint8_t sokoban_single_click_due(uint32_t now)
{
    return s_sokoban->center_pending && !s_sokoban->center_down &&
           now - s_sokoban->center_click_ms >= SOKOBAN_DOUBLE_CLICK_MS;
}

/* 遮挡时取消待判定的中键操作，单击窗口到期才打开暂停。 */
void app_sokoban_ui_loop(void)
{
    if (!s_sokoban) return;
    if (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_sokoban->center_down = 0u;
        s_sokoban->center_pending = 0u;
    } else if (sokoban_single_click_due(os_svc_get_tick_ms())) {
        sokoban_pause();
    }
}

/* 删除成功才更新内存；不会触及其他游戏记录。 */
int app_sokoban_ui_reset_progress(void)
{
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_del(store, SOKOBAN_RECORD_KEY);
    if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
#endif
    if (s_sokoban) {
        memset(s_sokoban->best, 0, sizeof(s_sokoban->best));
        s_sokoban->level = 0u;
        s_sokoban->record_error = ERR_OK;
        s_sokoban->save_error = ERR_OK;
        s_sokoban->progress_dirty = 0u;
        s_sokoban->dirty = 1u;
    }
    return ERR_OK;
}

static void sokoban_center(int16_t y, char *text)
{
    lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - lcd_get_utf8_string_xlen(text)) / 2), y, text);
}

static uint8_t sokoban_has_next(void)
{
    return s_sokoban->level + 1u < APP_SOKOBAN_LEVELS;
}

static void sokoban_choices(uint8_t chinese)
{
    uint8_t count = sokoban_has_next() ? 3u : 2u;
    int16_t width = SCREEN_WIDTH / count;
    char *labels[] = {chinese ? "重玩" : "Retry", chinese ? "下关" : "Next",
                      chinese ? "退出" : "Exit"};

    labels[count - 1u] = labels[2];
    for (uint8_t i = 0u; i < count; i++) {
        int16_t x = i * width;
        char *text = labels[i];

        lcd_draw_box(x, 45, x + width - 2, 63);
        if (s_sokoban->focus == i) {
            lcd_fill_box(x, 45, x + width - 2, 63);
            lcd_set_driver_mode(write_0);
        }
        lcd_draw_utf8_string((int16_t)(x + (width - lcd_get_utf8_string_xlen(text)) / 2), 48, text);
        lcd_set_driver_mode(write_1);
    }
}

static void sokoban_stat(int16_t y, char prefix, uint32_t value)
{
    char text[12];

    if (value > 99999u) snprintf(text, sizeof(text), "%c:99999+", prefix);
    else snprintf(text, sizeof(text), "%c:%lu", prefix, (unsigned long)value);
    lcd_draw_utf8_string(71, y, text);
}

static void sokoban_draw_board(void)
{
    char text[12];

    for (uint8_t i = 0u; i < SOKOBAN_CELLS; i++) {
        int16_t x = (int16_t)(i % SOKOBAN_COLS * 8u);
        int16_t y = (int16_t)(i / SOKOBAN_COLS * 8u);
        uint8_t cell = s_sokoban->board[i];

        if (s_levels[s_sokoban->level][i] == '_') continue;
        if (cell & SOKOBAN_WALL) {
            lcd_draw_box(x, y, (int16_t)(x + 7), (int16_t)(y + 7));
            lcd_fill_box((int16_t)(x + 2), (int16_t)(y + 2), (int16_t)(x + 5), (int16_t)(y + 5));
        } else if (cell & SOKOBAN_BOX) {
            lcd_draw_box((int16_t)(x + 1), (int16_t)(y + 1), (int16_t)(x + 6), (int16_t)(y + 6));
            if (cell & SOKOBAN_GOAL)
                lcd_fill_box((int16_t)(x + 2), (int16_t)(y + 2), (int16_t)(x + 5), (int16_t)(y + 5));
            else {
                lcd_draw_line(x + 2, y + 2, x + 5, y + 5);
                lcd_draw_line(x + 2, y + 5, x + 5, y + 2);
            }
        } else if (cell & SOKOBAN_GOAL) {
            lcd_draw_box((int16_t)(x + 3), (int16_t)(y + 3), (int16_t)(x + 4), (int16_t)(y + 4));
        }
        if (i == s_sokoban->player) {
            lcd_fill_box((int16_t)(x + 3), (int16_t)(y + 1), (int16_t)(x + 4), (int16_t)(y + 2));
            lcd_fill_box((int16_t)(x + 2), (int16_t)(y + 3), (int16_t)(x + 5), (int16_t)(y + 5));
            lcd_draw_pixl((int16_t)(x + 2), (int16_t)(y + 6));
            lcd_draw_pixl((int16_t)(x + 5), (int16_t)(y + 6));
        }
    }
    lcd_draw_line(67, 0, 67, SCREEN_HIGH - 1);
    snprintf(text, sizeof(text), "L%02u/%02u", (unsigned)(s_sokoban->level + 1u), (unsigned)APP_SOKOBAN_LEVELS);
    lcd_draw_utf8_string(71, 0, text);
    sokoban_stat(13, 'M', s_sokoban->moves);
    sokoban_stat(26, 'B', s_sokoban->best[s_sokoban->level]);
    if (s_sokoban->state == SOKOBAN_REVIEW)
        lcd_draw_utf8_string(71, 39, wegui.setting.language == zh_CN ? "完成" : "WIN");
    else sokoban_stat(39, 'U', s_sokoban->undo_count);
    lcd_draw_utf8_string(71, 52, s_sokoban->state == SOKOBAN_REVIEW ?
                         (wegui.setting.language == zh_CN ? "中键" : "OK:Menu") :
                         (wegui.setting.language == zh_CN ? "双击撤销" : "2xOK:Undo"));
}

/* 所有绘制数据来自页面内存，目标上的人和箱保持独立格属性。 */
uint8_t app_sokoban_ui_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[32];

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;
    if (s_sokoban && !s_sokoban->dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (!s_sokoban) {
        sokoban_center(20, chinese ? "内存不足" : "Not enough memory");
        if (wegui.menu == &m_game_sokoban_levels)
            sokoban_center(40, chinese ? "<返回" : "<Back");
        else sokoban_center(40, chinese ? "长按中键返回" : "Hold center: back");
        return 1u;
    }
    s_sokoban->dirty = 0u;
    switch (s_sokoban->state) {
    case SOKOBAN_PLAY:
    case SOKOBAN_REVIEW:
        sokoban_draw_board();
        break;
    case SOKOBAN_MENU_LEVEL_SELECT: {
        uint8_t completed = 0u;

        for (uint8_t i = 0u; i < APP_SOKOBAN_LEVELS; i++) if (s_sokoban->best[i]) completed++;
        snprintf(text, sizeof(text), chinese ? "关卡 %02u/%02u" : "Level %02u/%02u", (unsigned)(s_sokoban->level + 1u), (unsigned)APP_SOKOBAN_LEVELS);
        sokoban_center(0, text);
        snprintf(text, sizeof(text), chinese ? "完成 %u/%u" : "Solved %u/%u", (unsigned)completed, (unsigned)APP_SOKOBAN_LEVELS);
        sokoban_center(14, text);
        if (s_sokoban->record_error != ERR_OK) sokoban_center(28, chinese ? "记录不可用" : "Record unavailable");
        else if (!s_sokoban->best[s_sokoban->level]) sokoban_center(28, chinese ? "尚未完成" : "Not solved");
        else {
            snprintf(text, sizeof(text), chinese ? "最佳 %lu" : "Best %lu", (unsigned long)s_sokoban->best[s_sokoban->level]);
            sokoban_center(28, text);
        }
        sokoban_center(40, chinese ? "上下选关" : "Up/Down: level");
        sokoban_center(52, chinese ? "<返回  开始>" : "<Back  Play>");
        break;
    }
    case SOKOBAN_WIN:
        sokoban_center(0, chinese ? "完成 长按返回" : "Win / Hold:Back");
        snprintf(text, sizeof(text), chinese ? "步数 %lu" : "Moves %lu", (unsigned long)s_sokoban->moves);
        sokoban_center(14, text);
        if (s_sokoban->save_error != ERR_OK || s_sokoban->record_error != ERR_OK)
            sokoban_center(28, chinese ? "进度未保存" : "Progress not saved");
        else {
            snprintf(text, sizeof(text), chinese ? "最佳 %lu" : "Best %lu", (unsigned long)s_sokoban->best[s_sokoban->level]);
            sokoban_center(28, text);
        }
        sokoban_choices(chinese);
        break;
    case SOKOBAN_PAUSED:
        sokoban_draw_board();
        app_ui_draw_game_pause(s_sokoban->focus);
        break;
    }
    return 1u;
}

static void sokoban_confirm(void)
{
    switch (s_sokoban->state) {
    case SOKOBAN_REVIEW:
        s_sokoban->state = SOKOBAN_WIN;
        break;
    case SOKOBAN_PAUSED:
        if (s_sokoban->focus == 0u) s_sokoban->state = SOKOBAN_PLAY;
        else if (s_sokoban->focus == 1u) sokoban_start();
        else (void)wegui_mlist_Back_menu();
        break;
    case SOKOBAN_WIN:
        if (s_sokoban->focus == 0u) sokoban_start();
        else if (s_sokoban->focus == 1u && sokoban_has_next()) {
            s_sokoban->level++;
            s_sokoban->progress_dirty = 1u;
            sokoban_start();
        } else (void)wegui_mlist_Back_menu();
        break;
    default:
        break;
    }
    if (s_sokoban) s_sokoban->dirty = 1u;
    wegui_wait_key_release();
}

static void sokoban_choose_level(int8_t step)
{
    int16_t target = (int16_t)s_sokoban->level + step;
    if (target < 0 || target >= (int16_t)APP_SOKOBAN_LEVELS) return;
    s_sokoban->level = (uint8_t)target;
    s_sokoban->progress_dirty = 1u;
    s_sokoban->dirty = 1u;
}

static void sokoban_menu_level_key(uint8_t key, Key_return_t event)
{
    if (event == start_short_press && key == 2u) {
        s_sokoban->progress_dirty = 0u;
        wegui_mlist_Back_menu();
        wegui_wait_key_release();
    } else if (event == start_short_press && key == 4u) {
        sokoban_start();
        wegui_wait_key_release();
    } else if (event == start_short_press || event == long_press_trig || event == long_long_press_trig) {
        if (key == 1u) sokoban_choose_level(-1);
        else if (key == 3u) sokoban_choose_level(1);
    }
}

/* 首次松手后等待下一击，第二次松手直接撤销一步。 */
static void sokoban_play_center(Key_return_t event)
{
    uint32_t now = os_svc_get_tick_ms();

    if (event == start_long_press ||
        (event == start_short_press && sokoban_single_click_due(now))) {
        sokoban_pause();
    } else if (event == start_short_press) {
        s_sokoban->center_down = 1u;
    } else if (event == end_short_press && s_sokoban->center_down) {
        s_sokoban->center_down = 0u;
        if (s_sokoban->center_pending) {
            s_sokoban->center_pending = 0u;
            sokoban_undo();
        } else {
            s_sokoban->center_click_ms = now;
            s_sokoban->center_pending = 1u;
        }
    }
}

void app_sokoban_ui_key(uint8_t key, Key_return_t event)
{
    if (event == key_return_none) return;
    if (!s_sokoban) {
        if (wegui.menu == &m_game_sokoban_levels) {
            if (key == 2u && event == start_short_press) wegui_mlist_Back_menu();
        } else if (key == 5u && event == start_long_press) (void)wegui_mlist_Back_menu();
        return;
    }
    if (s_sokoban->state == SOKOBAN_MENU_LEVEL_SELECT) {
        sokoban_menu_level_key(key, event);
        return;
    }
    if (key == 5u && s_sokoban->state == SOKOBAN_PLAY) {
        sokoban_play_center(event);
        return;
    }
    if (key == 5u && event == start_long_press) {
        s_sokoban->center_down = 0u;
        if (s_sokoban->state == SOKOBAN_WIN) s_sokoban->state = SOKOBAN_REVIEW;
        else if (s_sokoban->state == SOKOBAN_REVIEW) s_sokoban->state = SOKOBAN_WIN;
        s_sokoban->dirty = 1u;
        wegui_wait_key_release();
        return;
    }
    if (key == 5u) {
        if (event == start_short_press) s_sokoban->center_down = 1u;
        else if (event == end_short_press && s_sokoban->center_down) {
            s_sokoban->center_down = 0u;
            sokoban_confirm();
        } else s_sokoban->center_down = 0u;
        return;
    }
    if (event != start_short_press || key < 1u || key > 4u || s_sokoban->center_down ||
        s_sokoban->center_pending ||
        s_sokoban->state == SOKOBAN_REVIEW) return;
    if (s_sokoban->state == SOKOBAN_PLAY) {
        sokoban_move(key == 1u ? 0u : key == 2u ? 3u : key == 3u ? 2u : 1u);
    } else {
        uint8_t last = s_sokoban->state == SOKOBAN_PAUSED || sokoban_has_next() ? 2u : 1u;
        if (key == 2u && s_sokoban->focus) s_sokoban->focus--;
        else if (key == 4u && s_sokoban->focus < last) s_sokoban->focus++;
    }
    if (s_sokoban) s_sokoban->dirty = 1u;
}
