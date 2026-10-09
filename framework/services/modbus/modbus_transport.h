/**
 * @file    modbus_transport.h
 * @brief   Modbus 传输适配层 —— 内部接口（仅供 modbus_svc_*.c 与传输适配文件包含）
 *
 * 职责：定义“一条 Modbus 链路”的最小契约；当前后端为 RS-485（modbus_transport_rs485.c）。
 * 换链路（如 Modbus TCP）/ 换板 / 换 DE 极性：新增同契约适配文件 + 编译期二选一，服务层零改动。
 *
 * 语义约定（串行链路通用）：
 *   - write：返回实际发送字节数；负值 = 传输错误
 *   - read ：返回实际收到字节数；0 = 等待超时（无响应）；负值 = 传输错误
 */

#ifndef MODBUS_TRANSPORT_H
#define MODBUS_TRANSPORT_H

#include <stdint.h>

#include "error_code.h"

/**
 * @brief   链路初始化（总线 / 引脚 / 方向默认态），服务初始化早期调用一次
 * @param   无
 * @retval  ERR_OK   成功
 * @retval  ERR_HW   链路硬件初始化失败
 */
int modbus_transport_init(void);

/**
 * @brief   查询链路速率
 * @param   无
 * @retval  链路速率（bps）；非串行传输返回 0（服务改用固定超时兜底）
 */
uint32_t modbus_transport_baud(void);

/**
 * @brief   发送一帧（半双工方向切换由适配层内部处理）
 * @param   [in] buf:        发送数据
 * @param   [in] count:      发送字节数
 * @param   [in] timeout_ms: 发送等待上限（ms）
 * @retval  实际发送字节数；负值 = 传输错误
 */
int32_t modbus_transport_write(const uint8_t *buf, uint16_t count, int32_t timeout_ms);

/**
 * @brief   接收一帧
 * @param   [out] buf:        接收缓冲区
 * @param   [in]  count:      期望字节数
 * @param   [in]  timeout_ms: 每字节等待上限（ms；<=0 表示不等待，用于清空残帧）
 * @retval  实际收到字节数；0 = 超时无响应；负值 = 传输错误
 */
int32_t modbus_transport_read(uint8_t *buf, uint16_t count, int32_t timeout_ms);

#endif /* MODBUS_TRANSPORT_H */
