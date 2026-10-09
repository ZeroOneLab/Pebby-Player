/**
 * @file    dout_dev.h
 * @brief   数字量输出设备抽象层（MOS 管 / 继电器 / 电磁阀 等）
 *
 * 设计模式：
 *   - dout_dev_ops_t 为核心虚表，所有 DO 设备必须实现
 *   - GPIO 型（继电器/普通MOS）→ dout_gpio_t，PWM 型（调速MOS）→ dout_pwm_t
 *   - 应用层通过 dout_dev_t* 操作，不依赖具体硬件
 *   - 全局注册表支持按名称查找（dout_dev_registry_find）
 *
 * 使用示例：
 *   dout_gpio_t relay;
 *   dout_gpio_create(&relay, "pump", <gpio_idx>);
 *
 *   dout_pwm_t mos;
 *   dout_pwm_create(&led, "led_pwm", BOARD_LED_0_PWM_IDX);
 *   dout_dev_set_duty(&mos.base, 600);                  // 60.0% 占空比（千分比）
 *   dout_dev_set_duty_raw(&mos.base, 153);              // 原始量程（0~duty_max，不缩放）
 *
 *   dout_dev_t *dev = dout_dev_registry_find("pump");
 *   dout_dev_on(dev);
 *   if (dout_dev_get_state(dev) == 1) { ... }
 */

#ifndef DOUT_DEV_H
#define DOUT_DEV_H

#include <stdint.h>

/* ================================================================
 *  前向声明
 * ================================================================ */

typedef struct dout_dev      dout_dev_t;
typedef struct dout_dev_ops  dout_dev_ops_t;

/* ================================================================
 *  核心虚表
 * ================================================================ */

typedef struct dout_dev_ops {
    int (*init)(dout_dev_t *dev);
    int (*deinit)(dout_dev_t *dev);

    /** @brief 导通 */
    int (*on)(dout_dev_t *dev);

    /** @brief 关断 */
    int (*off)(dout_dev_t *dev);

    /** @brief 翻转（可选） */
    int (*toggle)(dout_dev_t *dev);

    /**
     * @brief 设置 PWM 占空比（可选，GPIO 型返回 ERR_NOT_SUPPORT）
     * @param per_mille: 0-1000（千分比），0=关断 1000=全通，自动缩放到满量程
     */
    int (*set_duty)(dout_dev_t *dev, uint16_t per_mille);

    /**
     * @brief 设置 PWM 原始占空比（可选，GPIO 型返回 ERR_NOT_SUPPORT）
     * @param raw: 0~duty_max（创建时指定满量程），不缩放直接透传
     */
    int (*set_duty_raw)(dout_dev_t *dev, uint16_t raw);

    /** @brief 获取当前输出值：GPIO 型 0/1 开关，PWM 型 0~1000 千分比（非零即开） */
    int (*get_state)(dout_dev_t *dev);
} dout_dev_ops_t;

/* ================================================================
 *  基类
 * ================================================================ */

/** @brief 设备能力类型（驱动 create 时声明，供上层按类型操作） */
typedef enum {
    DOUT_TYPE_GPIO,  /**< 开关型：on/off，占空比不支持 */
    DOUT_TYPE_PWM,   /**< 可调型：set_duty 0~1000 千分比 */
} dout_dev_type_t;

typedef struct dout_dev {
    const char          *name;     /**< 设备名称                        */
    const dout_dev_ops_t *ops;     /**< 操作虚表指针                    */
    uint16_t             state;    /**< 当前输出值：GPIO 0/1 开关，PWM 0~1000 千分比 */
    uint8_t              on_level; /**< 导通电平：0=低有效 1=高有效     */
    dout_dev_type_t      type;     /**< 设备类型（GPIO/PWM，create 时声明） */
} dout_dev_t;

/* ================================================================
 *  具体类型 —— GPIO 型（继电器 / 普通 MOS）
 * ================================================================ */

typedef struct {
    dout_dev_t base;        /**< 基类（必须放在第一个）              */
    uint8_t    gpio_idx;    /**< GPIO 逻辑序号（bsp_gpio s_ch[]）    */
} dout_gpio_t;

/* ================================================================
 *  具体类型 —— PWM 型（LED 调光 / 调速 MOS）
 * ================================================================ */

typedef struct {
    dout_dev_t base;        /**< 基类（必须放在第一个）              */
    uint8_t    pwm_ch;      /**< bsp_pwm 逻辑通道号（硬件细节在 bsp 层） */
    uint16_t   duty_max;    /**< 占空比满量程（create 时从 bsp 读取缓存，换算用） */
} dout_pwm_t;

