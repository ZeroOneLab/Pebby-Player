/**
 * @file    app_ui_2048.c
 * @brief   四方向数字合并、继续挑战与独立本地 Top 5
 */
#include "app_ui_2048.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_ui_menu.h"
#include "app_ui.h"
#include "app_ui_screen.h"
#include "error_code.h"
#include "lcd_driver.h"
#include "lcd_wegui_driver.h"
#include "os_svc.h"
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"
#endif

#define LOG_TAG "app_2048"
#include "log_svc.h"

#define GAME_2048_SIDE          4u
#define GAME_2048_CELLS         (GAME_2048_SIDE * GAME_2048_SIDE)
#define GAME_2048_TOP_COUNT     5u
#define GAME_2048_RECORD_KEY    "game.2048.top5"
#define GAME_2048_RECORD_BYTES  32u
#define GAME_2048_SCORE_MAX     99999996u
#define GAME_2048_WIN_POWER     11u
#define GAME_2048_MAX_POWER     17u

enum { GAME_2048_PLAY, GAME_2048_PAUSED, GAME_2048_ACTIONS, GAME_2048_WIN,
       GAME_2048_RESULT, GAME_2048_SCORES, GAME_2048_CLEAR,
       GAME_2048_REVIEW, GAME_2048_WIN_REVIEW };

/* 格子存储二的指数，零表示空格；对局与榜单互斥借用共享游戏区。 */
typedef struct {
    uint32_t random;
    uint32_t score;
    uint32_t top[GAME_2048_TOP_COUNT];
    int record_error;
    int save_error;
    uint8_t cells[GAME_2048_CELLS];
    uint8_t state;
    uint8_t focus;
    uint8_t page;
    uint8_t center_down;
    uint8_t center_resume;
    uint8_t won;             /**< 达到 2048 后锁存，继续挑战不再重复提示 */
    uint8_t completed;       /**< 达到 131072 时结束本局 */
    uint8_t rank;
    uint8_t scores_dirty;
    uint8_t dirty;
} game_2048_ui_t;

typedef char game_2048_state_fits_budget[(sizeof(game_2048_ui_t) <= APP_UI_GAME_BYTES) ? 1 : -1];
static game_2048_ui_t *s_2048;

#if APP_STORAGE_PARAM_EN
static uint32_t game_2048_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static void game_2048_put_u32(uint8_t *data, uint32_t value)
{
    for (uint8_t i = 0u; i < 4u; i++) data[i] = (uint8_t)(value >> (i * 8u));
}

