/**
 * @file    app_ui_tetris.c
 * @brief   竖屏俄罗斯方块、页面前景合成与本地 Top 5
 */
#include "app_ui_tetris.h"

#include "app_config.h"
#include "app_settings_ui.h"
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

#define LOG_TAG "app_tetris"
#include "log_svc.h"

#define TETRIS_COLS          10u
#define TETRIS_ROWS          22u
#define TETRIS_HIDDEN        2u
#define TETRIS_FULL_ROW      ((1u << TETRIS_COLS) - 1u)
#define TETRIS_SCORE_MAX     999999u
#define TETRIS_TOP_COUNT     5u
#define TETRIS_RECORD_BYTES  32u
#define TETRIS_RECORD_KEY    "game.tetris.top5"
#define TETRIS_LOCK_MS       350u
#define TETRIS_LOCK_RESETS   8u
#define TETRIS_REPEAT_DELAY  180u
#define TETRIS_REPEAT_MS     65u
#define TETRIS_SOFT_MS       40u

enum {
    TETRIS_COUNTDOWN = 0,
    TETRIS_RUNNING,
    TETRIS_PAUSED,
    TETRIS_ACTIONS,
    TETRIS_RESULT,
    TETRIS_SCORES,
    TETRIS_CLEAR,
    TETRIS_REVIEW
};

/* 每行四位，从低位行开始；四个朝向按顺时针排列，O 保持原位。 */
static const uint16_t s_pieces[7][4] = {
    /* I，使用 4×4 旋转中心。 */
    {0x00F0u, 0x4444u, 0x0F00u, 0x2222u},
    /* O */
    {0x0066u, 0x0066u, 0x0066u, 0x0066u},
    /* T */
    {0x0072u, 0x0262u, 0x0270u, 0x0232u},
    /* S */
    {0x0036u, 0x0462u, 0x0360u, 0x0231u},
    /* Z */
    {0x0063u, 0x0264u, 0x0630u, 0x0132u},
    /* J */
    {0x0071u, 0x0226u, 0x0470u, 0x0322u},
    /* L */
    {0x0074u, 0x0622u, 0x0170u, 0x0223u},
};

/* 仅 UI 任务访问；对局与榜单互斥借用共享游戏区。 */
typedef struct {
    uint32_t random;
    /* OS 毫秒时间戳，计时间隔以无符号差值计算并允许 tick 回绕。 */
    uint32_t drop_ms;
    uint32_t lock_ms;
    uint32_t held_ms;
    uint32_t repeat_ms;
    uint32_t countdown_ms;
    uint32_t score;
    uint32_t top[TETRIS_TOP_COUNT];
    int record_error;
    int save_error;
    /* 每行低十位表示占用，前两行为隐藏区，其余二十行可见。 */
    uint16_t rows[TETRIS_ROWS];
    uint16_t lines;            /**< 累计消行数，饱和为 UINT16_MAX */
    /* 4×4 方块原点；空白边允许原点位于棋盘边界之外。 */
    int8_t x;
    int8_t y;
    /* piece/next 为 s_pieces 下标；rotation 为顺时针朝向序号。 */
    uint8_t piece;
    uint8_t next;
    uint8_t rotation;
    uint8_t bag[7];
    uint8_t bag_index;         /**< 下一块的袋内下标，七表示需重新洗牌 */
    uint8_t state;
    uint8_t focus;             /**< 两项选择的焦点：零为左，一为右 */
    uint8_t page;              /**< 横屏榜单页号：零或一 */
    uint8_t grounded;
    uint8_t lock_resets;
    uint8_t held_key;          /**< 连动逻辑键：二左、三下、四右，零表示未按住 */
    uint8_t repeating;
    uint8_t center_down;
    uint8_t center_resume;
    /* 倒计时总长与当前显示值，单位为秒。 */
    uint8_t countdown_seconds;
    uint8_t countdown_shown;
    uint8_t rank;              /**< 入榜名次一至五，零表示未入榜 */
    uint8_t new_record;
    uint8_t scores_dirty;
    uint8_t dirty;
    uint8_t had_overlay;       /**< 前一帧绘过前景，消失后仍需补画背景 */
} tetris_ui_t;

typedef char tetris_state_fits_budget[(sizeof(tetris_ui_t) <= APP_UI_GAME_BYTES) ? 1 : -1];
static tetris_ui_t *s_tetris;
/* 仅对局接管前景时保存，退出归还；横屏榜单保留系统原回调。 */
static uint8_t (*s_previous_overlay)(void);
static uint8_t tetris_overlay(void);

uint8_t g_app_tetris_direction = APP_TETRIS_SCREEN_LEFT;
uint8_t g_app_tetris_direction_selected[2] = {1u, 0u};

/* 从方向值重建菜单互斥勾选，重复选择当前项仍保持选中。 */
void app_tetris_ui_direction_begin(void)
{
    g_app_tetris_direction_selected[APP_TETRIS_SCREEN_LEFT] =
        g_app_tetris_direction != APP_TETRIS_SCREEN_RIGHT;
    g_app_tetris_direction_selected[APP_TETRIS_SCREEN_RIGHT] =
        g_app_tetris_direction == APP_TETRIS_SCREEN_RIGHT;
}

