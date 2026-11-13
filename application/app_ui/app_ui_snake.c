/**
 * @file    app_ui_snake.c
 * @brief   经典贪吃蛇、暂停选择层与本地 Top 5
 */
#include "app_ui_snake.h"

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

#include <stdio.h>
#include <string.h>

#define LOG_TAG "app_snake"
#include "log_svc.h"

#define SNAKE_COLS          30u
#define SNAKE_ROWS          12u
#define SNAKE_CELLS         (SNAKE_COLS * SNAKE_ROWS)
#define SNAKE_START_LENGTH  3u
#define SNAKE_POINTS        10u
#define SNAKE_MAX_SCORE     ((SNAKE_CELLS - SNAKE_START_LENGTH) * SNAKE_POINTS)
#define SNAKE_TOP_COUNT     5u
#define SNAKE_RECORD_BYTES  20u
#define SNAKE_RECORD_KEY    "game.snake.top5"
#define SNAKE_START_MS      240u
#define SNAKE_MIN_MS        70u

enum {
    SNAKE_COUNTDOWN = 0,
    SNAKE_RUNNING,
    SNAKE_PAUSED,
    SNAKE_ACTIONS,
    SNAKE_RESULT,
    SNAKE_SCORES,
    SNAKE_CLEAR,
    SNAKE_REVIEW
};

/* 每个格子用两位指向下一节，尾到头可遍历；占用位图用于碰撞和生成食物。 */
typedef struct {
    uint32_t last_step_ms;
    uint32_t countdown_ms;
    uint32_t random;
    int record_error;
    int save_error;
    uint16_t head;
    uint16_t tail;
    uint16_t length;
    uint16_t food;
    uint16_t score;
    uint16_t top[SNAKE_TOP_COUNT];
    uint8_t links[(SNAKE_CELLS + 3u) / 4u];
    uint8_t occupied[(SNAKE_CELLS + 7u) / 8u];
    uint8_t turns[2];
    uint8_t turn_count;
    uint8_t direction; /* 0 上、1 右、2 下、3 左；异或 2 为反方向。 */
    uint8_t state;
    uint8_t focus;
    uint8_t page;
    uint8_t dirty;
    uint8_t center_down;
    uint8_t center_resume;
    uint8_t countdown_seconds;
    uint8_t countdown_shown;
    uint8_t rank;
    uint8_t new_record;
    uint8_t won;
    uint8_t scores_dirty;
} snake_ui_t;

typedef char snake_state_fits_budget[(sizeof(snake_ui_t) <= APP_UI_GAME_BYTES) ? 1 : -1];
static snake_ui_t *s_snake;