/* ================================================================
 *  构造函数
 * ================================================================ */

/**
 * @brief   创建 GPIO 型 DO 设备（内部自动登记到全局注册表）
 * @param   [in] dev:      实例指针
 * @param   [in] name:     设备名称
 * @param   [in] gpio_idx: GPIO 逻辑序号（board_config.h 的 BOARD_xxx_GPIO_IDX）
 * @retval  ERR_OK:     成功
 * @retval  ERR_FULL:   注册表已满
 * @note    导通电平（有效电平）由硬件电路决定
 */
int dout_gpio_create(dout_gpio_t *dev, const char *name,
                     uint8_t gpio_idx);

/**
 * @brief   创建 PWM 型 DO 设备（LED 调光 / 调速 MOS 等）
 * @param   [in] dev:      实例指针
 * @param   [in] name:     设备名称
 * @param   [in] pwm_ch:   bsp_pwm 逻辑通道号（引脚 / 定时器 / 频率 / 量程均由底层通道表配置）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效 / 通道未配置
 * @retval  ERR_FULL:   注册表已满
 * @note    有效电平（on_level）、频率与占空比满量程均由底层通道表决定（board_config.h 宏）
 */
int dout_pwm_create(dout_pwm_t *dev, const char *name, uint8_t pwm_ch);

/* ================================================================
 *  Dispatch（虚表转发 + 参数校验）
 * ================================================================ */

/**
 * @brief   导通 DO 设备（转发到具体实现的 on）
 * @param   [in] dev: DO 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int dout_dev_on(dout_dev_t *dev);

/**
 * @brief   关断 DO 设备（转发到具体实现的 off）
 * @param   [in] dev: DO 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int dout_dev_off(dout_dev_t *dev);

/**
 * @brief   翻转 DO 设备状态（转发到具体实现的 toggle）
 * @param   [in] dev: DO 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int dout_dev_toggle(dout_dev_t *dev);

/**
 * @brief   设置 PWM 占空比（转发到具体实现的 set_duty，千分比自动缩放）
 * @param   [in] dev: DO 设备指针
 * @param   [in] per_mille: 占空比 0-1000（千分比，500 = 50.0%，1000 = 全通）
 * @retval  ERR_OK:         成功
 * @retval  ERR_PARAM:      参数无效（dev/ops 无效或 per_mille>1000）
 * @retval  ERR_NOT_SUPPORT: 设备不支持 PWM（GPIO 型）
 * @retval  其他负值:        底层驱动返回的错误
 */
int dout_dev_set_duty(dout_dev_t *dev, uint16_t per_mille);

/**
 * @brief   设置 PWM 原始占空比（转发到具体实现的 set_duty_raw，不缩放）
 * @param   [in] dev: DO 设备指针
 * @param   [in] raw: 原始量程 0~duty_max（创建时指定，如 100 / 255 / 1000）
 * @retval  ERR_OK:         成功
 * @retval  ERR_PARAM:      参数无效（dev/ops 无效或 raw 超出满量程）
 * @retval  ERR_NOT_SUPPORT: 设备不支持 PWM（GPIO 型）
 * @retval  其他负值:        底层驱动返回的错误
 */
int dout_dev_set_duty_raw(dout_dev_t *dev, uint16_t raw);

/**
 * @brief   获取 DO 当前输出值（转发到具体实现的 get_state）
 * @param   [in] dev: DO 设备指针
 * @retval  GPIO 型:  0=关 1=开
 * @retval  PWM 型:   0~1000 当前占空比（千分比，非零即开）
 * @retval  ERR_PARAM: 参数无效（dev/ops 无效）
 */
int dout_dev_get_state(dout_dev_t *dev);

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册 DO 设备到全局注册表
 * @param   [in] dev: DO 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int dout_dev_registry_add(dout_dev_t *dev);

/**
 * @brief   按名称移除 DO 设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int dout_dev_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t dout_dev_registry_get_count(void);

/**
 * @brief   按名称查找 DO 设备
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
dout_dev_t* dout_dev_registry_find(const char *name);

/**
 * @brief   按索引获取 DO 设备
 * @param   [in] index: 索引（0-based）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     索引越界
 */
dout_dev_t* dout_dev_registry_get_by_index(uint8_t index);

#endif /* DOUT_DEV_H */