static void tetris_select_direction(uint8_t direction)
{
    uint8_t previous = g_app_tetris_direction;

    g_app_tetris_direction = direction;
#if APP_STORAGE_PARAM_EN
    if (previous != direction && app_settings_ui_save(APP_SETTING_TETRIS_DIRECTION) != ERR_OK) {
        g_app_tetris_direction = previous;
        wegui_push_message_tip(0, wegui.setting.language == zh_CN ?
                               "保存失败" : "Save failed", 2000u);
    }
#else
    (void)previous;
#endif
    app_tetris_ui_direction_begin();
}

/* 选择屏幕在左的竖握方向，并按持久化结果同步菜单。 */
void app_tetris_ui_select_left(void)
{
    tetris_select_direction(APP_TETRIS_SCREEN_LEFT);
}

/* 选择屏幕在右的竖握方向，并按持久化结果同步菜单。 */
void app_tetris_ui_select_right(void)
{
    tetris_select_direction(APP_TETRIS_SCREEN_RIGHT);
}

#if APP_STORAGE_PARAM_EN
static uint32_t tetris_crc(const uint8_t *data, uint32_t size)
{
    uint32_t crc = UINT32_MAX;

    while (size--) {
        crc ^= *data++;
        for (uint8_t bit = 0u; bit < 8u; bit++)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xEDB88320u);
    }
    return ~crc;
}

static uint32_t tetris_u32(const uint8_t *data)
{
    return (uint32_t)data[0] | ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) | ((uint32_t)data[3] << 24);
}

static void tetris_put_u32(uint8_t *data, uint32_t value)
{
    for (uint8_t i = 0u; i < 4u; i++) data[i] = (uint8_t)(value >> (i * 8u));
}

/* 记录布局：四字节标记/版本、五个 LE32 分数、四字节保留区、CRC32。
 * CRC 覆盖前二十八字节；版本、范围、排序和校验均通过后才使用榜单。
 * 损坏记录由用户显式清空，不因读取失败而自动覆盖。
 */
static int tetris_load_scores(void)
{
    uint8_t data[TETRIS_RECORD_BYTES] = {0};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    uint32_t previous = TETRIS_SCORE_MAX;
    int rc;

    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_get_blob(store, TETRIS_RECORD_KEY, data, sizeof(data));
    if (rc == ERR_NOT_FOUND) return ERR_OK;
    if (rc != ERR_OK) return rc;
    if (memcmp(data, "TET\x01", 4u) || tetris_u32(data + 24u) ||
        tetris_u32(data + 28u) != tetris_crc(data, 28u)) return ERR_FS_CORRUPT;
    for (uint8_t i = 0u; i < TETRIS_TOP_COUNT; i++) {
        uint32_t score = tetris_u32(data + 4u + i * 4u);
        if (score > previous) return ERR_FS_CORRUPT;
        previous = score;
    }
    for (uint8_t i = 0u; i < TETRIS_TOP_COUNT; i++)
        s_tetris->top[i] = tetris_u32(data + 4u + i * 4u);
    return ERR_OK;
}

static int tetris_save_scores(void)
{
    uint8_t data[TETRIS_RECORD_BYTES] = {'T', 'E', 'T', 1u};
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);

    if (!store) return ERR_NOT_READY;
    for (uint8_t i = 0u; i < TETRIS_TOP_COUNT; i++)
        tetris_put_u32(data + 4u + i * 4u, s_tetris->top[i]);
    tetris_put_u32(data + 28u, tetris_crc(data, 28u));
    return nvs_svc_set_blob(store, TETRIS_RECORD_KEY, data, sizeof(data));
}
#else
static int tetris_load_scores(void) { return ERR_NOT_SUPPORT; }
static int tetris_save_scores(void) { return ERR_NOT_SUPPORT; }
#endif

static uint32_t tetris_random(void)
{
    s_tetris->random ^= s_tetris->random << 13;
    s_tetris->random ^= s_tetris->random >> 17;
    s_tetris->random ^= s_tetris->random << 5;
    return s_tetris->random;
}

/* 每袋恰有七种方块，洗牌后顺序领取，不保留整个未来序列。 */
static uint8_t tetris_draw_piece(void)
{
    if (s_tetris->bag_index >= 7u) {
        for (uint8_t i = 0u; i < 7u; i++) s_tetris->bag[i] = i;
        for (uint8_t i = 6u; i > 0u; i--) {
            uint8_t selected = (uint8_t)(tetris_random() % (uint32_t)(i + 1u));
            uint8_t temporary = s_tetris->bag[i];
            s_tetris->bag[i] = s_tetris->bag[selected];
            s_tetris->bag[selected] = temporary;
        }
        s_tetris->bag_index = 0u;
    }
    return s_tetris->bag[s_tetris->bag_index++];
}

static uint8_t tetris_level(void)
{
    uint32_t level = (uint32_t)s_tetris->lines / 10u + 1u;
    return (uint8_t)(level > 20u ? 20u : level);
}

static void tetris_add_score(uint32_t amount)
{
    s_tetris->score = amount > TETRIS_SCORE_MAX - s_tetris->score ?
                      TETRIS_SCORE_MAX : s_tetris->score + amount;
}

static uint8_t tetris_fits(int x, int y, uint8_t rotation)
{
    uint16_t shape = s_pieces[s_tetris->piece][rotation];

    for (uint8_t row = 0u; row < 4u; row++) {
        for (uint8_t col = 0u; col < 4u; col++) {
            int bx = x + col;
            int by = y + row;
            if (!(shape & (1u << (row * 4u + col)))) continue;
            if (bx < 0 || bx >= (int)TETRIS_COLS || by < 0 || by >= (int)TETRIS_ROWS)
                return 0u;
            if (s_tetris->rows[by] & (1u << (unsigned)bx)) return 0u;
        }
    }
    return 1u;
}

