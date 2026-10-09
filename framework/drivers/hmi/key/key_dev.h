/**
 * @file    key.h
 * @brief   按键驱动抽象层 —— 多物理类型 + 多状态检测
 *
 * 设计模式：
 *   - 基类 key_base_t + 虚表 key_ops_t → 统一接口
 *   - 派生类 key_gpio_t / key_adc_t → 不同物理实现
 *   - key_scan() 驱动状态机，周期性调用即可
 *
 * 使用示例：
 *   key_gpio_t btn;
 *   key_gpio_create(&btn, "btn_user", <gpio_idx>);
 *
 *   // 每 10ms 调用一次（放在定时器回调或任务中）
 *   key_scan(&btn.base, os_svc_get_tick_ms());
 *
 *   // 查询事件
 *   key_event_t e = key_get_event(&btn.base);
 *   if (e == KEY_EVENT_CLICK) { ... }
 */

#ifndef KEY_H
#define KEY_H

#include <stdint.h>
#include "common.h"

/* ================================================================
 *  前置声明
 * ================================================================ */
typedef struct key_base  key_base_t;
typedef struct key_ops   key_ops_t;
typedef struct key_config key_config_t;

/* ================================================================
 *  枚举定义
 * ================================================================ */

/** @brief 按键状态机内部状态 */
typedef enum {
    KEY_STATE_IDLE         = 0,
    KEY_STATE_DEBOUNCE     = 1,
    KEY_STATE_PRESS        = 2,
    KEY_STATE_HOLD         = 3,
    KEY_STATE_RELEASE_WAIT = 4,
} key_state_t;

/** @brief 按键事件（对外输出） */
typedef enum {
    KEY_EVENT_NONE        = 0,  /**< 无事件 */
    KEY_EVENT_PRESS       = 1,  /**< 按下事件 */
    KEY_EVENT_RELEASE     = 2,  /**< 释放事件 */
    KEY_EVENT_CLICK       = 3,  /**< 单击事件 */
    KEY_EVENT_LONG_PRESS  = 4,  /**< 长按事件 */
    KEY_EVENT_DOUBLE_CLICK = 5, /**< 双击事件 */
    KEY_EVENT_REPEAT      = 6,  /**< 连发事件 */
} key_event_t;

/* ================================================================
 *  类型定义
 * ================================================================ */

/** @brief 按键回调函数类型 */
typedef void (*key_callback_t)(key_base_t *key, key_event_t event, void *arg);

/** @brief 虚表——硬件层操作 */
typedef struct key_ops {
    int (*init)(key_base_t *key);
    int (*deinit)(key_base_t *key);
    int (*read_level)(key_base_t *key); /**< 0=释放, 1=按下 */
} key_ops_t;

/** @brief 按键时间参数配置 */
typedef struct key_config {
    uint16_t debounce_ms;        /**< 消抖时间         (默认 20)  */
    uint16_t long_press_ms;      /**< 长按判定时间      (默认 1000) */
    uint16_t double_click_ms;    /**< 双击判定窗口       (默认 300)  */
    uint16_t repeat_delay_ms;    /**< 连发启动延迟       (默认 500)  */
    uint16_t repeat_interval_ms; /**< 连发间隔          (默认 100)  */
} key_config_t;

/** @brief 按键设备静态信息 */
typedef struct {
    const char *vendor;  /**< 厂商/来源（如 "MCU"） */
    const char *model;   /**< 实现（如 "key_gpio"/"key_adc"） */
    const char *type;    /**< 按键行为（如 "momentary"/"latching"/"encoder"） */
    const char *iface;   /**< 物理接口（如 "GPIO"/"ADC"） */
} key_dev_info_t;

/** @brief 基类——所有按键的公共字段 */
typedef struct key_base {
    const char       *name;
    const key_ops_t  *ops;
    key_dev_info_t    info;           /**< 设备静态信息（型号/类型/接口等） */

    /* 运行时状态 */
    uint8_t   level;        /**< 当前物理电平       */
    key_state_t state;      /**< 状态机当前状态      */
    key_event_t event;      /**< 最新事件           */
    uint8_t   click_count;  /**< 当前序列点击次数     */

    /* 时间参数 */
    key_config_t config;

    /* 内部计时 */
    uint32_t  ref_tick;     /**< 通用参考 tick  (消抖起点/释放起点) */
    uint32_t  press_tick;   /**< 按下时刻 tick   */
    uint32_t  hold_tick;    /**< 连发参考 tick   */

    /* 回调 */
    key_callback_t callback;
    void          *callback_arg;
} key_base_t;