static uint32_t game_2048_crc(const uint8_t *data, uint32_t size)
{
    uint32_t crc = UINT32_MAX;

    while (size--) {
        crc ^= *data++;
        for (uint8_t bit = 0u; bit < 8u; bit++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

/* 固定长度、版本、小端分数和 CRC；验证失败不自动覆盖原记录。 */
static int game_2048_load(void)
{
    uint8_t data[GAME_2048_RECORD_BYTES] = {0};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    uint32_t previous = GAME_2048_SCORE_MAX;
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_get_blob(store, GAME_2048_RECORD_KEY, data, sizeof(data));
    if (rc == ERR_NOT_FOUND) return ERR_OK;
    if (rc != ERR_OK) return rc;
    if (memcmp(data, "204\x01", 4u) || game_2048_u32(data + 24u) ||
        game_2048_u32(data + 28u) != game_2048_crc(data, 28u)) return ERR_FS_CORRUPT;
    for (uint8_t i = 0u; i < GAME_2048_TOP_COUNT; i++) {
        uint32_t score = game_2048_u32(data + 4u + i * 4u);

        if (score > previous || score % 4u) return ERR_FS_CORRUPT;
        previous = score;
    }
    for (uint8_t i = 0u; i < GAME_2048_TOP_COUNT; i++)
        s_2048->top[i] = game_2048_u32(data + 4u + i * 4u);
    return ERR_OK;
}

static int game_2048_save(void)
{
    uint8_t data[GAME_2048_RECORD_BYTES] = {'2', '0', '4', 1u};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);

    if (!store) return ERR_NOT_READY;
    for (uint8_t i = 0u; i < GAME_2048_TOP_COUNT; i++)
        game_2048_put_u32(data + 4u + i * 4u, s_2048->top[i]);
    game_2048_put_u32(data + 28u, game_2048_crc(data, 28u));
    return nvs_svc_set_blob(store, GAME_2048_RECORD_KEY, data, sizeof(data));
}
#else
static int game_2048_load(void) { return ERR_NOT_SUPPORT; }
static int game_2048_save(void) { return ERR_NOT_SUPPORT; }
#endif

static uint32_t game_2048_random(void)
{
    s_2048->random ^= s_2048->random << 13;
    s_2048->random ^= s_2048->random >> 17;
    s_2048->random ^= s_2048->random << 5;
    return s_2048->random;
}

/* 仅有效移动后生成一格，九成概率为 2，一成概率为 4。 */
static void game_2048_spawn(void)
{
    uint8_t empty = 0u;
    uint8_t selected;

    for (uint8_t i = 0u; i < GAME_2048_CELLS; i++) if (!s_2048->cells[i]) empty++;
    if (!empty) return;
    selected = (uint8_t)(game_2048_random() % empty);
    for (uint8_t i = 0u; i < GAME_2048_CELLS; i++) {
        if (s_2048->cells[i]) continue;
        if (selected) { selected--; continue; }
        s_2048->cells[i] = game_2048_random() % 10u ? 1u : 2u;
        return;
    }
}

static uint8_t game_2048_can_move(void)
{
    for (uint8_t i = 0u; i < GAME_2048_CELLS; i++) {
        uint8_t value = s_2048->cells[i];

        if (!value) return 1u;
        if (i % GAME_2048_SIDE + 1u < GAME_2048_SIDE && s_2048->cells[i + 1u] == value) return 1u;
        if (i + GAME_2048_SIDE < GAME_2048_CELLS && s_2048->cells[i + GAME_2048_SIDE] == value) return 1u;
    }
    return 0u;
}

/* 结算后停在终局；终局与菜单都拦截重复提交，查看画面不重写成绩。 */
static void game_2048_finish(void)
{
    if (s_2048->state == GAME_2048_RESULT || s_2048->state == GAME_2048_REVIEW) return;
    s_2048->state = GAME_2048_REVIEW;
    s_2048->focus = 0u;
    s_2048->center_down = 0u;
    s_2048->rank = 0u;
    s_2048->dirty = 1u;
    for (uint8_t i = 0u; i < GAME_2048_TOP_COUNT; i++) {
        if (s_2048->score <= s_2048->top[i]) continue;
        for (uint8_t j = GAME_2048_TOP_COUNT - 1u; j > i; j--) s_2048->top[j] = s_2048->top[j - 1u];
        s_2048->top[i] = s_2048->score;
        s_2048->rank = (uint8_t)(i + 1u);
        s_2048->scores_dirty = 1u;
        break;
    }
    if (s_2048->scores_dirty) {
        s_2048->save_error = s_2048->record_error == ERR_OK ? game_2048_save() : s_2048->record_error;
        if (s_2048->save_error == ERR_OK) s_2048->scores_dirty = 0u;
        else LOG_W("score not saved: %d", s_2048->save_error);
    }
    wegui_wait_key_release();
}

static void game_2048_restart(void)
{
    memset(s_2048->cells, 0, sizeof(s_2048->cells));
    s_2048->score = 0u;
    s_2048->won = 0u;
    s_2048->completed = 0u;
    s_2048->rank = 0u;
    s_2048->center_down = 0u;
    s_2048->focus = 0u;
    s_2048->state = GAME_2048_PLAY;
    s_2048->dirty = 1u;
    game_2048_spawn();
    game_2048_spawn();
}

/* 从移动方向的近端依次取行/列，输出格每次最多合并一次。 */
static uint8_t game_2048_index(uint8_t direction, uint8_t line, uint8_t offset)
{
    switch (direction) {
    case 0u: return (uint8_t)(offset * GAME_2048_SIDE + line);
    case 1u: return (uint8_t)(line * GAME_2048_SIDE + GAME_2048_SIDE - 1u - offset);
    case 2u: return (uint8_t)((GAME_2048_SIDE - 1u - offset) * GAME_2048_SIDE + line);
    default: return (uint8_t)(line * GAME_2048_SIDE + offset);
    }
}

static void game_2048_move(uint8_t direction)
{
    uint8_t changed = 0u;
    uint8_t reached = 0u;

    for (uint8_t line = 0u; line < GAME_2048_SIDE; line++) {
        uint8_t compact[GAME_2048_SIDE] = {0};
        uint8_t result[GAME_2048_SIDE] = {0};
        uint8_t count = 0u;
        uint8_t out = 0u;

        for (uint8_t i = 0u; i < GAME_2048_SIDE; i++) {
            uint8_t value = s_2048->cells[game_2048_index(direction, line, i)];

            if (value) compact[count++] = value;
        }
        for (uint8_t i = 0u; i < count; i++) {
            uint8_t value = compact[i];

            if (i + 1u < count && value == compact[i + 1u] && value < GAME_2048_MAX_POWER) {
                uint32_t points = 1u << ++value;

                i++;
                s_2048->score = s_2048->score > GAME_2048_SCORE_MAX - points ?
                                GAME_2048_SCORE_MAX : s_2048->score + points;
                if (value >= GAME_2048_WIN_POWER) reached = 1u;
                if (value == GAME_2048_MAX_POWER) s_2048->completed = 1u;
            }
            result[out++] = value;
        }
        for (uint8_t i = 0u; i < GAME_2048_SIDE; i++) {
            uint8_t index = game_2048_index(direction, line, i);

            if (s_2048->cells[index] != result[i]) changed = 1u;
            s_2048->cells[index] = result[i];
        }
    }
    if (!changed) {
        if (!game_2048_can_move()) game_2048_finish();
        return;
    }
    game_2048_spawn();
    s_2048->dirty = 1u;
    if (s_2048->completed) game_2048_finish();
    else if (reached && !s_2048->won) {
        s_2048->won = 1u;
        s_2048->state = GAME_2048_WIN_REVIEW;
        s_2048->focus = 0u;
        s_2048->center_down = 0u;
        wegui_wait_key_release();
    } else if (!game_2048_can_move()) game_2048_finish();
}

static uint8_t game_2048_open(void)
{
    s_2048 = app_ui_game_acquire(sizeof(*s_2048));
    if (!s_2048) { LOG_W("game workspace unavailable"); return 0u; }
    memset(s_2048, 0, sizeof(*s_2048));
    s_2048->random = os_svc_get_tick_ms() ^ 0x9E3779B9u;
    if (!s_2048->random) s_2048->random = 1u;
    s_2048->record_error = game_2048_load();
    if (s_2048->record_error != ERR_OK) LOG_W("scores unavailable: %d", s_2048->record_error);
    s_2048->dirty = 1u;
    return 1u;
}

/* 新局放置两格，不改变后台音频状态。 */
void app_2048_ui_begin(void)
{
    if (game_2048_open()) game_2048_restart();
}

/* 榜单三项一页，默认聚焦返回。 */
void app_2048_ui_scores_begin(void)
{
    if (!game_2048_open()) return;
    s_2048->state = GAME_2048_SCORES;
    s_2048->focus = 1u;
}

/* 归还游戏区，不保存中途成绩。 */
void app_2048_ui_quit(void)
{
    app_ui_game_release(s_2048);
    s_2048 = NULL;
    lcd_clear_gram();
}

/* 系统遮挡后保持暂停，由用户短按中键恢复。 */
void app_2048_ui_loop(void)
{
    if (!s_2048) return;
    if (app_ui_screen_is_obscured() || (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_2048->center_down = 0u;
        if (s_2048->state == GAME_2048_PLAY) {
            s_2048->state = GAME_2048_PAUSED;
            s_2048->dirty = 1u;
        }
    }
}

/* 删除成功后同步内存榜单，不触及其他游戏成绩。 */
int app_2048_ui_reset_scores(void)
{
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_del(store, GAME_2048_RECORD_KEY);
    if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
#endif
    if (s_2048) {
        memset(s_2048->top, 0, sizeof(s_2048->top));
        s_2048->record_error = ERR_OK;
        s_2048->save_error = ERR_OK;
        s_2048->scores_dirty = 0u;
        s_2048->dirty = 1u;
    }
    return ERR_OK;
}

static void game_2048_center(int16_t y, char *text)
{
    lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - lcd_get_utf8_string_xlen(text)) / 2), y, text);
}

