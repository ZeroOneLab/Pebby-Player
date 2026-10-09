/**
 * @file    modbus_svc.h
 * @brief   MODBUS RTU Master 服务 —— nanoMODBUS 薄封装层
 *
 * 设计原则：
 *   - 接口固定、实现分离：本头文件是唯一对外接口；具体实现按库拆分，
 *     modbus_svc_nano.c 为 nanoMODBUS 实现，后续可新增 modbus_svc_xx.c
 *   - 单实例（Modbus 总线共享），互斥锁保护
 *   - 不暴露任何第三方库类型
 *   - 无后台任务（客户端为同步阻塞模型）
 *   - 错误码统一转换为项目 ERR_* 体系
 *
 * 依赖方向：App / Driver → modbus_svc → nanoMODBUS → modbus_transport（当前 RS-485 适配）→ bsp_uart / bsp_gpio
 * 传输适配：数据面（收发时序 / DE 控制 / 链路速率）在 modbus_transport_*.c（唯一硬件适配点），
 *           换链路（如 Modbus TCP）/ 换板只改适配文件，服务层零改动
 *
 * 使用示例：
 *   #include "modbus_svc.h"
 *
 *   modbus_svc_init();
 *
 *   uint16_t regs[2];
 *   modbus_svc_read_input_registers(0x01, 0x0000, 2, regs);
 *   float wind_speed = regs[0] * 0.1f;
 */

#ifndef MODBUS_SVC_H
#define MODBUS_SVC_H

#include <stdint.h>

/**
 * @brief   初始化 MODBUS RTU Master 服务（单实例，幂等）
 * @retval  ERR_OK:       成功
 * @retval  ERR_EXIST:    已初始化（幂等）
 * @retval  ERR_NO_MEM:   互斥锁创建失败
 */
int modbus_svc_init(void);

/**
 * @brief   读取保持寄存器（FC 03）
 * @param   [in]  slave_id:   从机地址（1-247）
 * @param   [in]  start_addr: 起始寄存器地址
 * @param   [in]  quantity:   寄存器数量（1-125）
 * @param   [out] regs_out:   输出缓冲区（调用者分配，≥ quantity 个 uint16_t）
 * @retval  ERR_OK:        成功
 * @retval  ERR_TIMEOUT:   从机无响应
 * @retval  ERR_CRC:       CRC 校验错误
 * @retval  ERR_IO:        传输错误
 * @retval  ERR_PARAM:     参数无效
 * @retval  ERR_NOT_READY: 服务未初始化
 * @note    本函数阻塞调用线程直到完成或超时，内部持有互斥锁。
 */
int modbus_svc_read_holding_registers(uint8_t slave_id, uint16_t start_addr,
                                       uint16_t quantity, uint16_t *regs_out);

/**
 * @brief   读取输入寄存器（FC 04）
 * @param   [in]  slave_id:   从机地址（1-247）
 * @param   [in]  start_addr: 起始寄存器地址
 * @param   [in]  quantity:   寄存器数量（1-125）
 * @param   [out] regs_out:   输出缓冲区（调用者分配，≥ quantity 个 uint16_t）
 * @retval  ERR_OK:        成功
 * @retval  ERR_TIMEOUT:   从机无响应
 * @retval  ERR_CRC:       CRC 校验错误
 * @retval  ERR_IO:        传输错误
 * @retval  ERR_PARAM:     参数无效
 * @retval  ERR_NOT_READY: 服务未初始化
 * @note    本函数阻塞调用线程直到完成或超时，内部持有互斥锁。
 */
int modbus_svc_read_input_registers(uint8_t slave_id, uint16_t start_addr,
                                     uint16_t quantity, uint16_t *regs_out);

#endif /* MODBUS_SVC_H */
