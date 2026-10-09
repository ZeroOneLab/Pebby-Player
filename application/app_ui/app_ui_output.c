/**
 * @file    app_ui_output.c
 * @brief   输出控制页面 —— 数字量输出 / 灯珠亮度 / RGB 彩灯
 */

#include "app_ui_output.h"

#include "app_config.h"
#include "error_code.h"

#include "dout_dev.h"
#include "rgb_led_dev.h"

#include "os_svc.h"

#define LOG_TAG "app_ui_output"
#include "log_svc.h"

/* ================================================================
 *  UI 数据源
 * ================================================================ */

uint8_t g_app_out_led1;
uint8_t g_app_out_relay;
int16_t g_app_out_lamp;
int16_t g_app_out_rgb_r;
int16_t g_app_out_rgb_g;
int16_t g_app_out_rgb_b;
int16_t g_app_out_rgb_bright = 100;   /* 默认满亮，颜色分量为 0 时灯仍不亮 */

static uint8_t  s_rgb_dirty;     /**< RGB 待下发标志   */
static uint32_t s_rgb_tick_ms;   /**< 上次 RGB 下发时刻 */

/* ================================================================
 *  GPIO 型输出
 * ================================================================ */

/* LED1 勾选变化：按 UI 变量写硬件 */
void app_out_set_led1(void)
{
    dout_dev_t *dev = dout_dev_registry_find(APP_LED1_DEV_NAME);

    if (!dev) return;

    int err = g_app_out_led1 ? dout_dev_on(dev) : dout_dev_off(dev);
    if (err != ERR_OK)
        LOG_E("led1 set %u failed: %d", (unsigned)g_app_out_led1, err);
}

/* 继电器勾选变化：按 UI 变量写硬件 */
void app_out_set_relay(void)
{
    dout_dev_t *dev = dout_dev_registry_find(APP_RELAY0_DEV_NAME);

    if (!dev) return;

    int err = g_app_out_relay ? dout_dev_on(dev) : dout_dev_off(dev);
    if (err != ERR_OK)
        LOG_E("relay set %u failed: %d", (unsigned)g_app_out_relay, err);
}

/* ================================================================
 *  灯珠亮度（PWM 单寄存器写，改值即下发）
 * ================================================================ */

/* 亮度滑条变化：百分比换算千分比后写 PWM */
void app_out_set_lamp(void)
{
    dout_dev_t *dev = dout_dev_registry_find(APP_LED_PWM0_DEV_NAME);

    if (!dev) return;

    /* 0~100(%) → 0~1000(千分比) */
    int err = dout_dev_set_duty(dev, (uint16_t)(g_app_out_lamp * 10));
    if (err != ERR_OK)
        LOG_E("lamp set %d failed: %d", (int)g_app_out_lamp, err);
}

/* ================================================================
 *  RGB 彩灯（一帧走 DMA，改值置脏 + 节流下发）
 * ================================================================ */

/* 把当前 RGB 分量写入彩灯并送显 */
static int out_rgb_flush(void)
{
    rgb_led_t *led = rgb_led_registry_find(APP_RGB_LED0_DEV_NAME);

    if (!led)
        return ERR_NOT_FOUND;

    uint32_t rgb = ((uint32_t)(uint8_t)g_app_out_rgb_r << 16)
                 | ((uint32_t)(uint8_t)g_app_out_rgb_g << 8)
                 | ((uint32_t)(uint8_t)g_app_out_rgb_b);

    /* 第 0 颗灯珠，颜色浓淡由三个分量决定，整体明暗由亮度决定 */
    int err = rgb_led_set_pixel(led, 0, rgb);
    if (err == ERR_OK)
        err = rgb_led_set_brightness(led, 0, (uint16_t)(g_app_out_rgb_bright * 10));
    if (err == ERR_OK)
        err = rgb_led_update(led);

    return err;
}

/* RGB 分量滑条变化：只置脏，实际下发交给 app_out_loop 节流完成 */
void app_out_set_rgb(void)
{
    s_rgb_dirty = 1;
}

/* 立即下发 RGB 当前值（滑条确认后即时生效，不等节流） */
void app_out_apply_rgb(void)
{
    int err = out_rgb_flush();

    if (err == ERR_OK || err == ERR_NOT_FOUND) {
        s_rgb_dirty = 0;
    } else if (err != ERR_BUSY) {
        /* 非暂态错误：清脏避免日志刷屏，ERR_BUSY 则保留脏标志等下一周期重试 */
        LOG_E("rgb flush failed: %d", err);
        s_rgb_dirty = 0;
    }
}

/* 列表页循环：RGB 调色节流下发 */
void app_out_loop(void)
{
    uint32_t now;

    if (s_rgb_dirty == 0) return;

    now = os_svc_get_tick_ms();
    /* 50ms 节流：WS2812 一帧为阻塞式 DMA 发送，不宜每次改值都下发 */
    if ((now - s_rgb_tick_ms) < 50u) return;

    s_rgb_tick_ms = now;
    app_out_apply_rgb();
}