static void game_2048_choices(int16_t y, char *left, char *right)
{
    for (uint8_t i = 0u; i < 2u; i++) {
        int16_t x = i ? 66 : 2;
        char *text = i ? right : left;

        lcd_draw_box(x, y, (int16_t)(x + 59), (int16_t)(y + 17));
        if (s_2048->focus == i) {
            lcd_fill_box(x, y, (int16_t)(x + 59), (int16_t)(y + 17));
            lcd_set_driver_mode(write_0);
        }
        lcd_draw_utf8_string((int16_t)(i * 64u + (64 - lcd_get_utf8_string_xlen(text)) / 2), (int16_t)(y + 3), text);
        lcd_set_driver_mode(write_1);
    }
}

/* 一至三位放大显示；四五位使用五列字形，六位使用四列字形。 */
static void game_2048_number(int16_t x, int16_t y, uint8_t power)
{
    static const uint8_t digits[10][5] = {
        {7,5,5,5,7}, {2,6,2,2,7}, {7,1,7,4,7}, {7,1,7,1,7}, {5,5,7,1,1},
        {7,4,7,1,7}, {7,4,7,5,7}, {7,1,1,1,1}, {7,5,7,5,7}, {7,5,7,1,7}
    };
    static const uint8_t wide_digits[10][7] = {
        {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}
    };
    static const uint8_t narrow_digits[10][7] = {
        {6,9,9,9,9,9,6}, {2,6,2,2,2,2,7}, {6,9,1,2,4,8,15},
        {14,1,1,6,1,1,14}, {2,6,10,10,15,2,2}, {15,8,8,14,1,1,14},
        {6,8,8,14,9,9,6}, {15,1,1,2,4,4,4}, {6,9,9,6,9,9,6},
        {6,9,9,7,1,1,6}
    };
    char text[8];
    uint8_t length, columns, rows, scale_x, scale_y;

    snprintf(text, sizeof(text), "%lu", (unsigned long)(1u << power));
    length = (uint8_t)strlen(text);
    columns = length <= 3u ? 3u : length <= 5u ? 5u : 4u;
    rows = length <= 3u ? 5u : 7u;
    scale_x = length <= 3u ? 2u : 1u;
    scale_y = length <= 3u ? 2u : 1u;
    x = (int16_t)(x + (32u - (length * (columns + 1u) - 1u) * scale_x) / 2u);
    y = (int16_t)(y + (13u - rows * scale_y) / 2u + 1u);
    for (uint8_t i = 0u; i < length; i++)
        for (uint8_t row = 0u; row < rows; row++)
            for (uint8_t col = 0u; col < columns; col++) {
                uint8_t digit = (uint8_t)(text[i] - '0');
                uint8_t bits = length <= 3u ? digits[digit][row] :
                               length <= 5u ? wide_digits[digit][row] : narrow_digits[digit][row];

                if (bits & (1u << (columns - 1u - col))) {
                    int16_t left = (int16_t)(x + (i * (columns + 1u) + col) * scale_x);
                    int16_t top = (int16_t)(y + row * scale_y);

                    lcd_fill_box(left, top, (int16_t)(left + scale_x - 1u), (int16_t)(top + scale_y - 1u));
                }
            }
}