#if APP_STORAGE_PARAM_EN
static uint32_t snake_crc(const uint8_t *data, uint32_t size)
{
    uint32_t crc = UINT32_MAX;

    while (size--) {
        crc ^= *data++;
        for (uint8_t bit = 0u; bit < 8u; bit++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

/* 固定版本、小端整数和 CRC；读取失败不覆盖原记录，需显式清空后重建。 */
static int snake_load_scores(void)
{
    uint8_t data[SNAKE_RECORD_BYTES] = {0};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    uint32_t crc;
    uint16_t previous = SNAKE_MAX_SCORE;
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_get_blob(store, SNAKE_RECORD_KEY, data, sizeof(data));
    if (rc == ERR_NOT_FOUND) return ERR_OK;
    if (rc != ERR_OK) return rc;
    crc = (uint32_t)data[16] | ((uint32_t)data[17] << 8) |
          ((uint32_t)data[18] << 16) | ((uint32_t)data[19] << 24);
    if (memcmp(data, "SNK\x01", 4u) || data[14] || data[15] ||
        crc != snake_crc(data, 16u)) return ERR_FS_CORRUPT;
    for (uint8_t i = 0u; i < SNAKE_TOP_COUNT; i++) {
        uint16_t score = (uint16_t)((uint16_t)data[4u + i * 2u] |
                                   ((uint16_t)data[5u + i * 2u] << 8));
        if (score > previous || score % SNAKE_POINTS) return ERR_FS_CORRUPT;
        previous = score;
    }
    for (uint8_t i = 0u; i < SNAKE_TOP_COUNT; i++)
        s_snake->top[i] = (uint16_t)((uint16_t)data[4u + i * 2u] |
                                    ((uint16_t)data[5u + i * 2u] << 8));
    return ERR_OK;
}

static int snake_save_scores(void)
{
    uint8_t data[SNAKE_RECORD_BYTES] = {'S', 'N', 'K', 1u};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    uint32_t crc;

    if (!store) return ERR_NOT_READY;
    for (uint8_t i = 0u; i < SNAKE_TOP_COUNT; i++) {
        data[4u + i * 2u] = (uint8_t)s_snake->top[i];
        data[5u + i * 2u] = (uint8_t)(s_snake->top[i] >> 8);
    }
    crc = snake_crc(data, 16u);
    for (uint8_t i = 0u; i < 4u; i++) data[16u + i] = (uint8_t)(crc >> (i * 8u));
    return nvs_svc_set_blob(store, SNAKE_RECORD_KEY, data, sizeof(data));
}
#else
static int snake_load_scores(void) { return ERR_NOT_SUPPORT; }
static int snake_save_scores(void) { return ERR_NOT_SUPPORT; }
#endif

static uint8_t snake_occupied(uint16_t cell)
{
    return (uint8_t)((s_snake->occupied[cell / 8u] >> (cell % 8u)) & 1u);
}

static void snake_mark(uint16_t cell, uint8_t occupied)
{
    uint8_t mask = (uint8_t)(1u << (cell % 8u));

    if (occupied) s_snake->occupied[cell / 8u] |= mask;
    else s_snake->occupied[cell / 8u] &= (uint8_t)~mask;
}

static uint8_t snake_link(uint16_t cell)
{
    return (uint8_t)((s_snake->links[cell / 4u] >> ((cell % 4u) * 2u)) & 3u);
}

static void snake_set_link(uint16_t cell, uint8_t direction)
{
    uint8_t shift = (uint8_t)((cell % 4u) * 2u);
    uint8_t *link = &s_snake->links[cell / 4u];

    *link = (uint8_t)((*link & (uint8_t)~(3u << shift)) | (direction << shift));
}

/* 越界返回棋盘大小，不允许行首尾相连。 */
static uint16_t snake_neighbor(uint16_t cell, uint8_t direction)
{
    switch (direction) {
    case 0u: return cell >= SNAKE_COLS ? (uint16_t)(cell - SNAKE_COLS) : SNAKE_CELLS;
    case 1u: return cell % SNAKE_COLS + 1u < SNAKE_COLS ? (uint16_t)(cell + 1u) : SNAKE_CELLS;
    case 2u: return cell + SNAKE_COLS < SNAKE_CELLS ? (uint16_t)(cell + SNAKE_COLS) : SNAKE_CELLS;
    case 3u: return cell % SNAKE_COLS ? (uint16_t)(cell - 1u) : SNAKE_CELLS;
    default: return SNAKE_CELLS;
    }
}

static void snake_food(void)
{
    uint32_t empty = SNAKE_CELLS - s_snake->length;
    uint32_t selected;

    if (!empty) { s_snake->food = SNAKE_CELLS; return; }
    s_snake->random ^= s_snake->random << 13;
    s_snake->random ^= s_snake->random >> 17;
    s_snake->random ^= s_snake->random << 5;
    selected = s_snake->random % empty;
    for (uint16_t cell = 0u; cell < SNAKE_CELLS; cell++) {
        if (snake_occupied(cell)) continue;
        if (!selected) { s_snake->food = cell; return; }
        selected--;
    }
}

static void snake_countdown(uint8_t seconds)
{
    s_snake->state = SNAKE_COUNTDOWN;
    s_snake->countdown_ms = os_svc_get_tick_ms();
    s_snake->countdown_seconds = seconds;
    s_snake->countdown_shown = seconds;
    s_snake->turn_count = 0u;
    s_snake->center_down = 0u;
    s_snake->dirty = 1u;
}

static void snake_restart(void)
{
    memset(s_snake->links, 0, sizeof(s_snake->links));
    memset(s_snake->occupied, 0, sizeof(s_snake->occupied));
    s_snake->tail = (uint16_t)(SNAKE_COLS * (SNAKE_ROWS / 2u) + SNAKE_COLS / 2u - 2u);
    s_snake->head = (uint16_t)(s_snake->tail + SNAKE_START_LENGTH - 1u);
    s_snake->length = SNAKE_START_LENGTH;
    s_snake->score = 0u;
    s_snake->direction = 1u;
    s_snake->rank = 0u;
    s_snake->won = 0u;
    s_snake->new_record = 0u;
    s_snake->focus = 0u;
    for (uint16_t cell = s_snake->tail; cell <= s_snake->head; cell++) {
        snake_mark(cell, 1u);
        snake_set_link(cell, 1u);
    }
    snake_food();
    snake_countdown(3u);
}

/* 状态先进入结算，保证同一局最多提交一次；允许结算写 Flash 暂时影响音频。 */
static void snake_finish(uint8_t won)
{
    if (s_snake->state != SNAKE_RUNNING) return;
    s_snake->state = SNAKE_REVIEW;
    s_snake->won = won;
    s_snake->focus = 0u;
    s_snake->center_down = 0u;
    s_snake->dirty = 1u;
    s_snake->new_record = s_snake->score > s_snake->top[0];
    for (uint8_t i = 0u; i < SNAKE_TOP_COUNT; i++) {
        if (s_snake->score <= s_snake->top[i]) continue;
        for (uint8_t j = SNAKE_TOP_COUNT - 1u; j > i; j--)
            s_snake->top[j] = s_snake->top[j - 1u];
        s_snake->top[i] = s_snake->score;
        s_snake->rank = (uint8_t)(i + 1u);
        s_snake->scores_dirty = 1u;
        break;
    }
    if (s_snake->scores_dirty) {
        s_snake->save_error = s_snake->record_error == ERR_OK ?
                               snake_save_scores() : s_snake->record_error;
        if (s_snake->save_error == ERR_OK) s_snake->scores_dirty = 0u;
        else LOG_W("save score failed: %d", s_snake->save_error);
    }
    wegui_wait_key_release();
}

static void snake_step(void)
{
    uint16_t next, tail;
    uint8_t grows;

    if (s_snake->turn_count) {
        s_snake->direction = s_snake->turns[0];
        s_snake->turns[0] = s_snake->turns[1];
        s_snake->turn_count--;
    }
    next = snake_neighbor(s_snake->head, s_snake->direction);
    grows = next == s_snake->food;
    if (next >= SNAKE_CELLS ||
        (snake_occupied(next) && (grows || next != s_snake->tail))) {
        snake_finish(0u);
        return;
    }
    if (!grows) {
        tail = snake_neighbor(s_snake->tail, snake_link(s_snake->tail));
        snake_mark(s_snake->tail, 0u);
        s_snake->tail = tail;
    }
    snake_set_link(s_snake->head, s_snake->direction);
    snake_mark(next, 1u);
    s_snake->head = next;
    s_snake->dirty = 1u;
    if (grows) {
        s_snake->length++;
        s_snake->score = (uint16_t)(s_snake->score + SNAKE_POINTS);
        if (s_snake->length == SNAKE_CELLS) { snake_finish(1u); return; }
        snake_food();
    }
}

static uint8_t snake_open(void)
{
    s_snake = app_ui_game_acquire(sizeof(*s_snake));
    if (!s_snake) { LOG_W("game workspace unavailable"); return 0u; }
    memset(s_snake, 0, sizeof(*s_snake));
    s_snake->random = os_svc_get_tick_ms() ^ 0x6D2B79F5u;
    if (!s_snake->random) s_snake->random = 1u;
    s_snake->record_error = snake_load_scores();
    if (s_snake->record_error != ERR_OK)
        LOG_W("scores unavailable: %d", s_snake->record_error);
    s_snake->dirty = 1u;
    return 1u;
}

/* 进入即开始新对局，不接管正在播放的音乐。 */
void app_snake_ui_begin(void)
{
    if (snake_open()) snake_restart();
}

/* 榜单一次只显示三项，上下翻页，默认聚焦返回。 */
void app_snake_ui_scores_begin(void)
{
    if (!snake_open()) return;
    s_snake->state = SNAKE_SCORES;
    s_snake->focus = 1u;
}

/* 归还游戏区，不保存中途成绩。 */
void app_snake_ui_quit(void)
{
    app_ui_game_release(s_snake);
    s_snake = NULL;
    lcd_clear_gram();
}

/* 弹窗和屏幕遮挡后保持暂停；时钟回绕用无符号差值处理。 */
void app_snake_ui_loop(void)
{
    uint32_t now, elapsed, interval, reduction;

    if (!s_snake) return;
    if (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_snake->center_down = 0u;
        if (s_snake->state == SNAKE_RUNNING || s_snake->state == SNAKE_COUNTDOWN) {
            s_snake->state = SNAKE_PAUSED;
            s_snake->turn_count = 0u;
            s_snake->dirty = 1u;
        }
        return;
    }
    now = os_svc_get_tick_ms();
    if (s_snake->state == SNAKE_COUNTDOWN) {
        elapsed = (uint32_t)(now - s_snake->countdown_ms) / 1000u;
        if (elapsed >= s_snake->countdown_seconds) {
            s_snake->state = SNAKE_RUNNING;
            s_snake->last_step_ms = now;
            s_snake->dirty = 1u;
        } else if (s_snake->countdown_shown != s_snake->countdown_seconds - elapsed) {
            s_snake->countdown_shown = (uint8_t)(s_snake->countdown_seconds - elapsed);
            s_snake->dirty = 1u;
        }
    } else if (s_snake->state == SNAKE_RUNNING) {
        reduction = (s_snake->score / (SNAKE_POINTS * 5u)) * 10u;
        interval = reduction < SNAKE_START_MS - SNAKE_MIN_MS ?
                   SNAKE_START_MS - reduction : SNAKE_MIN_MS;
        if ((uint32_t)(now - s_snake->last_step_ms) >= interval) {
            /* 阻塞后只推进一格，不突发补步导致瞬间死亡。 */
            s_snake->last_step_ms = now;
            snake_step();
        }
    }
}

/* 清空只删除成绩键，失败时保留已有内存榜单。 */
int app_snake_ui_reset_scores(void)
{
    int rc = ERR_OK;
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_del(store, SNAKE_RECORD_KEY);
    if (rc == ERR_NOT_FOUND) rc = ERR_OK;
#endif
    if (rc == ERR_OK && s_snake) {
        memset(s_snake->top, 0, sizeof(s_snake->top));
        s_snake->record_error = ERR_OK;
        s_snake->save_error = ERR_OK;
        s_snake->scores_dirty = 0u;
    }
    return rc;
}

static void snake_center_text(int16_t y, char *text)
{
    lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - lcd_get_utf8_string_xlen(text)) / 2), y, text);
}