/* 首次着地开始计时；已着地的成功操作只在次数限额内延后锁定。 */
static void tetris_ground(uint32_t now, uint8_t reset)
{
    if (tetris_fits(s_tetris->x, s_tetris->y + 1, s_tetris->rotation)) {
        s_tetris->grounded = 0u;
        return;
    }
    if (!s_tetris->grounded) {
        s_tetris->grounded = 1u;
        s_tetris->lock_ms = now;
    } else if (reset && s_tetris->lock_resets < TETRIS_LOCK_RESETS) {
        s_tetris->lock_resets++;
        s_tetris->lock_ms = now;
    }
}

/* 下落与移位只接受实际空位；成功的横移可有限次延长落地调整时间。 */
static uint8_t tetris_move(int dx, int dy, uint8_t soft)
{
    uint32_t now = os_svc_get_tick_ms();

    if (!tetris_fits(s_tetris->x + dx, s_tetris->y + dy, s_tetris->rotation)) {
        tetris_ground(now, 0u);
        return 0u;
    }
    s_tetris->x = (int8_t)(s_tetris->x + dx);
    s_tetris->y = (int8_t)(s_tetris->y + dy);
    if (soft) {
        tetris_add_score(1u);
        s_tetris->drop_ms = now;
    }
    s_tetris->dirty = 1u;
    tetris_ground(now, dx != 0);
    return 1u;
}

/* 按原位、水平挪位、向上补偿的顺序选择可容纳旋转方块的位置。 */
static void tetris_rotate(void)
{
    static const int8_t offsets[][2] = {
        {0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}, {0, -2}
    };
    uint8_t rotation = (uint8_t)((s_tetris->rotation + 1u) % 4u);

    if (s_tetris->piece == 1u) return;
    for (uint8_t i = 0u; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        int x = s_tetris->x + offsets[i][0];
        int y = s_tetris->y + offsets[i][1];
        if (!tetris_fits(x, y, rotation)) continue;
        s_tetris->x = (int8_t)x;
        s_tetris->y = (int8_t)y;
        s_tetris->rotation = rotation;
        s_tetris->dirty = 1u;
        tetris_ground(os_svc_get_tick_ms(), 1u);
        return;
    }
}

/* 仅从运行态进入结算，榜单有未提交变化时最多写入一次。 */
static void tetris_finish(void)
{
    if (s_tetris->state != TETRIS_RUNNING) return;
    s_tetris->state = TETRIS_REVIEW;
    s_tetris->held_key = 0u;
    s_tetris->center_down = 0u;
    s_tetris->focus = 0u;
    s_tetris->dirty = 1u;
    s_tetris->new_record = s_tetris->score > s_tetris->top[0];
    for (uint8_t i = 0u; i < TETRIS_TOP_COUNT; i++) {
        if (s_tetris->score <= s_tetris->top[i]) continue;
        for (uint8_t j = TETRIS_TOP_COUNT - 1u; j > i; j--)
            s_tetris->top[j] = s_tetris->top[j - 1u];
        s_tetris->top[i] = s_tetris->score;
        s_tetris->rank = (uint8_t)(i + 1u);
        s_tetris->scores_dirty = 1u;
        break;
    }
    if (s_tetris->scores_dirty) {
        s_tetris->save_error = s_tetris->record_error == ERR_OK ?
                                tetris_save_scores() : s_tetris->record_error;
        if (s_tetris->save_error == ERR_OK) s_tetris->scores_dirty = 0u;
        else LOG_W("save score failed: %d", s_tetris->save_error);
    }
    wegui_wait_key_release();
}

static void tetris_spawn(void)
{
    s_tetris->piece = s_tetris->next;
    s_tetris->next = tetris_draw_piece();
    s_tetris->rotation = 0u;
    s_tetris->x = 3;
    s_tetris->y = 1;
    s_tetris->grounded = 0u;
    s_tetris->lock_resets = 0u;
    s_tetris->drop_ms = os_svc_get_tick_ms();
    s_tetris->dirty = 1u;
    if (!tetris_fits(s_tetris->x, s_tetris->y, 0u)) tetris_finish();
}

static uint8_t tetris_clear_rows(void)
{
    int write = (int)TETRIS_ROWS - 1;
    uint8_t cleared = 0u;

    for (int row = (int)TETRIS_ROWS - 1; row >= 0; row--) {
        if (s_tetris->rows[row] == TETRIS_FULL_ROW) cleared++;
        else s_tetris->rows[write--] = s_tetris->rows[row];
    }
    while (write >= 0) s_tetris->rows[write--] = 0u;
    return cleared;
}

static void tetris_lock(void)
{
    static const uint16_t awards[5] = {0u, 100u, 300u, 500u, 800u};
    uint16_t shape = s_pieces[s_tetris->piece][s_tetris->rotation];
    uint8_t cleared, level = tetris_level();

    for (uint8_t row = 0u; row < 4u; row++) {
        for (uint8_t col = 0u; col < 4u; col++) {
            if (!(shape & (1u << (row * 4u + col)))) continue;
            s_tetris->rows[s_tetris->y + row] |= (uint16_t)(1u << (unsigned)(s_tetris->x + col));
        }
    }
    cleared = tetris_clear_rows();
    if (cleared) {
        tetris_add_score((uint32_t)awards[cleared > 4u ? 4u : cleared] * level);
        s_tetris->lines = cleared > UINT16_MAX - s_tetris->lines ?
                          UINT16_MAX : (uint16_t)(s_tetris->lines + cleared);
    }
    if (s_tetris->rows[0] || s_tetris->rows[1]) { tetris_finish(); return; }
    tetris_spawn();
}

