/**
 * @file    din_dev.h
 * @brief   数字量输入设备抽象层（干接点 / 门磁 / 限位 / 继电器触点 / 按钮 等）
 *
 * 设计模式：
 *   - din_dev_ops_t 为核心虚表，所有 DI 设备必须实现
 *   - GPIO 型（干接点/门磁/限位）→ din_gpio_t
 *   - 应用层通过 din_dev_t* 操作，不依赖具体硬件
 *   - 全局注册表支持按名称查找（din_dev_registry_find）
 *
 * 使用示例：
 *   din_gpio_t door;
 *   din_gpio_create(&door, "door", <gpio_idx>);
 *
 *   din_dev_t *dev = din_dev_registry_find("door");
 *   din_dev_read(dev);
 *   if (din_dev_get_state(dev) == 1)  
 */

#ifndef DIN_DEV_H
#define DIN_DEV_H

#include <stdint.h>

/* ================================================================
 *  前向声明
 * ================================================================ */

typedef struct din_dev      din_dev_t;
typedef struct din_dev_ops  din_dev_ops_t;

/* ================================================================
 *  核心虚表
 * ================================================================ */

typedef struct din_dev_ops {
    int (*init)(din_dev_t *dev);
    int (*deinit)(din_dev_t *dev);

    /** @brief 采样一次（读电平并更新 state） */
    int (*read)(din_dev_t *dev);

    /** @brief 获取当前逻辑状态：1=闭合/有效，0=断开/无效 */
    int (*get_state)(din_dev_t *dev);
} din_dev_ops_t;

/* ================================================================
 *  基类
 * ================================================================ */

typedef struct din_dev {
    const char        *name;         /**< 设备名称                        */
    const din_dev_ops_t *ops;        /**< 操作虚表指针                    */
    uint8_t            state;        /**< 逻辑状态：0=断开 1=闭合（read 更新） */
    uint8_t            closed_level; /**< 闭合(有效)电平：0=低有效 1=高有效 */
} din_dev_t;

/* ================================================================
 *  具体类型 —— GPIO 型（干接点 / 门磁 / 限位）
 * ================================================================ */

typedef struct {
    din_dev_t base;        /**< 基类（必须放在第一个）              */
    uint8_t   gpio_idx;    /**< GPIO 逻辑序号（bsp_gpio s_ch[]）    */
} din_gpio_t;

/* ================================================================
 *  构造函数
 * ================================================================ */

/**
 * @brief   创建 GPIO 型 DI 设备（内部自动登记到全局注册表）
 * @param   [in] dev:      实例指针
 * @param   [in] name:     设备名称
 * @param   [in] gpio_idx: GPIO 逻辑序号（board_config.h 的 BOARD_xxx_GPIO_IDX）
 * @retval  ERR_OK:     成功
 * @retval  ERR_FULL:   注册表已满
 * @note    闭合电平（有效电平）由硬件电路决定
 */
int din_gpio_create(din_gpio_t *dev, const char *name,
                    uint8_t gpio_idx);

/* ================================================================
 *  Dispatch（虚表转发 + 参数校验）
 * ================================================================ */

/**
 * @brief   初始化 DI 设备（转发到具体实现的 init）
 * @param   [in] dev: DI 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int din_dev_init(din_dev_t *dev);

/**
 * @brief   去初始化 DI 设备（转发到具体实现的 deinit）
 * @param   [in] dev: DI 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int din_dev_deinit(din_dev_t *dev);

/**
 * @brief   采样一次并更新逻辑状态（转发到具体实现的 read）
 * @param   [in] dev: DI 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   底层驱动返回的错误
 */
int din_dev_read(din_dev_t *dev);

/**
 * @brief   获取当前逻辑状态（转发到具体实现的 get_state）
 * @param   [in] dev: DI 设备指针
 * @retval  1:         闭合（有效）
 * @retval  0:         断开（无效）
 * @retval  ERR_PARAM: 参数无效（dev/ops 无效）
 */
int din_dev_get_state(din_dev_t *dev);

/* ================================================================
 *  全局注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册 DI 设备到全局注册表
 * @param   [in] dev: DI 设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int din_dev_registry_add(din_dev_t *dev);

/**
 * @brief   按名称移除 DI 设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int din_dev_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t din_dev_registry_get_count(void);

/**
 * @brief   按名称查找 DI 设备
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
din_dev_t* din_dev_registry_find(const char *name);

/**
 * @brief   按索引获取 DI 设备
 * @param   [in] index: 索引（0-based）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     索引越界
 */
din_dev_t* din_dev_registry_get_by_index(uint8_t index);

#endif /* DIN_DEV_H */
