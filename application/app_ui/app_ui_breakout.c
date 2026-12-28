#include "app_ui_breakout.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "app_ui.h"
#include "app_ui_menu.h"
#include "app_ui_screen.h"
#include "error_code.h"
#include "key_dev.h"
#include "lcd_driver.h"
#include "lcd_wegui_driver.h"
#include "lcd_wegui_menu_mlist.h"
#include "lcd_wegui_tip.h"
#include "os_svc.h"
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"
#endif

#define LOG_TAG "app_breakout"
#include "log_svc.h"

#define BALL_UNIT        256
#define BALL_EDGE        2
#define PLAY_TOP         13
#define PADDLE_Y         59
#define PADDLE_WIDTH     20
#define PADDLE_STEP_X2   3
#define PLAY_STEP_MS     10u
#define RESUME_MS        1000u
#define BRICK_TOP        16
#define BRICK_WIDTH      7
#define BRICK_HEIGHT     3
#define BRICK_X_PITCH    8
#define BRICK_Y_PITCH    5
#define COLS             16
#define ROWS             5
#define START_LIVES      3u
#define RECORD_KEY       "game.breakout.lives"

enum { SELECT_LEVEL, SERVE, PLAY, PAUSE, RESUME_COUNTDOWN, REVIEW, RESULT };

/* 每行低位对应左侧，固定墙和可击碎的砖使用独立位图。 */
static const struct {
    uint16_t bricks[ROWS];
    uint16_t walls[ROWS];
} s_levels[] = {
    {{0x3FFCu, 0x7FFEu, 0x3FFCu}, {0}},
    {{0xFFFFu, 0x7FFEu, 0x1FF8u}, {0, 0, 0, 0, 0xF81Fu}},
    {{0x3FFCu, 0x7FFEu, 0x3FFCu}, {0, 0, 0, 0x8001u, 0xE7E7u}},
    {{0x0FF0u, 0x3FFCu, 0x7FFEu, 0x0FF0u}, {0, 0, 0, 0xC003u, 0x1EF8u}},
    {{0x7FFEu, 0x3FFCu, 0x7FFEu}, {0, 0, 0, 0xFE03u, 0xC07Fu}},
};

#define LEVEL_COUNT (sizeof(s_levels) / sizeof(s_levels[0]))
#define RECORD_LIVES_BITS (2u * LEVEL_COUNT)
#define RECORD_LIVES_MASK ((UINT32_C(1) << RECORD_LIVES_BITS) - 1u)

typedef char breakout_level_count_matches[(LEVEL_COUNT == APP_BREAKOUT_LEVELS) ? 1 : -1];
typedef char breakout_records_fit[(LEVEL_COUNT <= 8u && RECORD_LIVES_BITS + 3u <= 32u) ? 1 : -1];

typedef struct {
    key_base_t *left;
    key_base_t *right;
    uint32_t last_step;
    uint32_t best_lives; /**< 每关两位，0 表示未通关，1～3 为通关时最佳剩余命数。 */
    int record_error;
    int32_t x, y;
    int16_t vx, vy;
    int16_t paddle_x2; /**< 半像素单位，按住时每步移动 1.5px。 */
    uint16_t bricks[ROWS];
    uint16_t score;
    uint8_t level, lives, phase, resume, focus, bricks_left, won, center_down;
    uint8_t dirty, saved_level;
} breakout_t;

typedef char breakout_state_fits_budget[(sizeof(breakout_t) <= APP_UI_GAME_BYTES) ? 1 : -1];
static breakout_t *s_game;

/* 低位保留原有成绩编码，高位为上次开始的关卡。旧记录高位为零。 */
static int breakout_load_records(uint32_t *records, uint8_t *level)
{
    *records = 0u;
    if (level) *level = 0u;
#if APP_STORAGE_PARAM_EN
    uint32_t value;
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_get_u32(store, RECORD_KEY, &value, 0u);
    if (rc == ERR_NOT_FOUND) return ERR_OK;
    if (rc != ERR_OK) return rc;
    const uint32_t saved_level = value >> RECORD_LIVES_BITS;
    if (saved_level >= LEVEL_COUNT) return ERR_FS_CORRUPT;
    *records = value & RECORD_LIVES_MASK;
    if (level) *level = (uint8_t)saved_level;
#endif
    return ERR_OK;
}

int app_breakout_ui_read_records(uint32_t *best)
{
    uint32_t records;
    int ret;

    if (!best) return ERR_PARAM;
    ret = breakout_load_records(&records, NULL);
    if (ret != ERR_OK) return ret;
    for (uint8_t i = 0u; i < APP_BREAKOUT_LEVELS; i++)
        best[i] = (records >> (2u * i)) & 3u;
    return ERR_OK;
}

