/**
 * @file    sensor_dev.h
 * @brief   传感器设备驱动抽象层
 *
 * 设计原则：
 *   - 传感器数据不存储在基类，完全由驱动私有管理
 *   - 通过 channel（物理量通道）统一访问，不依赖具体芯片
 *   - 传感器值统一使用 float 表示
 *   - 生命周期（init/deinit）和错误恢复由 sensor_svc 服务层统一管理
 *
 * 使用示例：
 *   sht30_t sht30;
 *   sht30_create(&sht30, "sht30", 1, 0x44);
 *   sensor_dev_init(&sht30.base);
 *   sensor_dev_read(&sht30.base);
 *
 *   float t, h;
 *   sensor_dev_channel_get(&sht30.base, SENSOR_DEV_CHAN_TEMP, &t);
 *   sensor_dev_channel_get(&sht30.base, SENSOR_DEV_CHAN_HUM,  &h);
 *   LOG_I("temp=%.2f°C humi=%.2f%%", t, h);
 */

#ifndef SENSOR_DEV_H
#define SENSOR_DEV_H

#include <stdint.h>
#include "common.h"

/* ================================================================
 *  前置声明
 * ================================================================ */
typedef struct sensor_dev_base sensor_dev_base_t;
typedef struct sensor_dev_ops  sensor_dev_ops_t;

/* ================================================================
 *  枚举
 * ================================================================ */

/**
 * @brief 传感器测量通道（按物理量分类，不按芯片型号）
 *
 * 新增传感器类型时，在此处追加枚举值，不需要修改 sensor_dev_base_t。
 */
typedef enum {
    SENSOR_DEV_CHAN_TEMP = 0, /**< 温度（°C） */

    SENSOR_DEV_CHAN_HUM,      /**< 相对湿度（%RH） */

    /* ── 单通道电压/电流（每个传感器实例 = 一个测量通道的最小单元）── */
    SENSOR_DEV_CHAN_VOLTAGE,   /**< 电压（V）  */
    SENSOR_DEV_CHAN_CURRENT,   /**< 电流（mA） */

    /* ── 惯性测量单元（IMU） ── */
    SENSOR_DEV_CHAN_ACCEL_X,   /**< 加速度 X 轴（m/s²） */
    SENSOR_DEV_CHAN_ACCEL_Y,   /**< 加速度 Y 轴（m/s²） */
    SENSOR_DEV_CHAN_ACCEL_Z,   /**< 加速度 Z 轴（m/s²） */
    SENSOR_DEV_CHAN_GYRO_X,    /**< 角速度 X 轴（°/s）  */
    SENSOR_DEV_CHAN_GYRO_Y,    /**< 角速度 Y 轴（°/s）  */
    SENSOR_DEV_CHAN_GYRO_Z,    /**< 角速度 Z 轴（°/s）  */

    /* ── 气象传感器（风速 / 风向）── */
    SENSOR_DEV_CHAN_WIND_SPEED,     /**< 风速（m/s） */
    SENSOR_DEV_CHAN_WIND_DIRECTION, /**< 风向（°）   */
    SENSOR_DEV_CHAN_WIND_FORCE,     /**< 风力等级（Beaufort 0-12） */

    /* ── GNSS 定位（蜂窝模组内置，融合定位；字符串通道，channel_get 传 const char**）── */
    SENSOR_DEV_CHAN_LATITUDE,       /**< 纬度字符串（十进制，如 "22.59401"） */
    SENSOR_DEV_CHAN_LONGITUDE,      /**< 经度字符串（十进制，如 "113.86637"） */
} sensor_dev_channel_t;

/* ================================================================
 *  类型定义
 * ================================================================ */

/** @brief 传感器描述信息 */
typedef struct sensor_dev_info {
    const char        *vendor;     /**< 厂商名称 */
    const char        *model;      /**< 型号（如 "AHT30"） */
    const char        *type;       /**< 测量类型："temperature"/"humidity"/"pressure" 等 */
    const char        *iface;      /**< 通信接口（字符串，如 "I2C"/"UART"/"ADC"） */
} sensor_dev_info_t;

/** @brief 通道数据类型 */
typedef enum {
    SENSOR_DEV_VAL_FLOAT,   /**< 数值通道（channel_get 传 float*）   */
    SENSOR_DEV_VAL_STRING,  /**< 字符串通道（channel_get 传 const char**，GNSS 等） */
} sensor_dev_val_t;

