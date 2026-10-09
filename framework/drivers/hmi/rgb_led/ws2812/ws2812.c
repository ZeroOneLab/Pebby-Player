/**
 * @file    ws2812.c
 * @brief   WS2812 单总线 RGB 彩灯实现（PWM+DMA 脉冲序列）
 */

#include "ws2812.h"

#define LOG_TAG "ws2812"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "os_svc.h"
#include "bsp_pwm.h"

/* ================================================================
 *  单总线协议事实（WS2812 固定前提，默认 800kHz）
 * ================================================================ */

#define WS2812_T0H_PER  320u   /**< 0 码高电平占空比（0.4µs / 1.25µs，千分比） */
#define WS2812_T1H_PER  656u   /**< 1 码高电平占空比（0.82µs / 1.25µs，千分比） */

#define WS2812_UPDATE_TIMEOUT_MS  100u   /**< update 等待上一帧完成的超时（ms） */

/* ================================================================
 *  ops 实现
 * ================================================================ */

static int ws2812_init(rgb_led_t *base)
{
    if (!base) return ERR_PARAM;
    ws2812_t *dev = container_of(base, ws2812_t, base);
    return bsp_pwm_init(dev->pwm_ch);
}

static int ws2812_deinit(rgb_led_t *base)
{
    if (!base) return ERR_PARAM;
    ws2812_t *dev = container_of(base, ws2812_t, base);
    return bsp_pwm_stop(dev->pwm_ch);
}

static int ws2812_set_pixel(rgb_led_t *base, uint16_t idx, uint32_t rgb)
{
    if (!base || !base->pixels || idx >= base->led_num)
        return ERR_PARAM;

    /* 按发送位序存 GRB（先 G 后 R 后 B），MSB 先出 */
    base->pixels[idx * 3 + 0] = (uint8_t)(rgb >> 8);    /* G */
    base->pixels[idx * 3 + 1] = (uint8_t)(rgb >> 16);   /* R */
    base->pixels[idx * 3 + 2] = (uint8_t)(rgb);         /* B */
    return ERR_OK;
}

static int ws2812_set_brightness(rgb_led_t *base, uint16_t idx, uint16_t per_mille)
{
    if (!base || !base->brightness || idx >= base->led_num)
        return ERR_PARAM;
    if (per_mille > 1000u)
        return ERR_PARAM;

    base->brightness[idx] = per_mille;
    return ERR_OK;
}

/* DMA 完成回调（ISR 上下文）：清忙标志 */
static void ws2812_done_cb(void *arg)
{
    ws2812_t *dev = (ws2812_t *)arg;
    dev->busy = 0;
}

static int ws2812_update(rgb_led_t *base)
{
    if (!base || !base->pixels || !base->brightness)
        return ERR_PARAM;
    ws2812_t *dev = container_of(base, ws2812_t, base);

    /* 内部等待上一帧完成（DMA 一帧 ≤ 几 ms，轮询自身 busy 并让出 CPU） */
    uint32_t t0 = os_svc_get_tick_ms();
    while (dev->busy) {
        if (os_svc_get_tick_ms() - t0 > WS2812_UPDATE_TIMEOUT_MS)
            return ERR_TIMEOUT;
        os_svc_task_delay(1);
    }

    /* ── 渲染：GRB 每 bit → pulse1/pulse0，按亮度缩放，尾部补复位码（CCR=0） ── */
    uint16_t n = 0;
    for (uint16_t i = 0; i < base->led_num; i++) {
        uint16_t br = base->brightness[i];
        uint8_t  g  = (uint8_t)(((uint32_t)base->pixels[i * 3 + 0] * br + 500u) / 1000u);
        uint8_t  r  = (uint8_t)(((uint32_t)base->pixels[i * 3 + 1] * br + 500u) / 1000u);
        uint8_t  b  = (uint8_t)(((uint32_t)base->pixels[i * 3 + 2] * br + 500u) / 1000u);

        for (int bit = 7; bit >= 0; bit--)                       /* G */
            dev->pulse_buf[n++] = ((g >> bit) & 1) ? dev->pulse1 : dev->pulse0;
        for (int bit = 7; bit >= 0; bit--)                       /* R */
            dev->pulse_buf[n++] = ((r >> bit) & 1) ? dev->pulse1 : dev->pulse0;
        for (int bit = 7; bit >= 0; bit--)                       /* B */
            dev->pulse_buf[n++] = ((b >> bit) & 1) ? dev->pulse1 : dev->pulse0;
    }
    for (uint16_t i = 0; i < WS2812_RESET_CNT; i++)             /* 复位码：全程低 */
        dev->pulse_buf[n++] = 0;

    dev->busy = 1;
    int ret = bsp_pwm_dma_start(dev->pwm_ch, dev->pulse_buf, n,
                                ws2812_done_cb, dev);
    if (ret != ERR_OK)
        dev->busy = 0;
    return ret;
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const rgb_led_ops_t s_ops = {
    .init           = ws2812_init,
    .deinit         = ws2812_deinit,
    .set_pixel      = ws2812_set_pixel,
    .set_brightness = ws2812_set_brightness,
    .update         = ws2812_update,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int ws2812_create(ws2812_t *dev, const char *name, uint8_t pwm_ch,
                  uint16_t led_num, uint8_t *pixels, uint16_t *brightness,
                  uint8_t *pulse_buf)
{
    if (!dev || !name || !pixels || !brightness || !pulse_buf || led_num == 0)
        return ERR_PARAM;

    dev->base.name       = name;
    dev->base.ops        = &s_ops;
    dev->base.led_num    = led_num;
    dev->base.pixels     = pixels;
    dev->base.brightness = brightness;
    dev->pwm_ch          = pwm_ch;
    dev->pulse_buf       = pulse_buf;
    dev->busy            = 0;
    dev->base.lock       = NULL;

    /* 读取 bsp 满量程（arr+1），动态推导 0/1 码 CCR（默认 800kHz） */
    uint16_t duty_max;
    if (bsp_pwm_get_duty_max(pwm_ch, &duty_max) != ERR_OK) {
        LOG_E("ws2812 '%s': pwm ch%u not configured", name, pwm_ch);
        return ERR_PARAM;
    }
    dev->pulse0 = (uint8_t)((duty_max * WS2812_T0H_PER + 500u) / 1000u);
    dev->pulse1 = (uint8_t)((duty_max * WS2812_T1H_PER + 500u) / 1000u);

    /* 初始化 → 停止输出（不发送帧，等 update） */
    int ret = dev->base.ops->init(&dev->base);
    if (ret != ERR_OK)
        return ret;
    bsp_pwm_stop(dev->pwm_ch);

    /* 清空颜色/亮度 → 发送一帧（全黑） */
    for (uint16_t i = 0; i < led_num; i++)
        ws2812_set_pixel(&dev->base, i, 0x000000);          
    ws2812_update(&dev->base);

    /* update 互斥锁：渲染缓冲与 DMA 读缓冲共用，须串行化
       置于最后创建——os_svc 无锁销毁接口，前面的失败路径无法回收 */
    dev->base.lock = os_svc_mutex_create();
    if (dev->base.lock == NULL) {
        LOG_E("ws2812 '%s': mutex create failed", name);
        return ERR_NO_MEM;
    }

    /* 自动登记到全局注册表，供 rgb_led_registry_find 按名查找 */
    ret = rgb_led_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("ws2812 '%s' created (ch%u, %u leds, pulse0=%u pulse1=%u)",
          name, pwm_ch, led_num, dev->pulse0, dev->pulse1);
    return ERR_OK;
}