static void game_2048_board(void)
{
    char text[16];

    snprintf(text, sizeof(text), "S:%lu", (unsigned long)s_2048->score);
    lcd_draw_utf8_string(0, 0, text);
    if (s_2048->state == GAME_2048_REVIEW)
        snprintf(text, sizeof(text), "%s", wegui.setting.language == zh_CN ? "结束 中键" : "END OK");
    else if (s_2048->state == GAME_2048_WIN_REVIEW)
        snprintf(text, sizeof(text), "%s", wegui.setting.language == zh_CN ? "完成 中键" : "2048 OK");
    else snprintf(text, sizeof(text), "HI:%lu", (unsigned long)s_2048->top[0]);
    lcd_draw_utf8_string((int16_t)(SCREEN_WIDTH - lcd_get_utf8_string_xlen(text)), 0, text);
    for (uint8_t i = 0u; i < GAME_2048_CELLS; i++) {
        int16_t x = (int16_t)(i % GAME_2048_SIDE * 32u);
        int16_t y = (int16_t)(12u + i / GAME_2048_SIDE * 13u);
        uint8_t power = s_2048->cells[i];

        lcd_draw_box(x, y, (int16_t)(x + 31), (int16_t)(y + 12));
        if (power) game_2048_number(x, y, power);
    }
}