static void tetris_countdown(uint8_t seconds)
{
    s_tetris->state = TETRIS_COUNTDOWN;
    s_tetris->countdown_ms = os_svc_get_tick_ms();
    s_tetris->countdown_seconds = seconds;
    s_tetris->countdown_shown = seconds;
    s_tetris->held_key = 0u;
    s_tetris->center_down = 0u;
    s_tetris->dirty = 1u;
}

static void tetris_restart(void)
{
    memset(s_tetris->rows, 0, sizeof(s_tetris->rows));
    s_tetris->score = 0u;
    s_tetris->lines = 0u;
    s_tetris->rank = 0u;
    s_tetris->new_record = 0u;
    s_tetris->focus = 0u;
    s_tetris->bag_index = 7u;
    s_tetris->next = tetris_draw_piece();
    tetris_spawn();
    tetris_countdown(3u);
}

/* 遮挡清除按住状态并保持暂停；遮挡结束后由中键触发恢复倒计时。 */
static void tetris_pause_for_overlay(void)
{
    if (!s_tetris) return;
    if (app_ui_screen_is_obscured() ||
        (wegui.tip.state != FREE && wegui.tip.state != EXITING)) {
        s_tetris->center_down = 0u;
        s_tetris->held_key = 0u;
        if (s_tetris->state == TETRIS_RUNNING || s_tetris->state == TETRIS_COUNTDOWN) {
            s_tetris->state = TETRIS_PAUSED;
            s_tetris->dirty = 1u;
        }
    }
}

/* 64×128 逻辑画面映射到既有显存，方向以竖握后的屏幕位置命名。 */
static void tetris_fill(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > 63) x1 = 63;
    if (y1 > 127) y1 = 127;
    if (x0 > x1 || y0 > y1) return;
    if (g_app_tetris_direction == APP_TETRIS_SCREEN_RIGHT)
        lcd_fill_box((int16_t)y0, (int16_t)(63 - x1), (int16_t)y1, (int16_t)(63 - x0));
    else
        lcd_fill_box((int16_t)(127 - y1), (int16_t)x0, (int16_t)(127 - y0), (int16_t)x1);
}

static void tetris_box(int x0, int y0, int x1, int y1)
{
    tetris_fill(x0, y0, x1, y0);
    tetris_fill(x0, y1, x1, y1);
    tetris_fill(x0, y0, x0, y1);
    tetris_fill(x1, y0, x1, y1);
}

/* 从片内字模逐像素映射，不读取 SD 字库或申请旋转缓存。 */
static uint8_t tetris_glyph(int x, int y, uint16_t code, uint8_t draw)
{
    const uint8_t *bits = NULL;
    uint8_t width, height, spacing;

    if (code >= 32u && code < 127u) {
        width = lcd_driver.fonts_ASCII->width;
        height = lcd_driver.fonts_ASCII->high;
        spacing = lcd_driver.fonts_ASCII->scape;
        if (lcd_driver.fonts_ASCII->store_type == ASCII_IN_MCU)
            bits = lcd_driver.fonts_ASCII->store_par.IN_MCU_par.font +
                   lcd_driver.fonts_ASCII->store_par.IN_MCU_par.byte_size * (code - 32u);
    } else {
        width = lcd_driver.fonts_UTF8->width;
        height = lcd_driver.fonts_UTF8->high;
        spacing = lcd_driver.fonts_UTF8->scape;
        bits = lcd_get_builtin_glyph(code);
    }
    if (draw && bits) {
        for (uint8_t row = 0u; row < height; row++) {
            for (uint8_t col = 0u; col < width; col++) {
                if (x + col < 0 || x + col >= 64 || y + row < 0 || y + row >= 128) continue;
                if (bits[(row / 8u) * width + col] & (1u << (row % 8u))) {
                    if (g_app_tetris_direction == APP_TETRIS_SCREEN_RIGHT)
                        lcd_draw_pixl((int16_t)(y + row), (int16_t)(63 - x - col));
                    else
                        lcd_draw_pixl((int16_t)(127 - y - row), (int16_t)(x + col));
                }
            }
        }
    } else if (draw && !bits) tetris_box(x + 1, y + 1, x + width - 2, y + height - 2);
    return (uint8_t)(width + spacing);
}

static void tetris_text(int x, int y, const char *text)
{
    int start = x;

    while (*text) {
        uint16_t code = lcd_utf8_decode(&text);
        if (code == '\n') { x = start; y += 12; }
        else x += tetris_glyph(x, y, code, 1u);
    }
}

static void tetris_center(int y, char *text)
{
    tetris_text((64 - (int)lcd_get_utf8_string_xlen(text)) / 2, y, text);
}

static void tetris_choices(int y, char *left, char *right)
{
    for (uint8_t i = 0u; i < 2u; i++) {
        int x = i ? 33 : 1;
        char *text = i ? right : left;
        lcd_set_driver_mode(write_1);
        tetris_box(x, y, x + 29, y + 19);
        if (s_tetris->focus == i) {
            tetris_fill(x, y, x + 29, y + 19);
            lcd_set_driver_mode(write_0);
        }
        tetris_text(i * 32u + (32 - (int)lcd_get_utf8_string_xlen(text)) / 2, y + 4, text);
    }
    lcd_set_driver_mode(write_1);
}

