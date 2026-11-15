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

#define SOKOBAN_COLS          10u
#define SOKOBAN_ROWS          8u
#define SOKOBAN_CELLS         (SOKOBAN_COLS * SOKOBAN_ROWS)
#define SOKOBAN_UNDO          32u
#define SOKOBAN_WALL          1u
#define SOKOBAN_GOAL          2u
#define SOKOBAN_BOX           4u
#define SOKOBAN_PUSH          4u
#define SOKOBAN_RECORD_KEY    "game.sokoban.progress"
#define SOKOBAN_RECORD_BYTES  (12u + APP_SOKOBAN_LEVELS * 4u)

enum { SOKOBAN_PLAY, SOKOBAN_ACTIONS, SOKOBAN_WIN, SOKOBAN_LEVEL_SELECT,
       SOKOBAN_REVIEW, SOKOBAN_MENU_LEVEL_SELECT };

/* 固定十列八行；# 墙、_ 外围空白、. 目标、$ 箱、@ 人，* 与 + 为目标上的箱与人。 */
static const char s_levels[APP_SOKOBAN_LEVELS][SOKOBAN_CELLS + 1u] = {
    "__________"
    "__######__"
    "__#   .#__"
    "__# $  #__"
    "__#@   #__"
    "__#    #__"
    "__######__"
    "__________",
    "_########_"
    "_#      #_"
    "_#  # $.#_"
    "_#   @# #_"
    "_# #    #_"
    "_# $  . #_"
    "_########_"
    "__________",
    "_########_"
    "_#      #_"
    "_#@#  $$#_"
    "_#   # .#_"
    "_#      #_"
    "_#  # . #_"
    "_########_"
    "__________",
    "__________"
    "_#######__"
    "_#.$  @#__"
    "_#.# $ #__"
    "_# $ # #__"
    "_#  .  #__"
    "_#######__"
    "__________",
    "__________"
    "_########_"
    "_#     .#_"
    "_# ## $ #_"
    "_#  * #@#_"
    "_#      #_"
    "_########_"
    "__________",
    "__________"
    "__######__"
    "__#   .#__"
    "__#@ $ #__"
    "__# $$ #__"
    "__#  ..#__"
    "__######__"
    "__________",
    "__________"
    "_#######__"
    "_#     #__"
    "_# # $ #__"
    "_#   # #__"
    "_#@  . #__"
    "_#######__"
    "__________",
    "__________"
    "__######__"
    "__#.   #__"
    "__# $. #__"
    "__# *$@#__"
    "__#    #__"
    "__######__"
    "__________",
    "_#######__"
    "_#.    #__"
    "_# *#$ #__"
    "_#   . #__"
    "_#$#   #__"
    "_#   @ #__"
    "_#######__"
    "__________",
    "_#######__"
    "_#.    #__"
    "_# $#  #__"
    "_#   @.#__"
    "_# # $ #__"
    "_#     #__"
    "_#######__"
    "__________",
    "__________"
    "_########_"
    "_#  . $@#_"
    "_# ## $ #_"
    "_#    # #_"
    "_#  ..$ #_"
    "_########_"
    "__________",
    "_#######__"
    "_#.    #__"
    "_#$ #$@#__"
    "_#   ..#__"
    "_# # $ #__"
    "_#     #__"
    "_#######__"
    "__________",
    "_########_"
    "_#      #_"
    "_# #    #_"
    "_#   # .#_"
    "_#. $ $$#_"
    "_#  #.@ #_"
    "_########_"
    "__________",
    "_########_"
    "_#.    .#_"
    "_# #@   #_"
    "_#   #  #_"
    "_# $ $  #_"
    "_#  #   #_"
    "_########_"
    "__________",
    "__________"
    "_########_"
    "_# $+$ .#_"
    "_# ##  .#_"
    "_#    #$#_"
    "_#      #_"
    "_########_"
    "__________",
    "_########_"
    "_#      #_"
    "_# $# $ #_"
    "_# .  #.#_"
    "_#@#    #_"
    "_# $   .#_"
    "_########_"
    "__________",
    "__________"
    "_#######__"
    "_#     #__"
    "_# #.$ #__"
    "_# $ # #__"
    "_#@   .#__"
    "_#######__"
    "__________",
    "_#######__"
    "_#     #__"
    "_# $#  #__"
    "_#  @$ #__"
    "_# #.  #__"
    "_#.    #__"
    "_#######__"
    "__________",
    "_########_"
    "_#   .  #_"
    "_# # $* #_"
    "_#   #. #_"
    "_# $    #_"
    "_#@ #   #_"
    "_########_"
    "__________",
    "_########_"
    "_#     @#_"
    "_#.#. $ #_"
    "_#   #  #_"
    "_# $ $  #_"
    "_#  #.  #_"
    "_########_"
    "__________",
};