static void snake_choices(int16_t y, char *left, char *right)
{
    lcd_set_driver_mode(write_1);
    lcd_draw_box(2, y, 61, (int16_t)(y + 17));
    lcd_draw_box(66, y, 125, (int16_t)(y + 17));
    for (uint8_t i = 0u; i < 2u; i++) {
        char *text = i ? right : left;
        if (s_snake->focus == i) {
            lcd_fill_box(i ? 66 : 2, y, i ? 125 : 61, (int16_t)(y + 17));
            lcd_set_driver_mode(write_0);
        }
        lcd_draw_utf8_string((int16_t)(i * 64u + (64 - lcd_get_utf8_string_xlen(text)) / 2),
                             (int16_t)(y + 3), text);
        lcd_set_driver_mode(write_1);
    }
}

static void snake_draw_board(void)
{
    uint16_t cell = s_snake->tail;
    char text[12];

    snprintf(text, sizeof(text), "S:%u", (unsigned)s_snake->score);
    lcd_draw_utf8_string(0, 0, text);
    if (s_snake->state == SNAKE_REVIEW)
        lcd_draw_utf8_string(68, 0, wegui.setting.language == zh_CN ?
                             (s_snake->won ? "完成 中键" : "结束 中键") :
                             (s_snake->won ? "WIN OK" : "END OK"));
    else {
        snprintf(text, sizeof(text), "HI:%u", (unsigned)s_snake->top[0]);
        lcd_draw_utf8_string(68, 0, text);
    }
    lcd_draw_box(3, 13, 124, 62);
    for (uint16_t i = 0u; i < s_snake->length; i++) {
        int16_t x = (int16_t)(4u + cell % SNAKE_COLS * 4u);
        int16_t y = (int16_t)(14u + cell / SNAKE_COLS * 4u);
        lcd_fill_box(x, y, (int16_t)(x + 2), (int16_t)(y + 2));
        if (cell == s_snake->head) {
            int16_t eye_x = (int16_t)(x + (s_snake->direction == 3u ? 1 : 2));
            int16_t eye_y = (int16_t)(y + (s_snake->direction == 2u ? 2 : 1));
            lcd_fill_box(x, y, (int16_t)(x + 3), (int16_t)(y + 3));
            lcd_set_driver_mode(write_0);
            lcd_fill_box(eye_x, eye_y, eye_x, eye_y);
            lcd_set_driver_mode(write_1);
        }
        if (i + 1u < s_snake->length) cell = snake_neighbor(cell, snake_link(cell));
    }
    if (s_snake->food < SNAKE_CELLS) {
        int16_t x = (int16_t)(4u + s_snake->food % SNAKE_COLS * 4u);
        int16_t y = (int16_t)(14u + s_snake->food / SNAKE_COLS * 4u);
        lcd_draw_box(x, y, (int16_t)(x + 2), (int16_t)(y + 2));
    }
    if (s_snake->state == SNAKE_REVIEW && !s_snake->won) {
        uint16_t next = snake_neighbor(s_snake->head, s_snake->direction);
        int16_t x = (int16_t)(5u + s_snake->head % SNAKE_COLS * 4u);
        int16_t y = (int16_t)(15u + s_snake->head / SNAKE_COLS * 4u);

        /* 标记撞击位置，仅改显存，保留最后有效的蛇身与分数。 */
        if (next < SNAKE_CELLS) {
            x = (int16_t)(5u + next % SNAKE_COLS * 4u);
            y = (int16_t)(15u + next / SNAKE_COLS * 4u);
        } else {
            switch (s_snake->direction) {
            case 0u: y = 13; break;
            case 1u: x = 124; break;
            case 2u: y = 62; break;
            default: x = 3; break;
            }
        }
        lcd_set_driver_mode(write_0);
        lcd_fill_box((int16_t)(x - 1), (int16_t)(y - 1), (int16_t)(x + 1), (int16_t)(y + 1));
        lcd_set_driver_mode(write_1);
        lcd_draw_pixl((int16_t)(x - 1), (int16_t)(y - 1));
        lcd_draw_pixl((int16_t)(x + 1), (int16_t)(y - 1));
        lcd_draw_pixl(x, y);
        lcd_draw_pixl((int16_t)(x - 1), (int16_t)(y + 1));
        lcd_draw_pixl((int16_t)(x + 1), (int16_t)(y + 1));
    }
}