static void tetris_cell(int col, int row, uint8_t hollow)
{
    int x = 12 + col * 4;
    int y = 27 + (row - (int)TETRIS_HIDDEN) * 4;

    if (row < (int)TETRIS_HIDDEN || row >= (int)TETRIS_ROWS) return;
    if (hollow) tetris_box(x, y, x + 2, y + 2);
    else tetris_fill(x, y, x + 2, y + 2);
}

static void tetris_board(void)
{
    char text[16];
    uint16_t shape;

    snprintf(text, sizeof(text), "S:%lu", (unsigned long)s_tetris->score);
    tetris_center(0, text);
    if (s_tetris->state == TETRIS_REVIEW)
        tetris_center(12, wegui.setting.language == zh_CN ? "结束" : "END");
    else {
        snprintf(text, sizeof(text), "L%u R%u", (unsigned)tetris_level(), (unsigned)s_tetris->lines);
        tetris_center(12, text);
    }
    tetris_box(11, 26, 52, 107);
    for (uint8_t row = TETRIS_HIDDEN; row < TETRIS_ROWS; row++)
        for (uint8_t col = 0u; col < TETRIS_COLS; col++)
            if (s_tetris->rows[row] & (1u << col)) tetris_cell(col, row, 0u);
    /* 终局仅显示已锁定的堆叠，生成失败的新方块不叠画到棋盘上。 */
    if (s_tetris->state != TETRIS_REVIEW && s_tetris->state != TETRIS_RESULT) {
        shape = s_pieces[s_tetris->piece][s_tetris->rotation];
        for (uint8_t row = 0u; row < 4u; row++)
            for (uint8_t col = 0u; col < 4u; col++)
                if (shape & (1u << (row * 4u + col)))
                    tetris_cell(s_tetris->x + col, s_tetris->y + row, 1u);
    }
    if (s_tetris->state == TETRIS_REVIEW) {
        tetris_center(113, wegui.setting.language == zh_CN ? "中键菜单" : "OK:Menu");
        return;
    }
    tetris_text(2, 113, "N");
    shape = s_pieces[s_tetris->next][0];
    for (uint8_t row = 0u; row < 4u; row++)
        for (uint8_t col = 0u; col < 4u; col++)
            if (shape & (1u << (row * 4u + col)))
                tetris_fill(16 + col * 3, 112 + row * 3, 17 + col * 3, 113 + row * 3);
}

static void tetris_landscape_center(int16_t y, char *text)
{
    lcd_draw_utf8_string((int16_t)((SCREEN_WIDTH - lcd_get_utf8_string_xlen(text)) / 2), y, text);
}

/* 榜单和清空确认沿用普通横握方式，不使用游戏方向设置。 */
static void tetris_draw_scores(void)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[24];

    if (s_tetris->state == TETRIS_CLEAR) {
        tetris_landscape_center(6, chinese ? "清空排行榜?" : "Clear scores?");
        for (uint8_t i = 0u; i < 2u; i++) {
            int16_t x = i ? 66 : 2;
            char *choice = i ? (chinese ? "清空" : "Clear") : (chinese ? "取消" : "Cancel");
            lcd_draw_box(x, 25, (int16_t)(x + 59), 42);
            if (s_tetris->focus == i) {
                lcd_fill_box(x, 25, (int16_t)(x + 59), 42);
                lcd_set_driver_mode(write_0);
            }
            lcd_draw_utf8_string((int16_t)(i * 64u + (64 - lcd_get_utf8_string_xlen(choice)) / 2),
                                 28, choice);
            lcd_set_driver_mode(write_1);
        }
        tetris_landscape_center(50, s_tetris->save_error != ERR_OK ?
                                (chinese ? "清空失败" : "Clear failed") :
                                (chinese ? "中键确认" : "Center: confirm"));
        return;
    }
    snprintf(text, sizeof(text), chinese ? "排行榜 %u/2" : "Top 5 %u/2",
             (unsigned)(s_tetris->page + 1u));
    tetris_landscape_center(0, text);
    if (s_tetris->record_error != ERR_OK) {
        tetris_landscape_center(24, chinese ? "记录不可用" : "Scores unavailable");
    } else {
        for (uint8_t row = 0u; row < 3u; row++) {
            uint8_t index = (uint8_t)(s_tetris->page * 3u + row);
            if (index >= TETRIS_TOP_COUNT) break;
            if (s_tetris->top[index])
                snprintf(text, sizeof(text), "%u. %6lu", (unsigned)(index + 1u),
                         (unsigned long)s_tetris->top[index]);
            else snprintf(text, sizeof(text), "%u. ----", (unsigned)(index + 1u));
            lcd_draw_utf8_string(28, (int16_t)(15u + row * 12u), text);
        }
    }
    if (!s_tetris->focus) { lcd_fill_box(0, 52, 49, 63); lcd_set_driver_mode(write_0); }
    lcd_draw_utf8_string(6, 52, chinese ? "清空" : "Clear");
    lcd_set_driver_mode(write_1);
    if (s_tetris->focus) { lcd_fill_box(78, 52, 127, 63); lcd_set_driver_mode(write_0); }
    lcd_draw_utf8_string(86, 52, chinese ? "返回" : "Back");
    lcd_set_driver_mode(write_1);
}