int app_breakout_ui_reset_records(void)
{
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_del(store, RECORD_KEY);
    if (rc != ERR_OK && rc != ERR_NOT_FOUND) return rc;
#endif
    if (s_game) {
        s_game->best_lives = 0u;
        s_game->saved_level = 0u;
        s_game->record_error = ERR_OK;
        s_game->dirty = 1u;
    }
    return ERR_OK;
}

static int breakout_save_progress(uint32_t records)
{
    if (s_game->record_error != ERR_OK) return s_game->record_error;
    if (records == s_game->best_lives && s_game->level == s_game->saved_level) return ERR_OK;
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    const uint32_t packed = records | ((uint32_t)s_game->level << RECORD_LIVES_BITS);

    if (!store) return ERR_NOT_READY;
    int rc = nvs_svc_set_u32(store, RECORD_KEY, packed);
    if (rc != ERR_OK) return rc;
#endif
    s_game->best_lives = records;
    s_game->saved_level = s_game->level;
    return ERR_OK;
}

static int32_t paddle_center(void)
{
    return (int32_t)s_game->paddle_x2 * (BALL_UNIT / 2);
}

static void serve(void)
{
    s_game->paddle_x2 = SCREEN_WIDTH;
    s_game->x = paddle_center() - BALL_UNIT;
    s_game->y = (PADDLE_Y - BALL_EDGE) * BALL_UNIT;
    s_game->vx = 63;
    s_game->vy = -99;
    s_game->phase = SERVE;
}

static void start_level(void)
{
    if (s_game->level != s_game->saved_level) {
        int rc = breakout_save_progress(s_game->best_lives);
        if (rc != ERR_OK) LOG_W("level selection not saved: %d", rc);
    }
    memcpy(s_game->bricks, s_levels[s_game->level].bricks, sizeof(s_game->bricks));
    s_game->bricks_left = 0u;
    for (unsigned row = 0u; row < ROWS; row++) {
        for (uint16_t bits = s_game->bricks[row]; bits; bits &= (uint16_t)(bits - 1u))
            s_game->bricks_left++;
    }
    s_game->score = 0u;
    s_game->lives = START_LIVES;
    s_game->won = 0u;
    serve();
}

static void result(uint8_t won)
{
    s_game->won = won;
    s_game->focus = 0u;
    s_game->phase = REVIEW;
    s_game->center_down = 0u;
    if (won) {
        const unsigned shift = 2u * s_game->level;
        const uint32_t mask = 3u << shift;
        const uint32_t result = (uint32_t)s_game->lives << shift;
        uint32_t records = s_game->best_lives;

        if (result > (records & mask)) records = (records & ~mask) | result;
        int rc = breakout_save_progress(records);

        if (rc != ERR_OK) {
            LOG_W("level record not saved: %d", rc);
            wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                                   "成绩未保存" : "Record not saved", 2000u);
        }
    }
    wegui_wait_key_release();
}

static int16_t brick_x(unsigned col) { return (int16_t)(1 + col * BRICK_X_PITCH); }
static int16_t brick_y(unsigned row) { return (int16_t)(BRICK_TOP + row * BRICK_Y_PITCH); }

/* 分别试探两轴，只查与球的垂直范围相交的砖行。 */
static uint8_t brick_hit(int32_t x, int32_t y)
{
    if (y + BALL_EDGE * BALL_UNIT <= BRICK_TOP * BALL_UNIT ||
        y >= (BRICK_TOP + (ROWS - 1) * BRICK_Y_PITCH + BRICK_HEIGHT) * BALL_UNIT) return 0u;

    for (unsigned row = 0u; row < ROWS; row++) {
        int32_t top = (int32_t)brick_y(row) * BALL_UNIT;
        uint16_t tiles = s_game->bricks[row] | s_levels[s_game->level].walls[row];

        if (y >= top + BRICK_HEIGHT * BALL_UNIT || y + BALL_EDGE * BALL_UNIT <= top) continue;
        for (unsigned col = 0u; tiles && col < COLS; col++, tiles >>= 1) {
            int32_t left = (int32_t)brick_x(col) * BALL_UNIT;
            uint16_t bit = (uint16_t)(1u << col);

            if (!(tiles & 1u) || x >= left + BRICK_WIDTH * BALL_UNIT ||
                x + BALL_EDGE * BALL_UNIT <= left) continue;
            if (s_game->bricks[row] & bit) {
                s_game->bricks[row] &= (uint16_t)~bit;
                s_game->bricks_left--;
                s_game->score += 10u;
            }
            return 1u;
        }
    }
    return 0u;
}

