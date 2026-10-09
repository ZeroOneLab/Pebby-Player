/**
 * @file    ws2812.h
 * @brief   WS2812 单总线 RGB 彩灯驱动（PWM+DMA 脉冲序列）
 *
 * 设计模式：基类 rgb_led_t + 虚表 rgb_led_ops_t，本文件为具体实现
 *   - 数据线复用 bsp_pwm 通道（TIM1_CH1/PA8，800kHz 单总线）
 *   - 协议事实（0/1 码高电平占空比、复位码长度、GRB 位序）内部固定，
 *     create 时读取 bsp 满量程（arr+1）动态计算 0/1 码 CCR 值
 *   - 颜色存 GRB 原始色、亮度存千分比，update 渲染时统一缩放并编码
 *
 * 使用示例：
 *   ws2812_t strip;
 *   ws2812_create(&strip, "rgb_led", BOARD_WS2812_0_PWM_CH, 8,
 *                 pixels, brightness, pulse_buf);
 */

#ifndef WS2812_H
#define WS2812_H

#include "rgb_led_dev.h"

#include <stdint.h>

/** @brief 复位码低电平脉冲数（50 × 1.25µs = 62.5µs ≥ 50µs 要求） */
#define WS2812_RESET_CNT  50u

/* ================================================================
 *  具体类型
 * ================================================================ */

typedef struct {
    rgb_led_t  base;      /**< 基类（必须放在第一个）                */
    uint8_t    pwm_ch;    /**< bsp_pwm 逻辑通道（DMA 脉冲模式）      */
    uint8_t    pulse0;    /**< 0 码 CCR（create 时由满量程推导）      */
    uint8_t    pulse1;    /**< 1 码 CCR（create 时由满量程推导）      */
    uint8_t   *pulse_buf; /**< 渲染缓冲：led_num*24 + 复位码          */
    volatile uint8_t busy;   /**< 上一帧发送中 */
} ws2812_t;

/* ================================================================
 *  构造函数
 * ================================================================ */

/**
 * @brief   创建 WS2812 彩灯设备（内部自动登记到全局注册表）
 * @param   [in] dev:       实例指针
 * @param   [in] name:      设备名称
 * @param   [in] pwm_ch:    bsp_pwm 逻辑通道号（DMA 脉冲模式，800kHz）
 * @param   [in] led_num:   灯珠数量
 * @param   [in] pixels:    颜色缓冲（led_num*3 字节，GRB 原始色）
 * @param   [in] brightness:亮度缓冲（led_num*2 字节，千分比）
 * @param   [in] pulse_buf: 渲染缓冲（led_num*24 + WS2812_RESET_CNT 字节）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效 / 通道未配置
 * @retval  ERR_FULL:   注册表已满
 */
int ws2812_create(ws2812_t *dev, const char *name, uint8_t pwm_ch,
                  uint16_t led_num, uint8_t *pixels, uint16_t *brightness,
                  uint8_t *pulse_buf);

#endif /* WS2812_H */