static void tetris_draw_frame(void)
{
    uint8_t chinese = wegui.setting.language == zh_CN;
    char text[24];

    lcd_clear_gram();
    lcd_set_driver_mode(write_1);
    if (!s_tetris) {
        /* 申请失败时，用前景回调的归属区分对局和横屏榜单。 */
        if (wegui.draw_overlay != tetris_overlay) {
            tetris_landscape_center(20, chinese ? "内存不足" : "Not enough memory");
            tetris_landscape_center(40, chinese ? "长按中键返回" : "Hold center: back");
            return;
        }
        tetris_center(24, chinese ? "内存不足" : "No memory");
        tetris_center(68, chinese ? "长按中键" : "Hold OK");
        tetris_center(84, chinese ? "返回" : "to return");
        return;
    }
    s_tetris->dirty = 0u;
    switch (s_tetris->state) {
    case TETRIS_REVIEW:
        tetris_board();
        break;
    case TETRIS_SCORES:
    case TETRIS_CLEAR:
        tetris_draw_scores();
        break;
    case TETRIS_ACTIONS:
        tetris_center(12, chinese ? "游戏暂停" : "Paused");
        tetris_choices(60, chinese ? "重开" : "New", chinese ? "退出" : "Exit");
        tetris_center(94, chinese ? "中键确认" : "OK:Select");
        tetris_center(110, chinese ? "长按返回" : "Hold:Back");
        break;
    case TETRIS_RESULT:
        tetris_center(6, s_tetris->new_record ? (chinese ? "新纪录!" : "New best!") :
                      (chinese ? "游戏结束" : "Game over"));
        snprintf(text, sizeof(text), "S:%lu", (unsigned long)s_tetris->score);
        tetris_center(26, text);
        snprintf(text, sizeof(text), "R:%u", (unsigned)s_tetris->lines);
        tetris_center(42, text);
        if (s_tetris->save_error != ERR_OK || s_tetris->record_error != ERR_OK)
            tetris_center(60, chinese ? "未保存" : "Not saved");
        else {
            if (s_tetris->rank) snprintf(text, sizeof(text), "Top #%u", (unsigned)s_tetris->rank);
            else snprintf(text, sizeof(text), "Top --");
            tetris_center(60, text);
        }
        tetris_choices(86, chinese ? "重开" : "New", chinese ? "退出" : "Exit");
        tetris_center(112, chinese ? "长按返回" : "Hold:Back");
        break;
    default:
        tetris_board();
        if (s_tetris->state == TETRIS_PAUSED || s_tetris->state == TETRIS_COUNTDOWN) {
            lcd_set_driver_mode(write_0);
            tetris_fill(1, 39, 62, 91);
            lcd_set_driver_mode(write_1);
            tetris_box(1, 39, 62, 91);
            if (s_tetris->state == TETRIS_COUNTDOWN) {
                snprintf(text, sizeof(text), "%u", (unsigned)s_tetris->countdown_shown);
                tetris_center(47, text);
                tetris_center(68, chinese ? "准备" : "Ready");
            } else {
                tetris_center(44, chinese ? "已暂停" : "Paused");
                tetris_center(60, chinese ? "短按继续" : "OK:Go");
                tetris_center(76, chinese ? "长按选择" : "Hold:Menu");
            }
        }
        break;
    }
}

/* 最多七行，保持 UTF-8 字符边界，避免窄屏提示越界或依赖 SD 字库。 */
static uint8_t tetris_wrapped(const char *text, int y, uint8_t draw)
{
    int x = 4;
    uint8_t line = 0u;

    while (*text) {
        uint16_t code = lcd_utf8_decode(&text);
        uint8_t advance;
        if (code == '\n') { x = 4; if (++line == 7u) break; continue; }
        advance = tetris_glyph(0, 0, code, 0u);
        if (x + advance > 60 && x > 4) { x = 4; if (++line == 7u) break; }
        if (draw) tetris_glyph(x, y + line * 12u, code, 1u);
        x += advance;
    }
    return line < 7u ? (uint8_t)(line + 1u) : 7u;
}

static void tetris_popup(const char *text)
{
    uint8_t lines = tetris_wrapped(text, 0, 0u);
    int height = lines * 12 + 8;
    int y = (128 - height) / 2;

    lcd_set_driver_mode(write_0);
    tetris_fill(0, y - 1, 63, y + height);
    lcd_set_driver_mode(write_1);
    tetris_box(0, y - 1, 63, y + height);
    tetris_wrapped(text, y + 3, 1u);
}

/* WeGui 先推进原消息生命周期，本回调在提交显存前统一重绘竖屏前景。 */
static uint8_t tetris_overlay(void)
{
    uint8_t visible = app_ui_screen_is_obscured() || wegui.tip.state != FREE ||
                      wegui.setting.debug_windows_en;

    if (!app_ui_screen_is_on()) return 0u;
    if (s_tetris && !visible && !s_tetris->had_overlay) return 0u;
    tetris_pause_for_overlay();
    tetris_draw_frame();
    if (s_tetris) s_tetris->had_overlay = visible;
    if (app_ui_screen_is_obscured()) {
        tetris_popup(wegui.setting.language == zh_CN ?
                     "即将熄屏\n任意键\n取消" : "Screen\noff soon\nAny key\ncancels");
    } else if (wegui.tip.state != FREE && wegui.tip.string) {
        tetris_popup(wegui.tip.string);
    } else if (wegui.setting.debug_windows_en && s_tetris &&
               (s_tetris->state == TETRIS_RUNNING || s_tetris->state == TETRIS_COUNTDOWN ||
                s_tetris->state == TETRIS_PAUSED)) {
        char text[8];
        snprintf(text, sizeof(text), "%u", (unsigned)wegui.sysInfo.info_fps);
        tetris_text(62 - (int)lcd_get_utf8_string_xlen(text), 114, text);
    }
    return 1u;
}