static void move_ball(void)
{
    int16_t vx = s_game->vx;
    int16_t vy = s_game->vy;
    int32_t paddle = paddle_center();
    int32_t half = PADDLE_WIDTH * BALL_UNIT / 2;
    int32_t x, y;

    x = s_game->x + vx;
    if (x < 0 || x > (SCREEN_WIDTH - BALL_EDGE) * BALL_UNIT || brick_hit(x, s_game->y))
        s_game->vx = -s_game->vx;
    else s_game->x = x;
    y = s_game->y + vy;
    if (y < PLAY_TOP * BALL_UNIT || brick_hit(s_game->x, y))
        s_game->vy = -s_game->vy;
    else if (vy > 0 && s_game->y <= (PADDLE_Y - BALL_EDGE) * BALL_UNIT &&
             y >= (PADDLE_Y - BALL_EDGE) * BALL_UNIT &&
             s_game->x + BALL_EDGE * BALL_UNIT > paddle - half && s_game->x < paddle + half) {
        int32_t offset = s_game->x + BALL_UNIT - paddle;
        int16_t speed = (int16_t)((195u + 8u * s_game->level + s_game->score / 30u) / 2u);

        vx = (int16_t)(offset * speed / half);
        if (vx > speed) vx = speed;
        if (vx < -speed) vx = -speed;
        if (vx > -35 && vx < 35) vx = vx < 0 || (!vx && s_game->vx < 0) ? -35 : 35;
        s_game->vx = vx;
        s_game->vy = (int16_t)(-speed + (vx < 0 ? -vx : vx) / 4);
        s_game->y = (PADDLE_Y - BALL_EDGE) * BALL_UNIT;
    } else s_game->y = y;

    if (!s_game->bricks_left) result(1u);
    else if (s_game->y >= SCREEN_HIGH * BALL_UNIT) {
        s_game->lives--;
        if (s_game->lives) serve();
        else {
            s_game->y = (SCREEN_HIGH - BALL_EDGE) * BALL_UNIT;
            result(0u);
        }
    }
}

static void breakout_open(void)
{
    s_game = app_ui_game_acquire(sizeof(*s_game));
    if (!s_game) return;
    memset(s_game, 0, sizeof(*s_game));
    s_game->record_error = breakout_load_records(&s_game->best_lives, &s_game->saved_level);
    s_game->level = s_game->saved_level;
    if (s_game->record_error != ERR_OK)
        LOG_W("level records unavailable: %d", s_game->record_error);
    s_game->left = key_dev_registry_find(APP_KEY1_DEV_NAME);
    s_game->right = key_dev_registry_find(APP_KEY3_DEV_NAME);
    s_game->dirty = 1u;
    wegui_wait_key_release();
}

void app_breakout_ui_begin(void)
{
    breakout_open();
    if (s_game) start_level();
}

void app_breakout_ui_levels_begin(void)
{
    breakout_open();
}

void app_breakout_ui_quit(void)
{
    app_ui_game_release(s_game);
    s_game = NULL;
}

static void pause_game(void)
{
    s_game->resume = s_game->phase == SERVE ? SERVE : PLAY;
    s_game->phase = PAUSE;
    s_game->focus = 0u;
    s_game->center_down = 0u;
    s_game->dirty = 1u;
}

void app_breakout_ui_loop(void)
{
    uint32_t now;
    int move;

    if (!s_game) return;
    if (app_ui_screen_is_obscured() || wegui.tip.state != FREE) {
        s_game->center_down = 0u;
        if (s_game->phase == SERVE || s_game->phase == PLAY || s_game->phase == RESUME_COUNTDOWN)
            pause_game();
        return;
    }
    now = os_svc_get_tick_ms();
    if (s_game->phase == RESUME_COUNTDOWN) {
        if (now - s_game->last_step >= RESUME_MS) {
            s_game->phase = PLAY;
            s_game->last_step = now;
            s_game->dirty = 1u;
        }
        return;
    }
    if (s_game->phase != SERVE && s_game->phase != PLAY) return;
    if (now - s_game->last_step < PLAY_STEP_MS) return;
    s_game->last_step = now;
    move = 0;
    if (app_ui_screen_can_poll_keys()) {
        move = (s_game->right && key_is_pressed(s_game->right)) -
               (s_game->left && key_is_pressed(s_game->left));
    }
    s_game->paddle_x2 += (int16_t)(move * PADDLE_STEP_X2);
    if (s_game->paddle_x2 < PADDLE_WIDTH) s_game->paddle_x2 = PADDLE_WIDTH;
    if (s_game->paddle_x2 > 2 * SCREEN_WIDTH - PADDLE_WIDTH)
        s_game->paddle_x2 = 2 * SCREEN_WIDTH - PADDLE_WIDTH;
    if (s_game->phase == SERVE) {
        int32_t x = paddle_center() - BALL_UNIT;

        s_game->dirty |= s_game->x != x;
        s_game->x = x;
    } else {
        move_ball();
        s_game->dirty = 1u;
    }
}