/* 仅 UI 任务持有；棋盘位标志与撤销环独立，撤销不会丢失目标格。 */
typedef struct {
    uint32_t best[APP_SOKOBAN_LEVELS]; /**< 各关最少步数，零表示未通关 */
    uint32_t moves;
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

/* 回合制页面没有自动推进；遮挡期间取消跨提示的短按确认。 */
void app_sokoban_ui_loop(void)
{
    if (s_sokoban && (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING))) s_sokoban->center_down = 0u;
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

static void sokoban_choices(char *first, char *second, char *third)
{
    for (uint8_t i = 0u; i < 3u; i++) {
        int16_t x = (int16_t)(i * 43u);
        char *text = i == 0u ? first : i == 1u ? second : third;

        lcd_draw_box(x, 45, (int16_t)(x + 41), 63);
        if (s_sokoban->focus == i) {
            lcd_fill_box(x, 45, (int16_t)(x + 41), 63);
            lcd_set_driver_mode(write_0);
        }
        lcd_draw_utf8_string((int16_t)(x + (42 - lcd_get_utf8_string_xlen(text)) / 2), 48, text);
        lcd_set_driver_mode(write_1);
    }
}

static void sokoban_stat(int16_t y, char prefix, uint32_t value)
{
    char text[12];

    if (value > 99999u) snprintf(text, sizeof(text), "%c:99999+", prefix);
    else snprintf(text, sizeof(text), "%c:%lu", prefix, (unsigned long)value);
    lcd_draw_utf8_string(80, y, text);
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
                lcd_draw_pixl((int16_t)(x + 2), (int16_t)(y + 2));
                lcd_draw_pixl((int16_t)(x + 5), (int16_t)(y + 5));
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
    snprintf(text, sizeof(text), "L%02u/20", (unsigned)(s_sokoban->level + 1u));
    lcd_draw_utf8_string(82, 0, text);
    sokoban_stat(13, 'M', s_sokoban->moves);
    sokoban_stat(26, 'B', s_sokoban->best[s_sokoban->level]);
    if (s_sokoban->state == SOKOBAN_REVIEW)
        lcd_draw_utf8_string(82, 39, wegui.setting.language == zh_CN ? "完成" : "WIN");
    else sokoban_stat(39, 'U', s_sokoban->undo_count);
    lcd_draw_utf8_string(82, 52, s_sokoban->state == SOKOBAN_REVIEW ?
                         (wegui.setting.language == zh_CN ? "中键" : "OK:Menu") :
                         (wegui.setting.language == zh_CN ? "中撤销" : "OK:Undo"));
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
    case SOKOBAN_LEVEL_SELECT:
    case SOKOBAN_MENU_LEVEL_SELECT: {
        uint8_t completed = 0u;

        for (uint8_t i = 0u; i < APP_SOKOBAN_LEVELS; i++) if (s_sokoban->best[i]) completed++;
        snprintf(text, sizeof(text), chinese ? "关卡 %02u/20" : "Level %02u/20", (unsigned)(s_sokoban->level + 1u));
        sokoban_center(0, text);
        snprintf(text, sizeof(text), chinese ? "完成 %u/20" : "Solved %u/20", (unsigned)completed);
        sokoban_center(14, text);
        if (s_sokoban->record_error != ERR_OK) sokoban_center(28, chinese ? "记录不可用" : "Record unavailable");
        else if (!s_sokoban->best[s_sokoban->level]) sokoban_center(28, chinese ? "尚未完成" : "Not solved");
        else {
            snprintf(text, sizeof(text), chinese ? "最佳 %lu" : "Best %lu", (unsigned long)s_sokoban->best[s_sokoban->level]);
            sokoban_center(28, text);
        }
        if (s_sokoban->state == SOKOBAN_MENU_LEVEL_SELECT) {
            sokoban_center(40, chinese ? "上下选关" : "Up/Down: level");
            sokoban_center(52, chinese ? "<返回  开始>" : "<Back  Play>");
        } else {
            sokoban_center(40, chinese ? "方向键选关" : "Arrows: level");
            sokoban_center(52, chinese ? "中键开始 长按返回" : "OK:Play Hold:Back");
        }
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
        sokoban_choices(chinese ? "重开" : "Retry", s_sokoban->level + 1u < APP_SOKOBAN_LEVELS ?
                        (chinese ? "下关" : "Next") : (chinese ? "选关" : "Levels"), chinese ? "退出" : "Exit");
        break;
    default:
        sokoban_center(4, chinese ? "游戏菜单" : "Game menu");
        sokoban_center(22, chinese ? "长按返回游戏" : "Hold: back to game");
        sokoban_choices(chinese ? "重开" : "Retry", chinese ? "选关" : "Levels", chinese ? "退出" : "Exit");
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
    case SOKOBAN_PLAY:
        sokoban_undo();
        break;
    case SOKOBAN_LEVEL_SELECT:
        sokoban_start();
        break;
    case SOKOBAN_ACTIONS:
    case SOKOBAN_WIN:
        if (s_sokoban->focus == 2u) wegui_enter_menu(&m_game_sokoban);
        else if (!s_sokoban->focus) sokoban_start();
        else if (s_sokoban->state == SOKOBAN_WIN && s_sokoban->level + 1u < APP_SOKOBAN_LEVELS) {
            s_sokoban->level++;
            s_sokoban->progress_dirty = 1u;
            sokoban_start();
        } else s_sokoban->state = SOKOBAN_LEVEL_SELECT;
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

/* 长按消费中键，不会在松手时撤销或误确认；方向键每次按下只走一步。 */
void app_sokoban_ui_key(uint8_t key, Key_return_t event)
{
    if (event == key_return_none) return;
    if (!s_sokoban) {
        if (wegui.menu == &m_game_sokoban_levels) {
            if (key == 2u && event == start_short_press) wegui_mlist_Back_menu();
        } else if (key == 5u && event == start_long_press) wegui_enter_menu(&m_game_sokoban);
        return;
    }
    if (s_sokoban->state == SOKOBAN_MENU_LEVEL_SELECT) {
        sokoban_menu_level_key(key, event);
        return;
    }
    if (key == 5u && event == start_long_press) {
        s_sokoban->center_down = 0u;
        if (s_sokoban->state == SOKOBAN_PLAY) { s_sokoban->state = SOKOBAN_ACTIONS; s_sokoban->focus = 0u; }
        else if (s_sokoban->state == SOKOBAN_ACTIONS) s_sokoban->state = SOKOBAN_PLAY;
        else if (s_sokoban->state == SOKOBAN_WIN) s_sokoban->state = SOKOBAN_REVIEW;
        else if (s_sokoban->state == SOKOBAN_REVIEW) s_sokoban->state = SOKOBAN_WIN;
        else { wegui_enter_menu(&m_game_sokoban); return; }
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
        s_sokoban->state == SOKOBAN_REVIEW) return;
    if (s_sokoban->state == SOKOBAN_PLAY) {
        sokoban_move(key == 1u ? 0u : key == 2u ? 3u : key == 3u ? 2u : 1u);
    } else if (s_sokoban->state == SOKOBAN_LEVEL_SELECT) {
        sokoban_choose_level((key == 1u || key == 2u) ? -1 : 1);
    } else {
        if (key == 2u && s_sokoban->focus) s_sokoban->focus--;
        else if (key == 4u && s_sokoban->focus < 2u) s_sokoban->focus++;
    }
    if (s_sokoban) s_sokoban->dirty = 1u;
}
