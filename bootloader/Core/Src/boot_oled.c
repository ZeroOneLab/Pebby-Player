/**
 * @file    boot_oled.c
 * @brief   SSD1306 128x64 最小驱动（GPIO 模拟 4 线 SPI，5x7 大写字体）
 *
 * 引脚由 boot_board.h 配置；只支持 A-Z、0-9 和 . : % - / 空格，不做 framebuffer。
 */

#include "boot_oled.h"

#include <string.h>

#include "boot_board.h"
#include "fw_meta.h"

#define OLED_SCK_PORT   BOOT_OLED_PORT
#define OLED_SCK_PIN    BOOT_OLED_SCK_PIN
#define OLED_MOSI_PORT  BOOT_OLED_PORT
#define OLED_MOSI_PIN   BOOT_OLED_MOSI_PIN
#define OLED_CS_PORT    BOOT_OLED_PORT
#define OLED_CS_PIN     BOOT_OLED_CS_PIN
#define OLED_DC_PORT    BOOT_OLED_PORT
#define OLED_DC_PIN     BOOT_OLED_DC_PIN
#define OLED_RES_PORT   BOOT_OLED_PORT
#define OLED_RES_PIN    BOOT_OLED_RES_PIN

#define OLED_WIDTH              128u
#define OLED_PROGRESS_UNDRAWN   0xFFu

static uint8_t s_progress_percent = OLED_PROGRESS_UNDRAWN;

/* 0=space,1='.',2=':',3='%',4='-',5='/',6~15='0'~'9',16~41='A'~'Z' */
static const uint8_t s_font5x7[42][5] = {
    {0x00,0x00,0x00,0x00,0x00}, /* space */
    {0x00,0x00,0x60,0x00,0x00}, /* . */
    {0x00,0x36,0x36,0x00,0x00}, /* : */
    {0x23,0x13,0x08,0x64,0x62}, /* % */
    {0x08,0x08,0x08,0x08,0x08}, /* - */
    {0x20,0x10,0x08,0x04,0x02}, /* / */
    {0x3E,0x51,0x49,0x45,0x3E}, /* 0 */
    {0x00,0x42,0x7F,0x40,0x00}, /* 1 */
    {0x42,0x61,0x51,0x49,0x46}, /* 2 */
    {0x21,0x41,0x45,0x4B,0x31}, /* 3 */
    {0x18,0x14,0x12,0x7F,0x10}, /* 4 */
    {0x27,0x45,0x45,0x45,0x39}, /* 5 */
    {0x3C,0x4A,0x49,0x49,0x30}, /* 6 */
    {0x01,0x71,0x09,0x05,0x03}, /* 7 */
    {0x36,0x49,0x49,0x49,0x36}, /* 8 */
    {0x06,0x49,0x49,0x29,0x1E}, /* 9 */
    {0x7E,0x11,0x11,0x11,0x7E}, /* A */
    {0x7F,0x49,0x49,0x49,0x36}, /* B */
    {0x3E,0x41,0x41,0x41,0x22}, /* C */
    {0x7F,0x41,0x41,0x22,0x1C}, /* D */
    {0x7F,0x49,0x49,0x49,0x41}, /* E */
    {0x7F,0x09,0x09,0x09,0x01}, /* F */
    {0x3E,0x41,0x49,0x49,0x7A}, /* G */
    {0x7F,0x08,0x08,0x08,0x7F}, /* H */
    {0x00,0x41,0x7F,0x41,0x00}, /* I */
    {0x20,0x40,0x41,0x3F,0x01}, /* J */
    {0x7F,0x08,0x14,0x22,0x41}, /* K */
    {0x7F,0x40,0x40,0x40,0x40}, /* L */
    {0x7F,0x02,0x0C,0x02,0x7F}, /* M */
    {0x7F,0x04,0x08,0x10,0x7F}, /* N */
    {0x3E,0x41,0x41,0x41,0x3E}, /* O */
    {0x7F,0x09,0x09,0x09,0x06}, /* P */
    {0x3E,0x41,0x51,0x21,0x5E}, /* Q */
    {0x7F,0x09,0x19,0x29,0x46}, /* R */
    {0x46,0x49,0x49,0x49,0x31}, /* S */
    {0x01,0x01,0x7F,0x01,0x01}, /* T */
    {0x3F,0x40,0x40,0x40,0x3F}, /* U */
    {0x1F,0x20,0x40,0x20,0x1F}, /* V */
    {0x3F,0x40,0x38,0x40,0x3F}, /* W */
    {0x63,0x14,0x08,0x14,0x63}, /* X */
    {0x07,0x08,0x70,0x08,0x07}, /* Y */
    {0x61,0x51,0x49,0x45,0x43}, /* Z */
};