static void draw_board(uint8_t chinese)
{
    char level[12], score[12], lives[6];
    int16_t x = (int16_t)(s_game->x / BALL_UNIT);
    int16_t y = (int16_t)(s_game->y / BALL_UNIT);
    int16_t paddle = (int16_t)(s_game->paddle_x2 / 2 - PADDLE_WIDTH / 2);

    snprintf(level, sizeof(level), chinese ? "关卡%02u" : "Lv%02u", (unsigned)s_game->level + 1u);
    snprintf(score, sizeof(score), "%u", (unsigned)s_game->score);
    snprintf(lives, sizeof(lives), "x%u", (unsigned)s_game->lives);
    app_ui_draw_text_row(0, level, score, lives);
    lcd_draw_line(0, 12, SCREEN_WIDTH - 1, 12);
    for (unsigned row = 0u; row < ROWS; row++) {
        uint16_t bricks = s_game->bricks[row], walls = s_levels[s_game->level].walls[row];
        int16_t top = brick_y(row);

        for (unsigned col = 0u; (bricks | walls) && col < COLS; col++, bricks >>= 1, walls >>= 1) {
            int16_t left = brick_x(col);

            if (bricks & 1u) lcd_fill_box(left, top, left + BRICK_WIDTH - 1, top + BRICK_HEIGHT - 1);
            else if (walls & 1u) lcd_draw_box(left, top, left + BRICK_WIDTH - 1, top + BRICK_HEIGHT - 1);
        }
    }
    if (y < SCREEN_HIGH - 1) lcd_fill_box(x, y, x + 1, y + 1);
    lcd_fill_box(paddle, PADDLE_Y, paddle + PADDLE_WIDTH - 1, PADDLE_Y + 2);
}

static uint8_t next_level_available(void)
{
    return s_game->phase == RESULT && s_game->won && s_game->level + 1u < LEVEL_COUNT;
}

static uint8_t first_option(void)
{
    return next_level_available() ? 0u : 1u;
}

uint8_t app_breakout_ui_refresh(uint8_t frames, uint16_t time_count)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[24];

    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on() ||
        (s_game && !s_game->dirty && !wegui.redraw && wegui.tip.state == FREE)) return 0u;
    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (!s_game) {
        app_ui_draw_centered_text(20, chinese ? "内存不足" : "Not enough memory");
        app_ui_draw_text_row(52, chinese ? "<返回" : "<Back", NULL, NULL);
        return 1u;
    }
    s_game->dirty = wegui.tip.state != FREE;
    if (s_game->phase == SELECT_LEVEL) {
        const unsigned best = (unsigned)((s_game->best_lives >> (2u * s_game->level)) & 3u);
        unsigned completed = 0u;

        for (unsigned i = 0u; i < LEVEL_COUNT; i++) {
            if ((s_game->best_lives >> (2u * i)) & 3u) completed++;
        }
        snprintf(text, sizeof(text), chinese ? "关卡 %02u/%02u" : "Level %02u/%02u",
                 (unsigned)s_game->level + 1u, (unsigned)LEVEL_COUNT);
        app_ui_draw_centered_text(0, text);
        snprintf(text, sizeof(text), chinese ? "完成 %u/%u" : "Cleared %u/%u",
                 completed, (unsigned)LEVEL_COUNT);
        app_ui_draw_centered_text(14, text);
        if (s_game->record_error != ERR_OK)
            app_ui_draw_centered_text(28, chinese ? "记录不可用" : "Record unavailable");
        else if (!best)
            app_ui_draw_centered_text(28, chinese ? "未通关" : "Not cleared");
        else {
            snprintf(text, sizeof(text), chinese ? "最佳剩 %u 命" : "Best lives: %u", best);
            app_ui_draw_centered_text(28, text);
        }
        app_ui_draw_centered_text(40, chinese ? "上下选关" : "Up/Down: level");
        app_ui_draw_centered_text(52, chinese ? "<返回  中键开始" : "<Back  OK:Play");
    } else if (s_game->phase == RESULT) {
        uint8_t first = first_option();
        char *title = s_game->won ? (chinese ? "过关 长按回看" : "Win / Hold:Review") :
                                   (chinese ? "结束 长按回看" : "End / Hold:Review");
        char *actions[] = {
            chinese ? "下关" : "Next", chinese ? "重玩" : "New", chinese ? "退出" : "Exit",
        };

        draw_board(chinese);
        app_ui_draw_action_panel(title, actions + first, 3u - first, s_game->focus);
    } else {
        draw_board(chinese);
        if (s_game->phase == PAUSE) {
            app_ui_draw_game_pause(s_game->focus);
        } else if (s_game->phase == SERVE || s_game->phase == REVIEW ||
                   s_game->phase == RESUME_COUNTDOWN) {
            char *hint = chinese ? "中键发球" : "OK: Serve";

            if (s_game->phase == REVIEW)
                hint = s_game->won ? (chinese ? "过关 中键菜单" : "Clear / OK:Menu") :
                                     (chinese ? "结束 中键菜单" : "End / OK:Menu");
            else if (s_game->phase == RESUME_COUNTDOWN)
                hint = chinese ? "准备 1" : "Ready 1";
            lcd_set_driver_mode(write_0);
            lcd_fill_box(11, 43, 116, 55);
            lcd_set_driver_mode(write_1);
            app_ui_draw_centered_text(43, hint);
        }
    }
    return 1u;
}

