/**
 * @file    rgb_led_dev.h
 * @brief   RGB 彩灯设备抽象层 —— 多接口/多芯片统一接口
 *
 * 设计模式：
 *   - 基类 rgb_led_t + 虚表 rgb_led_ops_t → 统一接口（对齐 sensor_dev / dout_dev）
 *   - 具体实现按芯片划分（如 ws2812），每颗灯 = 索引 index（串联灯珠）
 *   - 颜色与亮度分离：set_pixel 传 0xRRGGBB，set_brightness 传千分比（0~1000）
 *   - update 负责刷新/发送（内部等待上一帧完成），应用层不感知忙状态
 *   - update 由 lock 串行化：渲染缓冲与 DMA 读取共用同一块内存，
 *     必须保证「等忙 → 渲染 → 下发」整段不被多任务交错打断
 *   - 全局注册表支持按名称查找（rgb_led_registry_find）
 *
 * 使用示例：
 *   ws2812_t strip;
 *   static uint8_t  pixels[LED_NUM * 3];
 *   static uint16_t brightness[LED_NUM];
 *   static uint8_t  pulse_buf[LED_NUM * 24 + WS2812_RESET_CNT];
 *   ws2812_create(&strip, "rgb_led", BOARD_WS2812_0_PWM_CH, LED_NUM,
 *                 pixels, brightness, pulse_buf);
 *
 *   rgb_led_set_pixel(&strip.base, 0, 0xFF0000);   // 第 0 颗红灯
 *   rgb_led_set_brightness(&strip.base, 0, 800);   // 第 0 颗亮度 80%
 *   rgb_led_update(&strip.base);                   // 送显示
 */

#ifndef RGB_LED_H
#define RGB_LED_H

#include <stdint.h>

/* ================================================================
 *  前向声明
 * ================================================================ */

typedef struct rgb_led      rgb_led_t;
typedef struct rgb_led_ops  rgb_led_ops_t;

/* ================================================================
 *  核心虚表
 * ================================================================ */

typedef struct rgb_led_ops {
    /** @brief 初始化（硬件/时序就绪） */
    int (*init)(rgb_led_t *led);

    /** @brief 反初始化（停止输出） */
    int (*deinit)(rgb_led_t *led);

    /**
     * @brief 设置某颗灯的颜色
     * @param [in] idx: 灯珠索引（0-based）
     * @param [in] rgb: 颜色值 0xRRGGBB
     * @retval ERR_OK: 成功 / ERR_PARAM: 参数无效
     */
    int (*set_pixel)(rgb_led_t *led, uint16_t idx, uint32_t rgb);

    /**
     * @brief 设置某颗灯的亮度
     * @param [in] idx:      灯珠索引（0-based）
     * @param [in] per_mille: 亮度千分比 0~1000（0=灭 1000=满亮）
     * @retval ERR_OK: 成功 / ERR_PARAM: 参数无效
     */
    int (*set_brightness)(rgb_led_t *led, uint16_t idx, uint16_t per_mille);

    /**
     * @brief 刷新/发送显示（内部等待上一帧完成）
     * @retval ERR_OK:    成功
     * @retval ERR_PARAM: 参数无效
     * @retval ERR_TIMEOUT: 等待上一帧完成超时
     */
    int (*update)(rgb_led_t *led);
} rgb_led_ops_t;

/* ================================================================
 *  基类
 * ================================================================ */

typedef struct rgb_led {
    const char           *name;      /**< 设备名称                        */
    const rgb_led_ops_t  *ops;       /**< 操作虚表指针                    */
    uint16_t              led_num;   /**< 灯珠数量                        */
    uint8_t              *pixels;    /**< 原始颜色缓冲 led_num*3（字节序由具体实现决定） */
    uint16_t             *brightness;/**< 每灯亮度缓冲 led_num（千分比）   */
    void                 *lock;      /**< update 互斥锁（create 时创建；NULL = 不加锁） */
} rgb_led_t;

/* ================================================================
 *  Dispatch（虚表转发 + 参数校验）
 * ================================================================ */

/**
 * @brief   设置某颗灯颜色（0xRRGGBB）
 * @param   [in] led: 彩灯设备指针
 * @param   [in] idx: 灯珠索引（0-based）
 * @param   [in] rgb: 颜色值 0xRRGGBB
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   底层驱动返回的错误
 */
int rgb_led_set_pixel(rgb_led_t *led, uint16_t idx, uint32_t rgb);

/**
 * @brief   设置某颗灯亮度（千分比）
 * @param   [in] led:      彩灯设备指针
 * @param   [in] idx:      灯珠索引（0-based）
 * @param   [in] per_mille: 亮度 0~1000
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   底层驱动返回的错误
 */
int rgb_led_set_brightness(rgb_led_t *led, uint16_t idx, uint16_t per_mille);

/**
 * @brief   整条统一亮度（循环设置每颗灯）
 * @param   [in] led:      彩灯设备指针
 * @param   [in] per_mille: 亮度 0~1000
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 */
int rgb_led_set_all_brightness(rgb_led_t *led, uint16_t per_mille);

/**
 * @brief   整条填充同一颜色
 * @param   [in] led: 彩灯设备指针
 * @param   [in] rgb: 颜色值 0xRRGGBB
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 */
int rgb_led_fill(rgb_led_t *led, uint32_t rgb);

/**
 * @brief   清除全部灯珠（全黑）
 * @param   [in] led: 彩灯设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 */
int rgb_led_clear(rgb_led_t *led);

/**
 * @brief   刷新/发送显示（内部等待上一帧完成）
 * @param   [in] led: 彩灯设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_BUSY:   其他任务正在刷新，获取互斥锁超时
 * @retval  ERR_TIMEOUT: 等待上一帧完成超时
 * @retval  其他负值:   底层驱动返回的错误
 * @note    本函数由 led->lock 串行化，可在多任务中并发调用
 */
int rgb_led_update(rgb_led_t *led);

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册彩灯设备到全局注册表
 * @param   [in] led: 彩灯设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（led 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int rgb_led_registry_add(rgb_led_t *led);

/**
 * @brief   按名称移除彩灯设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int rgb_led_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t rgb_led_registry_get_count(void);

/**
 * @brief   按名称查找彩灯设备
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
rgb_led_t* rgb_led_registry_find(const char *name);

/**
 * @brief   按索引获取彩灯设备
 * @param   [in] index: 索引（0-based）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     索引越界
 */
rgb_led_t* rgb_led_registry_get_by_index(uint8_t index);

#endif /* RGB_LED_H */
