/**
 * @file    stepper.h
 * @brief   步进电机设备驱动抽象层
 *
 * 设计原则：
 *   - 通过 stepper_ops_t 虚表统一访问，应用层不依赖具体电机型号；
 *   - 位置（position）/使能（enabled）/运行状态（state）放基类，由驱动统一维护；
 *   - step()/angle() 为异步接口：立即返回，步进节奏由具体型号内部定时器推进；
 *   - 具体型号通过组合根 xxx_create() 填充基类并登记到注册表。
 *
 * 使用示例（具体型号 create 后）：
 *   stepper_28byj48_t motor;
 *   stepper_28byj48_create(&motor, "curtain", ...);
 *
 *   stepper_t *dev = stepper_dev_registry_find("curtain");
 *   stepper_dev_enable(dev);              // 建立保持扭矩
 *   stepper_dev_angle(dev, 90.0f);        // 转 90°
 *   while (stepper_dev_is_running(dev)) { os_svc_task_delay(10); }
 *   stepper_dev_disable(dev);             // 断电省电
 */

#ifndef STEPPER_H
#define STEPPER_H

#include <stdint.h>
#include "common.h"

/* ================================================================
 *  前置声明
 * ================================================================ */

typedef struct stepper      stepper_t;
typedef struct stepper_ops  stepper_ops_t;
typedef struct stepper_info stepper_info_t;

/* ================================================================
 *  枚举
 * ================================================================ */

/** @brief 步进电机驱动接口类型 */
typedef enum {
    STEPPER_IFACE_GPIO_4W = 0,  /**< 4 相 GPIO 直驱（ULN2003 等驱动板） */
    STEPPER_IFACE_STEP_DIR,      /**< STEP/DIR 脉冲接口（A4988 等，预留） */
} stepper_iface_t;

/** @brief 步进电机运行状态 */
typedef enum {
    STEPPER_STATE_IDLE = 0,     /**< 空闲（未在转） */
    STEPPER_STATE_RUNNING,      /**< 正在转动       */
} stepper_state_t;

/* ================================================================
 *  类型定义
 * ================================================================ */

/** @brief 步进电机描述信息 */
typedef struct stepper_info {
    const char     *vendor;    /**< 厂商名称            */
    const char     *model;     /**< 型号                */
    const char     *type;      /**< 设备类型："stepper" */
    stepper_iface_t iface;     /**< 驱动接口类型        */
} stepper_info_t;

/** @brief 虚表——步进电机操作 */
typedef struct stepper_ops {
    int (*init)(stepper_t *dev);
    int (*deinit)(stepper_t *dev);
    int (*enable)(stepper_t *dev);              /**< 使能（建立保持扭矩）      */
    int (*disable)(stepper_t *dev);             /**< 断电（释放扭矩省电）      */
    int (*step)(stepper_t *dev, int32_t steps); /**< 异步转 N 步（立即返回）   */
    int (*stop)(stepper_t *dev);                /**< 立即停止                  */
} stepper_ops_t;

/** @brief 基类——所有步进电机的公共字段 */
typedef struct stepper {
    const char          *name;
    const stepper_ops_t *ops;
    stepper_info_t       info;
    uint16_t             steps_per_rev;  /**< 输出轴每圈步数（型号创建时填，如 4096） */
    uint8_t              state;          /**< STEPPER_STATE_xxx                       */
    uint8_t              enabled;        /**< 1=使能 0=断电                           */
    int32_t              position;       /**< 当前位置（步，逻辑方向，可负）           */
} stepper_t;

/* ================================================================
 *  核心 API（thin dispatch —— 参数校验后直接转发到型号实现）
 * ================================================================ */

/**
 * @brief   初始化步进电机（转发到型号实现）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   型号实现返回的错误
 */
int stepper_dev_init(stepper_t *dev);

/**
 * @brief   去初始化步进电机（转发到型号实现）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   型号实现返回的错误
 */
int stepper_dev_deinit(stepper_t *dev);

/**
 * @brief   使能步进电机（建立保持扭矩）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   型号实现返回的错误
 */
int stepper_dev_enable(stepper_t *dev);

/**
 * @brief   失能步进电机（断电释放）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_BUSY:   正在运行（不可断电）
 * @retval  其他负值:   型号实现返回的错误
 */
int stepper_dev_disable(stepper_t *dev);

/**
 * @brief   异步转动 N 步（立即返回，由型号内部定时器逐拍推进）
 * @param   [in] steps: 正数=正向转，负数=反向转（方向经型号 default_dir 接线修正）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      参数无效
 * @retval  ERR_BUSY       正在运行（需先 stepper_dev_stop 再转）
 * @retval  ERR_NOT_READY  未使能（需先 stepper_dev_enable）
 */
int stepper_dev_step(stepper_t *dev, int32_t steps);

/**
 * @brief   异步转动指定角度（°），内部换算成步数后调 stepper_dev_step
 * @param   [in] deg: 角度，正数=正向，负数=反向
 * @retval  同 stepper_dev_step
 */
int stepper_dev_angle(stepper_t *dev, float deg);

/**
 * @brief   停止转动（立即停止并可选断电）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  其他负值:   型号实现返回的错误
 */
int stepper_dev_stop(stepper_t *dev);

/**
 * @brief   获取当前位置（步）
 * @param   [in] dev: 步进电机指针
 * @retval  当前位置；dev 为 NULL 时返回 0
 */
int32_t stepper_dev_get_position(stepper_t *dev);

/**
 * @brief   位置清零（回零到位后设基准点）
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数无效
 * @retval  ERR_BUSY   正在运行（不可清零）
 */
int stepper_dev_reset_position(stepper_t *dev);

/**
 * @brief   是否正在转动
 * @param   [in] dev: 步进电机指针
 * @retval  1=正在转动  0=空闲或 dev 为 NULL
 */
int stepper_dev_is_running(stepper_t *dev);

/* ================================================================
 *  设备注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册步进电机到全局注册表
 * @param   [in] dev: 步进电机指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int stepper_dev_registry_add(stepper_t *dev);

/**
 * @brief   按名称移除步进电机
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int stepper_dev_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t stepper_dev_registry_get_count(void);

/**
 * @brief   按名称查找步进电机
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
stepper_t *stepper_dev_registry_find(const char *name);

/**
 * @brief   按索引获取步进电机
 * @param   [in] index: 索引（0-based）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     索引越界
 */
stepper_t *stepper_dev_registry_get_by_index(uint8_t index);

#endif /* STEPPER_H */