/* 棋盘使用矩形格，数字点阵独立于中文字库，页面保持横屏。 */
uint8_t app_2048_ui_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[32];

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;
    if (s_2048 && !s_2048->dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (!s_2048) {
        game_2048_center(20, chinese ? "内存不足" : "Not enough memory");
        game_2048_center(40, chinese ? "长按中键返回" : "Hold center: back");
        return 1u;
    }
    s_2048->dirty = 0u;
    switch (s_2048->state) {
    case GAME_2048_PLAY:
    case GAME_2048_REVIEW:
    case GAME_2048_WIN_REVIEW:
        game_2048_board();
        break;
    case GAME_2048_PAUSED:
        game_2048_board();
        lcd_set_driver_mode(write_0);
        lcd_fill_box(2, 22, 125, 51);
        lcd_set_driver_mode(write_1);
        lcd_draw_box(2, 22, 125, 51);
        game_2048_center(25, chinese ? "已暂停" : "Paused");
        game_2048_center(38, chinese ? "短按继续 长按选择" : "OK:Go Hold:Menu");
        break;
    case GAME_2048_ACTIONS:
        game_2048_center(6, chinese ? "游戏暂停" : "Game paused");
        game_2048_choices(25, chinese ? "重开" : "Restart", chinese ? "退出" : "Exit");
        game_2048_center(50, chinese ? "中键确认/长按返回" : "OK / hold: back");
        break;
    case GAME_2048_WIN:
        game_2048_center(0, chinese ? "达到2048! 长按返回" : "2048 / Hold:Back");
        snprintf(text, sizeof(text), chinese ? "得分 %lu" : "Score: %lu", (unsigned long)s_2048->score);
        game_2048_center(16, text);
        game_2048_center(30, chinese ? "继续挑战?" : "Keep playing?");
        game_2048_choices(45, chinese ? "继续" : "Go on", chinese ? "结束" : "Finish");
        break;
    case GAME_2048_RESULT:
        game_2048_center(0, s_2048->completed ? (chinese ? "完成 长按返回" : "Win / Hold:Back") :
                         (chinese ? "结束 长按返回" : "End / Hold:Back"));
        snprintf(text, sizeof(text), chinese ? "得分 %lu" : "Score: %lu", (unsigned long)s_2048->score);
        game_2048_center(14, text);
        if (s_2048->record_error != ERR_OK || s_2048->save_error != ERR_OK)
            game_2048_center(28, chinese ? "成绩未保存" : "Score not saved");
        else {
            snprintf(text, sizeof(text), "Top 5: #%u", (unsigned)s_2048->rank);
            if (!s_2048->rank) strcpy(text, "Top 5: --");
            game_2048_center(28, text);
        }
        game_2048_choices(45, chinese ? "重开" : "Restart", chinese ? "退出" : "Exit");
        break;
    case GAME_2048_SCORES:
        snprintf(text, sizeof(text), chinese ? "排行榜 %u/2" : "Top 5 %u/2", (unsigned)(s_2048->page + 1u));
        game_2048_center(0, text);
        if (s_2048->record_error != ERR_OK) game_2048_center(24, chinese ? "记录不可用" : "Scores unavailable");
        else for (uint8_t row = 0u; row < 3u; row++) {
            uint8_t index = (uint8_t)(s_2048->page * 3u + row);

            if (index >= GAME_2048_TOP_COUNT) break;
            if (s_2048->top[index]) snprintf(text, sizeof(text), "%u. %lu", (unsigned)(index + 1u), (unsigned long)s_2048->top[index]);
            else snprintf(text, sizeof(text), "%u. ----", (unsigned)(index + 1u));
            game_2048_center((int16_t)(15u + row * 12u), text);
        }
        if (!s_2048->focus) { lcd_fill_box(0, 52, 49, 63); lcd_set_driver_mode(write_0); }
        lcd_draw_utf8_string(6, 52, chinese ? "清空" : "Clear");
        lcd_set_driver_mode(write_1);
        if (s_2048->focus) { lcd_fill_box(78, 52, 127, 63); lcd_set_driver_mode(write_0); }
        lcd_draw_utf8_string(86, 52, chinese ? "返回" : "Back");
        lcd_set_driver_mode(write_1);
        break;
    default:
        game_2048_center(6, chinese ? "清空排行榜?" : "Clear scores?");
        game_2048_choices(25, chinese ? "取消" : "Cancel", chinese ? "清空" : "Clear");
        game_2048_center(50, s_2048->save_error != ERR_OK ?
                         (chinese ? "清空失败" : "Clear failed") : (chinese ? "中键确认" : "Center: confirm"));
        break;
    }
    return 1u;
}