static uint8_t tetris_open(uint8_t portrait)
{
    s_previous_overlay = portrait ? wegui.draw_overlay : NULL;
    if (portrait) wegui.draw_overlay = tetris_overlay;
    s_tetris = app_ui_game_acquire(sizeof(*s_tetris));
    if (!s_tetris) { LOG_W("game workspace unavailable"); return 0u; }
    memset(s_tetris, 0, sizeof(*s_tetris));
    s_tetris->random = os_svc_get_tick_ms() ^ 0x9E3779B9u;
    if (!s_tetris->random) s_tetris->random = 1u;
    s_tetris->record_error = tetris_load_scores();
    if (s_tetris->record_error != ERR_OK) LOG_W("scores unavailable: %d", s_tetris->record_error);
    s_tetris->dirty = 1u;
    return 1u;
}

/* 新对局使用自己的竖屏绘制，不改变播放器和全局显示参数。 */
void app_tetris_ui_begin(void)
{
    if (tetris_open(1u)) tetris_restart();
}

/* 横屏榜单每页三项，上下翻页，保留系统前景绘制并默认聚焦返回。 */
void app_tetris_ui_scores_begin(void)
{
    if (!tetris_open(0u)) return;
    s_tetris->state = TETRIS_SCORES;
    s_tetris->focus = 1u;
}

/* 恢复前景回调并归还游戏区，不保存中途成绩。 */
void app_tetris_ui_quit(void)
{
    if (wegui.draw_overlay == tetris_overlay) wegui.draw_overlay = s_previous_overlay;
    s_previous_overlay = NULL;
    app_ui_game_release(s_tetris);
    s_tetris = NULL;
    lcd_clear_gram();
}

/* 按住连移与软降独立于菜单连发，阻塞后每轮最多补一次动作。 */
void app_tetris_ui_loop(void)
{
    uint32_t now, interval, elapsed;

    if (!s_tetris) return;
    tetris_pause_for_overlay();
    now = os_svc_get_tick_ms();
    if (s_tetris->state == TETRIS_COUNTDOWN) {
        elapsed = (uint32_t)(now - s_tetris->countdown_ms) / 1000u;
        if (elapsed >= s_tetris->countdown_seconds) {
            s_tetris->state = TETRIS_RUNNING;
            s_tetris->drop_ms = now;
            s_tetris->lock_ms = now;
            s_tetris->dirty = 1u;
        } else if (s_tetris->countdown_shown != s_tetris->countdown_seconds - elapsed) {
            s_tetris->countdown_shown = (uint8_t)(s_tetris->countdown_seconds - elapsed);
            s_tetris->dirty = 1u;
        }
        return;
    }
    if (s_tetris->state != TETRIS_RUNNING) return;
    if (s_tetris->held_key) {
        interval = s_tetris->held_key == 3u ? TETRIS_SOFT_MS : TETRIS_REPEAT_MS;
        if ((!s_tetris->repeating && (uint32_t)(now - s_tetris->held_ms) >=
             (s_tetris->held_key == 3u ? TETRIS_SOFT_MS : TETRIS_REPEAT_DELAY)) ||
            (s_tetris->repeating && (uint32_t)(now - s_tetris->repeat_ms) >= interval)) {
            s_tetris->repeating = 1u;
            s_tetris->repeat_ms = now;
            tetris_move(s_tetris->held_key == 2u ? -1 : s_tetris->held_key == 4u ? 1 : 0,
                        s_tetris->held_key == 3u ? 1 : 0, s_tetris->held_key == 3u);
        }
    }
    interval = 800u - (uint32_t)(tetris_level() - 1u) * 40u;
    if (interval < 100u) interval = 100u;
    if ((uint32_t)(now - s_tetris->drop_ms) >= interval) {
        s_tetris->drop_ms = now;
        tetris_move(0, 1, 0u);
    }
    tetris_ground(now, 0u);
    if (s_tetris->grounded && (uint32_t)(now - s_tetris->lock_ms) >= TETRIS_LOCK_MS)
        tetris_lock();
}

/* 对局前景由游戏回调合成，横屏榜单保留系统消息和熄屏提示绘制。 */
uint8_t app_tetris_ui_refresh(uint8_t frames, uint16_t time_count)
{
    (void)frames;
    (void)time_count;
    if (!app_ui_screen_is_on()) return 0u;
    tetris_pause_for_overlay();
    if (s_tetris && !s_tetris->dirty && !wegui.redraw &&
        (wegui.draw_overlay == tetris_overlay || wegui.tip.state == FREE)) return 0u;
    tetris_draw_frame();
    return 1u;
}