/* 绘制只消费页面状态，比分和按钮使用固定片内字形。 */
uint8_t app_snake_ui_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[24];

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;
    if (s_snake && !s_snake->dirty && !wegui.redraw && wegui.tip.state == FREE) return 0u;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (!s_snake) {
        snake_center_text(20, chinese ? "内存不足" : "Not enough memory");
        snake_center_text(40, chinese ? "长按中键返回" : "Hold center: back");
        return 1u;
    }
    s_snake->dirty = 0u;
    switch (s_snake->state) {
    case SNAKE_REVIEW:
        snake_draw_board();
        break;
    case SNAKE_SCORES:
        snprintf(text, sizeof(text), chinese ? "排行榜 %u/2" : "Top 5 %u/2",
                 (unsigned)(s_snake->page + 1u));
        snake_center_text(0, text);
        if (s_snake->record_error != ERR_OK) {
            snake_center_text(24, chinese ? "记录不可用" : "Scores unavailable");
        } else {
            for (uint8_t row = 0u; row < 3u; row++) {
                uint8_t index = (uint8_t)(s_snake->page * 3u + row);
                if (index >= SNAKE_TOP_COUNT) break;
                if (s_snake->top[index])
                    snprintf(text, sizeof(text), "%u. %4u", (unsigned)(index + 1u),
                             (unsigned)s_snake->top[index]);
                else snprintf(text, sizeof(text), "%u. ----", (unsigned)(index + 1u));
                lcd_draw_utf8_string(28, (int16_t)(15u + row * 12u), text);
            }
        }
        if (!s_snake->focus) { lcd_fill_box(0, 52, 49, 63); lcd_set_driver_mode(write_0); }
        lcd_draw_utf8_string(6, 52, chinese ? "清空" : "Clear");
        lcd_set_driver_mode(write_1);
        if (s_snake->focus) { lcd_fill_box(78, 52, 127, 63); lcd_set_driver_mode(write_0); }
        lcd_draw_utf8_string(86, 52, chinese ? "返回" : "Back");
        lcd_set_driver_mode(write_1);
        break;
    case SNAKE_CLEAR:
        snake_center_text(6, chinese ? "清空排行榜?" : "Clear scores?");
        snake_choices(25, chinese ? "取消" : "Cancel", chinese ? "清空" : "Clear");
        snake_center_text(50, s_snake->save_error != ERR_OK ?
                          (chinese ? "清空失败" : "Clear failed") :
                          (chinese ? "中键确认" : "Center: confirm"));
        break;
    case SNAKE_ACTIONS:
        snake_center_text(6, chinese ? "游戏暂停" : "Game paused");
        snake_choices(25, chinese ? "重开" : "Restart", chinese ? "退出" : "Exit");
        snake_center_text(50, chinese ? "中键确认/长按返回" : "OK / hold: back");
        break;
    case SNAKE_RESULT:
        snake_center_text(0, s_snake->won ? (chinese ? "完成 长按返回" : "Win / Hold:Back") :
                          s_snake->new_record ? (chinese ? "新纪录! 长按返回" : "New best / Hold:Back") :
                          (chinese ? "结束 长按返回" : "End / Hold:Back"));
        snprintf(text, sizeof(text), chinese ? "得分 %u" : "Score: %u", (unsigned)s_snake->score);
        snake_center_text(14, text);
        if (s_snake->save_error != ERR_OK || s_snake->record_error != ERR_OK)
            snake_center_text(28, chinese ? "成绩未保存" : "Score not saved");
        else {
            if (s_snake->rank) snprintf(text, sizeof(text), "Top 5: #%u", (unsigned)s_snake->rank);
            else snprintf(text, sizeof(text), "Top 5: --");
            snake_center_text(28, text);
        }
        snake_choices(45, chinese ? "重开" : "Restart", chinese ? "退出" : "Exit");
        break;
    default:
        snake_draw_board();
        if (s_snake->state == SNAKE_PAUSED || s_snake->state == SNAKE_COUNTDOWN) {
            lcd_set_driver_mode(write_0);
            lcd_fill_box(2, 22, 125, 51);
            lcd_set_driver_mode(write_1);
            lcd_draw_box(2, 22, 125, 51);
            if (s_snake->state == SNAKE_COUNTDOWN) {
                snprintf(text, sizeof(text), "%u", (unsigned)s_snake->countdown_shown);
                snake_center_text(25, text);
                snake_center_text(38, chinese ? "准备" : "Ready");
            } else {
                snake_center_text(25, chinese ? "已暂停" : "Paused");
                snake_center_text(38, chinese ? "短按继续 长按选择" : "OK:Go Hold:Menu");
            }
        }
        break;
    }
    return 1u;
}