static void game_2048_confirm(void)
{
    switch (s_2048->state) {
    case GAME_2048_REVIEW:
        s_2048->state = GAME_2048_RESULT;
        break;
    case GAME_2048_WIN_REVIEW:
        s_2048->state = GAME_2048_WIN;
        break;
    case GAME_2048_ACTIONS:
    case GAME_2048_RESULT:
        if (s_2048->focus) wegui_enter_menu(&m_game_2048);
        else game_2048_restart();
        break;
    case GAME_2048_WIN:
        if (s_2048->focus || !game_2048_can_move()) game_2048_finish();
        else s_2048->state = GAME_2048_PLAY;
        break;
    case GAME_2048_SCORES:
        if (s_2048->focus) wegui_enter_menu(&m_game_2048);
        else { s_2048->state = GAME_2048_CLEAR; s_2048->focus = 0u; s_2048->save_error = ERR_OK; }
        break;
    case GAME_2048_CLEAR:
        if (!s_2048->focus) { s_2048->state = GAME_2048_SCORES; s_2048->focus = 1u; }
        else {
            s_2048->save_error = app_2048_ui_reset_scores();
            if (s_2048->save_error == ERR_OK) { s_2048->state = GAME_2048_SCORES; s_2048->page = 0u; s_2048->focus = 1u; }
            else LOG_W("clear scores failed: %d", s_2048->save_error);
        }
        break;
    default:
        break;
    }
    if (s_2048) s_2048->dirty = 1u;
    wegui_wait_key_release();
}

/* 中键按下冻结、松开切换暂停；长按只打开菜单，不触发短按确认。 */
void app_2048_ui_key(uint8_t key, Key_return_t event)
{
    uint8_t state;

    if (event == key_return_none) return;
    if (!s_2048) {
        if (key == 5u && event == start_long_press) wegui_enter_menu(&m_game_2048);
        return;
    }
    state = s_2048->state;
    if (key == 5u && event == start_long_press) {
        s_2048->center_down = 0u;
        if (state == GAME_2048_ACTIONS) s_2048->state = GAME_2048_PAUSED;
        else if (state == GAME_2048_RESULT) s_2048->state = GAME_2048_REVIEW;
        else if (state == GAME_2048_REVIEW) s_2048->state = GAME_2048_RESULT;
        else if (state == GAME_2048_WIN) s_2048->state = GAME_2048_WIN_REVIEW;
        else if (state == GAME_2048_WIN_REVIEW) s_2048->state = GAME_2048_WIN;
        else if (state == GAME_2048_CLEAR) { s_2048->state = GAME_2048_SCORES; s_2048->focus = 1u; }
        else if (state == GAME_2048_SCORES) { wegui_enter_menu(&m_game_2048); return; }
        else { s_2048->state = GAME_2048_ACTIONS; s_2048->focus = 0u; }
        s_2048->dirty = 1u;
        wegui_wait_key_release();
        return;
    }
    if (key == 5u) {
        if (event == start_short_press) {
            s_2048->center_down = 1u;
            if (state == GAME_2048_PLAY || state == GAME_2048_PAUSED) {
                s_2048->center_resume = state == GAME_2048_PAUSED;
                s_2048->state = GAME_2048_PAUSED;
                s_2048->dirty = 1u;
            }
        } else if (event == end_short_press && s_2048->center_down) {
            s_2048->center_down = 0u;
            if (state == GAME_2048_PAUSED) {
                if (s_2048->center_resume) s_2048->state = GAME_2048_PLAY;
                s_2048->dirty = 1u;
            } else game_2048_confirm();
        } else s_2048->center_down = 0u;
        return;
    }
    if (event != start_short_press || key < 1u || key > 4u || s_2048->center_down ||
        state == GAME_2048_REVIEW || state == GAME_2048_WIN_REVIEW) return;
    if (state == GAME_2048_PLAY) game_2048_move(key == 1u ? 0u : key == 2u ? 3u : key == 3u ? 2u : 1u);
    else {
        if (key == 2u) s_2048->focus = 0u;
        else if (key == 4u) s_2048->focus = 1u;
        else if (state == GAME_2048_SCORES && (key == 1u || key == 3u)) s_2048->page ^= 1u;
        s_2048->dirty = 1u;
    }
}
