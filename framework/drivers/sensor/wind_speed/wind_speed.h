/**
 * @file    wind_speed.h
 * @brief   RS-485 MODBUS-RTU 风速传感器驱动（三杯式）
 *
 * 典型 MODBUS 输入寄存器映射（波特率 9600/8N1，默认从机地址 0x01）：
 *   - 0x0000: 风速（uint16，单位 0.1 m/s）
 *   - 0x0001: 风向（uint16，单位 1°，部分型号支持）
 *   - 0x0002: 风力等级（uint16，Beaufort 0-12，传感器内部换算）
 *
 * 使用示例：
 *   wind_speed_t sensor;
 *   wind_speed_create(&sensor, "wind0", 0x01);
 *   sensor_dev_read(&sensor.base);
 *
 *   float speed, dir, force;
 *   sensor_dev_channel_get(&sensor.base, SENSOR_DEV_CHAN_WIND_SPEED,     &speed);
 *   sensor_dev_channel_get(&sensor.base, SENSOR_DEV_CHAN_WIND_DIRECTION, &dir);
 *   sensor_dev_channel_get(&sensor.base, SENSOR_DEV_CHAN_WIND_FORCE,     &force);
 *
 * @note    依赖 modbus 服务层已初始化。
 *          初始化含一次寄存器探测读：从机无应答时 init 返回错误，不视为可用设备。
 *          寄存器地址可通过配置宏覆盖。
 */

#ifndef WIND_SPEED_H
#define WIND_SPEED_H

#include "sensor_dev.h"

typedef struct {
    sensor_dev_base_t base;         /**< 传感器基类                        */
    uint8_t           slave_id;     /**< MODBUS 从机地址（默认 0x01）      */
    float             wind_speed;   /**< 风速（m/s），read() 后更新         */
    float             wind_dir;     /**< 风向（°），read() 后更新           */
    float             wind_force;   /**< 风力等级（Beaufort 0-12）          */
} wind_speed_t;

/**
 * @brief   创建风速传感器实例并注册到设备表
 * @param   [out] dev:      实例指针
 * @param   [in]  name:     设备名称
 * @param   [in]  slave_id: MODBUS 从机地址（1-247）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int wind_speed_create(wind_speed_t *dev, const char *name, uint8_t slave_id);

#endif /* WIND_SPEED_H */