static void snake_confirm(void)
{
    if (s_snake->state == SNAKE_REVIEW) s_snake->state = SNAKE_RESULT;
    else if (s_snake->state == SNAKE_ACTIONS || s_snake->state == SNAKE_RESULT) {
        if (s_snake->focus) wegui_enter_menu(&m_game_snake);
        else snake_restart();
    } else if (s_snake->state == SNAKE_SCORES) {
        if (s_snake->focus) wegui_enter_menu(&m_game_snake);
        else {
            s_snake->state = SNAKE_CLEAR;
            s_snake->focus = 0u;
            s_snake->save_error = ERR_OK;
        }
    } else if (s_snake->state == SNAKE_CLEAR) {
        if (!s_snake->focus) { s_snake->state = SNAKE_SCORES; s_snake->focus = 1u; }
        else {
            s_snake->save_error = app_snake_ui_reset_scores();
            if (s_snake->save_error == ERR_OK) {
                s_snake->state = SNAKE_SCORES;
                s_snake->page = 0u;
                s_snake->focus = 1u;
            } else LOG_W("clear scores failed: %d", s_snake->save_error);
        }
    }
    if (s_snake) s_snake->dirty = 1u;
    wegui_wait_key_release();
}

/* 中键按下先冻结，松开才切换暂停；长按独立消费，不触发短按确认。 */
void app_snake_ui_key(uint8_t key, Key_return_t event)
{
    uint8_t state;

    if (event == key_return_none) return;
    if (!s_snake) {
        if (key == 5u && event == start_long_press) wegui_enter_menu(&m_game_snake);
        return;
    }
    state = s_snake->state;
    if (key == 5u && event == start_long_press) {
        s_snake->center_down = 0u;
        s_snake->turn_count = 0u;
        if (state == SNAKE_ACTIONS) s_snake->state = SNAKE_PAUSED;
        else if (state == SNAKE_RESULT) s_snake->state = SNAKE_REVIEW;
        else if (state == SNAKE_REVIEW) s_snake->state = SNAKE_RESULT;
        else if (state == SNAKE_CLEAR) { s_snake->state = SNAKE_SCORES; s_snake->focus = 1u; }
        else if (state == SNAKE_SCORES) {
            wegui_enter_menu(&m_game_snake);
            return;
        } else { s_snake->state = SNAKE_ACTIONS; s_snake->focus = 0u; }
        s_snake->dirty = 1u;
        wegui_wait_key_release();
        return;
    }
    if (key == 5u) {
        if (event == start_short_press) {
            s_snake->center_down = 1u;
            if (state == SNAKE_RUNNING || state == SNAKE_PAUSED || state == SNAKE_COUNTDOWN) {
                s_snake->center_resume = state == SNAKE_PAUSED;
                s_snake->state = SNAKE_PAUSED;
                s_snake->turn_count = 0u;
                s_snake->dirty = 1u;
            }
        } else if (event == end_short_press && s_snake->center_down) {
            s_snake->center_down = 0u;
            if (state == SNAKE_PAUSED) {
                if (s_snake->center_resume) snake_countdown(1u);
            } else snake_confirm();
        } else if (event != end_short_press) s_snake->center_down = 0u;
        return;
    }
    if (event != start_short_press) return;
    if (state == SNAKE_ACTIONS || state == SNAKE_RESULT || state == SNAKE_SCORES || state == SNAKE_CLEAR) {
        if (key == 2u) s_snake->focus = 0u;
        else if (key == 4u) s_snake->focus = 1u;
        else if (state == SNAKE_SCORES && (key == 1u || key == 3u)) s_snake->page ^= 1u;
        s_snake->dirty = 1u;
    } else if ((state == SNAKE_RUNNING || state == SNAKE_COUNTDOWN) && key >= 1u && key <= 4u) {
        uint8_t direction = key == 1u ? 0u : key == 2u ? 3u : key == 3u ? 2u : 1u;
        uint8_t previous = s_snake->turn_count ?
                           s_snake->turns[s_snake->turn_count - 1u] : s_snake->direction;
        if (direction != previous && direction != (previous ^ 2u) && s_snake->turn_count < 2u)
            s_snake->turns[s_snake->turn_count++] = direction;
    }
}