static void pause_confirm(void)
{
    if (s_game->focus == 0u) {
        s_game->phase = s_game->resume == SERVE ? SERVE : RESUME_COUNTDOWN;
        s_game->last_step = os_svc_get_tick_ms();
    } else if (s_game->focus == 1u) start_level();
    else (void)wegui_mlist_Back_menu();
    wegui_wait_key_release();
}

static void result_confirm(void)
{
    switch (s_game->focus + first_option()) {
    case 0u: s_game->level++; start_level(); break;
    case 1u: start_level(); break;
    default: (void)wegui_mlist_Back_menu(); break;
    }
    wegui_wait_key_release();
}

static void review_menu(void)
{
    s_game->phase = RESULT;
    s_game->focus = 0u;
}

void app_breakout_ui_key(uint8_t key, Key_return_t event)
{
    if (!s_game) {
        if (key == 2u && event == start_short_press) (void)wegui_mlist_Back_menu();
        return;
    }
    if (s_game->phase == PAUSE) {
        s_game->dirty = 1u;
        if (app_ui_game_pause_key(&s_game->focus, key, event, 0u)) pause_confirm();
        return;
    }
    if (key == 5u && (s_game->phase == PLAY || s_game->phase == RESUME_COUNTDOWN) &&
        (event == start_short_press || event == start_long_press)) {
        pause_game();
        wegui_wait_key_release();
        return;
    }
    if (key == 5u && event == start_long_press && s_game->phase != SELECT_LEVEL) {
        s_game->center_down = 0u;
        switch (s_game->phase) {
        case REVIEW: review_menu(); break;
        case RESULT: s_game->phase = REVIEW; break;
        case SERVE: pause_game(); break;
        default: break;
        }
        wegui_wait_key_release();
    } else if (key == 5u && event == end_short_press && s_game->center_down) {
        s_game->center_down = 0u;
        switch (s_game->phase) {
        case SERVE:
            s_game->phase = PLAY;
            s_game->last_step = os_svc_get_tick_ms();
            break;
        case REVIEW: review_menu(); wegui_wait_key_release(); break;
        case SELECT_LEVEL: start_level(); wegui_wait_key_release(); break;
        case RESULT: result_confirm(); break;
        default: break;
        }
    } else if (event == start_short_press) {
        if (key == 5u) s_game->center_down = 1u;
        else if (s_game->phase == SELECT_LEVEL) {
            if (key == 1u && s_game->level) s_game->level--;
            else if (key == 3u && s_game->level + 1u < LEVEL_COUNT) s_game->level++;
            else if (key == 4u) { start_level(); wegui_wait_key_release(); }
            else if (key == 2u) (void)wegui_mlist_Back_menu();
        } else if (s_game->phase == RESULT) {
            uint8_t last = 2u - first_option();
            if (key == 2u && s_game->focus) s_game->focus--;
            else if (key == 4u && s_game->focus < last) s_game->focus++;
        }
    } else if (key == 5u && event != end_short_press) s_game->center_down = 0u;
    if (s_game) s_game->dirty = 1u;
}