static void oled_delay(void)
{
    for (volatile uint32_t i = 0; i < 8u; i++) {
        __NOP();
    }
}

static void oled_cs(int level)
{
    HAL_GPIO_WritePin(OLED_CS_PORT, OLED_CS_PIN,
                      level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void oled_dc(int level)
{
    HAL_GPIO_WritePin(OLED_DC_PORT, OLED_DC_PIN,
                      level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void oled_sck(int level)
{
    HAL_GPIO_WritePin(OLED_SCK_PORT, OLED_SCK_PIN,
                      level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void oled_mosi(int level)
{
    HAL_GPIO_WritePin(OLED_MOSI_PORT, OLED_MOSI_PIN,
                      level ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

static void oled_write_byte(uint8_t value)
{
    for (uint8_t i = 0; i < 8u; i++) {
        oled_mosi((value & 0x80u) ? 1 : 0);
        value <<= 1;
        oled_sck(1);
        oled_delay();
        oled_sck(0);
        oled_delay();
    }
}

static void oled_cmd(uint8_t cmd)
{
    oled_cs(0);
    oled_dc(0);
    oled_write_byte(cmd);
    oled_cs(1);
}

static void oled_data(uint8_t data)
{
    oled_cs(0);
    oled_dc(1);
    oled_write_byte(data);
    oled_cs(1);
}

static void oled_set_pos(uint8_t x, uint8_t page)
{
    oled_cmd((uint8_t)(0xB0u | (page & 0x07u)));
    oled_cmd((uint8_t)(0x00u | (x & 0x0Fu)));
    oled_cmd((uint8_t)(0x10u | ((x >> 4) & 0x0Fu)));
}

static uint8_t font_index(char c)
{
    if (c == ' ') return 0;
    if (c == '.') return 1;
    if (c == ':') return 2;
    if (c == '%') return 3;
    if (c == '-') return 4;
    if (c == '/') return 5;
    if (c >= '0' && c <= '9') return (uint8_t)(6 + (c - '0'));
    if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
    if (c >= 'A' && c <= 'Z') return (uint8_t)(16 + (c - 'A'));
    return 0;
}

static void oled_write_char(char c)
{
    uint8_t idx = font_index(c);

    for (uint8_t i = 0; i < 5u; i++) {
        oled_data(s_font5x7[idx][i]);
    }
    oled_data(0x00);
}

static void oled_clear_page(uint8_t page)
{
    oled_set_pos(0, page);
    for (uint16_t i = 0; i < OLED_WIDTH; i++) {
        oled_data(0x00);
    }
}

static void u32_to_str(uint32_t value, char *buf)
{
    char tmp[11];
    uint8_t n = 0;

    do {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    } while (value && n < sizeof(tmp));

    for (uint8_t i = 0; i < n; i++) {
        buf[i] = tmp[n - 1u - i];
    }
    buf[n] = '\0';
}

static void version_to_str(uint32_t version, char *buf, uint16_t size)
{
    char num[11];

    u32_to_str(FW_VERSION_MAJOR(version), num);
    strncpy(buf, num, size - 1u);
    buf[size - 1u] = '\0';
    strncat(buf, ".", size - strlen(buf) - 1u);

    u32_to_str(FW_VERSION_MINOR(version), num);
    strncat(buf, num, size - strlen(buf) - 1u);

    strncat(buf, ".", size - strlen(buf) - 1u);

    u32_to_str(FW_VERSION_PATCH(version), num);
    strncat(buf, num, size - strlen(buf) - 1u);
}

static void oled_center(uint8_t page, const char *s)
{
    uint16_t len = (uint16_t)strlen(s);
    uint16_t width = (uint16_t)(len * 6u);
    uint8_t x = (width < 128u) ? (uint8_t)((128u - width) / 2u) : 0u;

    boot_oled_str(x, page, s);
}

int boot_oled_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    BOOT_OLED_CLK_ENABLE();

    gpio.Pin   = OLED_SCK_PIN | OLED_MOSI_PIN | OLED_CS_PIN |
                 OLED_DC_PIN | OLED_RES_PIN;
    gpio.Mode  = GPIO_MODE_OUTPUT_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(OLED_SCK_PORT, &gpio);

    oled_cs(1);
    oled_dc(1);
    oled_sck(0);
    oled_mosi(0);
    HAL_GPIO_WritePin(OLED_RES_PORT, OLED_RES_PIN, GPIO_PIN_RESET);
    HAL_Delay(10);
    HAL_GPIO_WritePin(OLED_RES_PORT, OLED_RES_PIN, GPIO_PIN_SET);
    HAL_Delay(10);

    oled_cmd(0xAE);
    oled_cmd(0xD5); oled_cmd(0x80);
    oled_cmd(0xA8); oled_cmd(0x3F);
    oled_cmd(0xD3); oled_cmd(0x00);
    oled_cmd(0x40);
    oled_cmd(0x8D); oled_cmd(0x14);
    oled_cmd(0x20); oled_cmd(0x02); /* 页寻址：oled_set_pos 使用页和列地址命令。 */
    oled_cmd(0xA1);
    oled_cmd(0xC8);
    oled_cmd(0xDA); oled_cmd(0x12);
    oled_cmd(0x81); oled_cmd(0xCF);
    oled_cmd(0xD9); oled_cmd(0xF1);
    oled_cmd(0xDB); oled_cmd(0x40);
    oled_cmd(0xA4);
    oled_cmd(0xA6);
    oled_cmd(0x2E);
    oled_cmd(0xAF);

    boot_oled_clear();
    return 0;
}

void boot_oled_clear(void)
{
    s_progress_percent = OLED_PROGRESS_UNDRAWN;
    for (uint8_t page = 0; page < 8u; page++) {
        oled_clear_page(page);
    }
}

void boot_oled_str(uint8_t x, uint8_t page, const char *s)
{
    if (!s || page > 7u) return;

    while (*s && x <= 121u) {
        oled_set_pos(x, page);
        oled_write_char(*s++);
        x = (uint8_t)(x + 6u);
    }
}

void boot_oled_msg(const char *line1, const char *line2)
{
    boot_oled_clear();
    if (line1) oled_center(2u, line1);
    if (line2) oled_center(4u, line2);
}

void boot_oled_versions(uint32_t current, uint32_t next)
{
    char line[20];
    char ver[12];

    boot_oled_clear();

    if (current == 0u) {
        oled_center(0u, "CUR ----");
    } else {
        version_to_str(current, ver, sizeof(ver));
        strcpy(line, "CUR ");
        strncat(line, ver, sizeof(line) - strlen(line) - 1u);
        oled_center(0u, line);
    }

    version_to_str(next, ver, sizeof(ver));
    strcpy(line, "NEW ");
    strncat(line, ver, sizeof(line) - strlen(line) - 1u);
    oled_center(2u, line);
}

/* 只更新阶段标题，保留版本信息及已绘制的进度。 */
void boot_oled_stage(const char *stage)
{
    oled_clear_page(4u);
    oled_center(4u, stage);
}

/* 用 100% 的最大宽度覆盖数字区，保留原先的居中对齐。 */
static void oled_progress_text(uint8_t percent)
{
    char digits[4];
    uint8_t pad;

    u32_to_str(percent, digits);
    pad = (uint8_t)((3u - strlen(digits)) * 3u);
    oled_set_pos((OLED_WIDTH - 24u) / 2u, 5u);
    for (uint8_t i = 0; i < pad; i++) oled_data(0x00);
    for (const char *p = digits; *p; p++) oled_write_char(*p);
    oled_write_char('%');
    for (uint8_t i = 0; i < pad; i++) oled_data(0x00);
}

void boot_oled_progress(uint8_t percent)
{
    uint8_t previous = s_progress_percent;
    uint8_t width;
    uint8_t previous_width;

    if (percent > 100u) percent = 100u;
    if (percent == previous) return;
    if (previous == OLED_PROGRESS_UNDRAWN) previous = 0u;

    oled_progress_text(percent);
    width = (uint8_t)((uint16_t)percent * OLED_WIDTH / 100u);
    previous_width = (uint8_t)((uint16_t)previous * OLED_WIDTH / 100u);
    if (width != previous_width) {
        uint8_t first = width > previous_width ? previous_width : width;
        uint8_t end = width > previous_width ? width : previous_width;
        uint8_t pixel = width > previous_width ? 0xFFu : 0x00u;

        oled_set_pos(first, 7u);
        for (uint8_t x = first; x < end; x++) oled_data(pixel);
    }
    s_progress_percent = percent;
}