/** @brief 通道描述（驱动 create 时自声明，供上层枚举 / 按名读取） */
typedef struct sensor_chan_desc {
    sensor_dev_channel_t ch;    /**< 通道枚举              */
    const char         *name;   /**< 通道名（"temp"）       */
    const char         *unit;   /**< 单位（"°C"/"V"/"" 等） */
    sensor_dev_val_t    type;   /**< 数据类型              */
} sensor_chan_desc_t;

/** @brief 虚表——传感器设备操作 */
typedef struct sensor_dev_ops {
    int (*init)(sensor_dev_base_t *dev);
    int (*deinit)(sensor_dev_base_t *dev);
    int (*read)(sensor_dev_base_t *dev); /**< 触发采样并解析数据 */
    int (*channel_get)(sensor_dev_base_t *dev, sensor_dev_channel_t ch, void *val); 
} sensor_dev_ops_t;

/** @brief 基类——所有传感器设备的公共字段（thin，不含状态/错误计数） */
typedef struct sensor_dev_base {
    const char           *name;
    const sensor_dev_ops_t *ops;
    sensor_dev_info_t     info;
    uint8_t               dbg_log;  /**< 测量数据LOG输出 0=关，1=开 */
    const sensor_chan_desc_t *chan_desc; /**< 通道描述表（驱动 create 时声明，NULL=无） */
    uint8_t               chan_count;    /**< 通道数 */
} sensor_dev_base_t;

/* ================================================================
 *  核心 API（thin dispatch —— 参数校验后直接转发到驱动实现）
 * ================================================================ */

/**
 * @brief   初始化传感器设备
 * @param   [in] dev: 传感器设备基类指针
 * @retval  ERR_OK:        成功
 * @retval  ERR_PARAM:     参数无效
 * @retval  其他负值:       驱动 init 返回的错误
 */
int sensor_dev_init(sensor_dev_base_t *dev);

/**
 * @brief   反初始化传感器设备（转发 ops->deinit）
 * @param   [in] dev: 传感器设备基类指针
 * @retval  ERR_OK:        成功
 * @retval  ERR_PARAM:     参数无效
 */
int sensor_dev_deinit(sensor_dev_base_t *dev);

/**
 * @brief   触发传感器采样并更新内部数据（转发 ops->read）
 *
 * 本函数仅做参数校验和转发，不包含状态机逻辑。
 * 生命周期管理（init/deinit 时机、错误计数、恢复策略）由 sensor_svc 服务层负责。
 *
 * @param   [in] dev: 传感器设备基类指针
 * @retval  ERR_OK:         读取成功
 * @retval  ERR_PARAM:      参数无效
 * @retval  其他负值:        驱动层具体错误
 */
int sensor_dev_read(sensor_dev_base_t *dev);

/**
 * @brief   按通道读取传感器当前值（不触发采样，转发 ops->channel_get）
 * @param   [in]  dev: 传感器设备基类指针
 * @param   [in]  ch:  测量通道
 * @param   [out] val: 传感器数值（数据类型由通道约定：数值通道 float*，字符串通道 const char**）
 * @retval  ERR_OK:           成功
 * @retval  ERR_PARAM:        参数无效
 * @retval  ERR_NOT_SUPPORT:  通道不支持
 */
int sensor_dev_channel_get(sensor_dev_base_t *dev, sensor_dev_channel_t ch, void *val);

/**
 * @brief   获取传感器设备描述信息
 * @param   [in] dev: 传感器设备基类指针
 * @retval  传感器信息指针（只读），dev 为 NULL 时返回 NULL
 */
const sensor_dev_info_t *sensor_dev_get_info(sensor_dev_base_t *dev);

/* ================================================================
 *  设备注册表（增/删/查/遍历）
 * ================================================================ */

/** @brief 注册传感器 */
int sensor_dev_registry_add(sensor_dev_base_t *dev);

/** @brief 移除传感器 */
int sensor_dev_registry_remove(const char *name);

/** @brief 已注册数量 */
uint8_t sensor_dev_registry_get_count(void);

/** @brief 按名称查找 */
sensor_dev_base_t* sensor_dev_registry_find(const char *name);

/** @brief 按索引获取（0-based） */
sensor_dev_base_t* sensor_dev_registry_get_by_index(uint8_t index);

#endif