/* ================================================================
 *  派生类 —— GPIO 按键
 * ================================================================ */
typedef struct {
    key_base_t base;
    uint8_t    gpio_idx;   /**< GPIO 逻辑序号（bsp_gpio s_ch[]） */
    uint8_t    press_level; /**< 按下时的电平: 0=低有效, 1=高有效 */
} key_gpio_t;

/* ================================================================
 *  派生类 —— ADC 按键
 * ================================================================ */
typedef struct {
    key_base_t base;
    uint8_t    adc_ch;        /**< ADC 外设通道号（0 = ADC1） */
    uint32_t   channel;       /**< ADC 输入通道号 */
    uint16_t   threshold_low;
    uint16_t   threshold_high;
} key_adc_t;

/* ================================================================
 *  默认配置宏
 * ================================================================ */

/** @brief 默认按键时间参数 */
#define KEY_CONFIG_DEFAULT() { \
    .debounce_ms        = 20,   \
    .long_press_ms      = 1000, \
    .double_click_ms    = 300,  \
    .repeat_delay_ms    = 500,  \
    .repeat_interval_ms = 100,  \
}

/* ================================================================
 *  构造/析构 API
 * ================================================================ */

/**
 * @brief   创建 GPIO 按键实例
 * @param   [out] dev:      按键实例指针
 * @param   [in]  name:    设备名称
 * @param   [in]  gpio_idx: GPIO 逻辑序号（board_config.h 的 BOARD_xxx_GPIO_IDX）
 * @retval  ERR_OK:  成功
 * @note    按下电平（有效电平）由硬件电路决定
 */
int key_gpio_create(key_gpio_t *dev, const char *name,
                    uint8_t gpio_idx);

/**
 * @brief   创建 ADC 按键实例
 * @param   [out] dev:         按键实例指针
 * @param   [in]  name:       设备名称
 * @param   [in]  adc_ch:     ADC 外设通道号（0 = ADC1）
 * @param   [in]  channel:    ADC 输入通道号
 * @param   [in]  low:        阈值下限（ADC 原始值）
 * @param   [in]  high:       阈值上限（ADC 原始值）
 * @retval  ERR_OK:  成功
 */
int key_adc_create(key_adc_t *dev, const char *name,
                   uint8_t adc_ch, uint32_t channel,
                   uint16_t low, uint16_t high);

/* ================================================================
 *  核心 API
 * ================================================================ */

/**
 * @brief   设置按键时间参数（不设置则使用默认值）
 * @param   [in] key:    按键基类指针
 * @param   [in] config: 时间参数结构体指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（key/config 为空）
 */
int key_set_config(key_base_t *key, const key_config_t *config);

/**
 * @brief   注册事件回调
 * @param   [in] key: 按键基类指针
 * @param   [in] cb:  回调函数
 * @param   [in] arg: 用户参数（回调时传回）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（key 为空）
 */
int key_set_callback(key_base_t *key, key_callback_t cb, void *arg);

/**
 * @brief   按键扫描——状态机主函数（需周期性调用，建议 5~10ms）
 * @param   [in] key:     按键基类指针
 * @param   [in] tick_ms: 当前系统 tick (ms)
 * @retval  无
 *
 * @note    调用频率建议 5~10ms，低于 5ms 浪费 CPU，
 *          高于消抖时间的 1/2 可能导致抖动误判。
 */
void key_scan(key_base_t *key, uint32_t tick_ms);

/**
 * @brief   获取并清除最新按键事件
 * @param   [in] key: 按键基类指针
 * @retval  最新事件（读取后自动清除为 KEY_EVENT_NONE）
 */
key_event_t key_get_event(key_base_t *key);

/**
 * @brief   获取按键当前物理电平
 * @param   [in] key: 按键基类指针
 * @retval  0  释放
 *          1  按下
 */
int key_is_pressed(key_base_t *key);

/**
 * @brief   获取按键是否处于长按状态
 * @param   [in] key: 按键基类指针
 * @retval  0  否
 *          1  是
 */
int key_is_hold(key_base_t *key);

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册按键设备到全局注册表
 * @param   [in] key: 按键基类指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（key 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int key_dev_registry_add(key_base_t *key);

/**
 * @brief   按名称移除按键设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int key_dev_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t key_dev_registry_get_count(void);

/**
 * @brief   按名称查找按键设备
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
key_base_t *key_dev_registry_find(const char *name);

#endif /* KEY_H */