/* 只删除俄罗斯方块的独立记录，失败保留现有内存榜单。 */
int app_tetris_ui_reset_scores(void)
{
    int rc = ERR_OK;
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_find(APP_STORAGE_PARAM_STORE_NAME);
    if (!store) return ERR_NOT_READY;
    rc = nvs_svc_del(store, TETRIS_RECORD_KEY);
    if (rc == ERR_NOT_FOUND) rc = ERR_OK;
#endif
    if (rc == ERR_OK && s_tetris) {
        memset(s_tetris->top, 0, sizeof(s_tetris->top));
        s_tetris->record_error = ERR_OK;
        s_tetris->save_error = ERR_OK;
        s_tetris->scores_dirty = 0u;
    }
    return rc;
}

static void tetris_confirm(void)
{
    if (s_tetris->state == TETRIS_REVIEW) s_tetris->state = TETRIS_RESULT;
    else if (s_tetris->state == TETRIS_ACTIONS || s_tetris->state == TETRIS_RESULT) {
        if (s_tetris->focus) wegui_enter_menu(&m_game_tetris);
        else tetris_restart();
    } else if (s_tetris->state == TETRIS_SCORES) {
        if (s_tetris->focus) wegui_enter_menu(&m_game_tetris);
        else {
            s_tetris->state = TETRIS_CLEAR;
            s_tetris->focus = 0u;
            s_tetris->save_error = ERR_OK;
        }
    } else if (s_tetris->state == TETRIS_CLEAR) {
        if (!s_tetris->focus) { s_tetris->state = TETRIS_SCORES; s_tetris->focus = 1u; }
        else {
            s_tetris->save_error = app_tetris_ui_reset_scores();
            if (s_tetris->save_error == ERR_OK) {
                s_tetris->state = TETRIS_SCORES;
                s_tetris->page = 0u;
                s_tetris->focus = 1u;
            } else LOG_W("clear scores failed: %d", s_tetris->save_error);
        }
    }
    if (s_tetris) s_tetris->dirty = 1u;
    wegui_wait_key_release();
}

/* 仅对局使用竖握键位；榜单与清空确认使用原横屏键位。 */
void app_tetris_ui_key(uint8_t key, Key_return_t event)
{
    static const uint8_t portrait_keys[2][6] = {
        /* 屏幕在左，设备逆时针旋转。 */
        {0u, 2u, 3u, 4u, 1u, 5u},
        /* 屏幕在右，设备顺时针旋转。 */
        {0u, 4u, 1u, 2u, 3u, 5u},
    };
    uint8_t state;

    if (event == key_return_none || key < 1u || key > 5u) return;
    if (!s_tetris) {
        if (key == 5u && event == start_long_press) wegui_enter_menu(&m_game_tetris);
        return;
    }
    state = s_tetris->state;
    if (state != TETRIS_SCORES && state != TETRIS_CLEAR)
        key = portrait_keys[g_app_tetris_direction == APP_TETRIS_SCREEN_RIGHT][key];
    if (key == 5u && event == start_long_press) {
        s_tetris->center_down = 0u;
        s_tetris->held_key = 0u;
        if (state == TETRIS_ACTIONS) s_tetris->state = TETRIS_PAUSED;
        else if (state == TETRIS_RESULT) s_tetris->state = TETRIS_REVIEW;
        else if (state == TETRIS_REVIEW) s_tetris->state = TETRIS_RESULT;
        else if (state == TETRIS_CLEAR) { s_tetris->state = TETRIS_SCORES; s_tetris->focus = 1u; }
        else if (state == TETRIS_SCORES) {
            wegui_enter_menu(&m_game_tetris);
            return;
        } else { s_tetris->state = TETRIS_ACTIONS; s_tetris->focus = 0u; }
        s_tetris->dirty = 1u;
        wegui_wait_key_release();
        return;
    }
    if (key == 5u) {
        if (event == start_short_press) {
            s_tetris->center_down = 1u;
            if (state == TETRIS_RUNNING || state == TETRIS_COUNTDOWN || state == TETRIS_PAUSED) {
                s_tetris->center_resume = state == TETRIS_PAUSED;
                s_tetris->state = TETRIS_PAUSED;
                s_tetris->held_key = 0u;
                s_tetris->dirty = 1u;
            }
        } else if (event == end_short_press && s_tetris->center_down) {
            s_tetris->center_down = 0u;
            if (state == TETRIS_PAUSED) {
                if (s_tetris->center_resume) tetris_countdown(1u);
            } else tetris_confirm();
        } else if (event != end_short_press) s_tetris->center_down = 0u;
        return;
    }
    if (event == end_short_press || event == end_long_press || event == end_long_long_press) {
        if (key == s_tetris->held_key) s_tetris->held_key = 0u;
        return;
    }
    if (event != start_short_press) return;
    if (state == TETRIS_ACTIONS || state == TETRIS_RESULT || state == TETRIS_SCORES || state == TETRIS_CLEAR) {
        if (key == 2u) s_tetris->focus = 0u;
        else if (key == 4u) s_tetris->focus = 1u;
        else if (state == TETRIS_SCORES && (key == 1u || key == 3u)) s_tetris->page ^= 1u;
        s_tetris->dirty = 1u;
    } else if (state == TETRIS_RUNNING) {
        if (key == 1u) tetris_rotate();
        else {
            s_tetris->held_key = key;
            s_tetris->held_ms = os_svc_get_tick_ms();
            s_tetris->repeat_ms = s_tetris->held_ms;
            s_tetris->repeating = 0u;
            tetris_move(key == 2u ? -1 : key == 4u ? 1 : 0, key == 3u ? 1 : 0, key == 3u);
        }
    }
}
