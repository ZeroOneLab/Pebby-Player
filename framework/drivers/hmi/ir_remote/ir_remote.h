/**
 * @file    ir_remote.h
 * @brief   红外遥控接收驱动 —— EXTI 边沿捕获 + NEC 解码 + 事件查询
 *
 * 设计模式：
 *   - 设备注册 BSP EXTI 边沿回调，在中断内将信号段喂给 NEC 解码器
 *   - 解码完成帧写入事件槽；应用周期查询（读取即清除，同 key_get_event）
 *   - 仅输出原始键码（addr/cmd），键名映射等应用语义留在上层
 *
 * 使用示例：
 *   static ir_remote_dev_t ir;
 *   ir_remote_create(&ir, "ir0", BOARD_IR_0_EXTI_IDX);
 *
 *   ir_remote_event_t ev;
 *   if (ir_remote_get_event(&ir, &ev) == ERR_OK) {
 *       // ev.addr / ev.cmd / ev.repeat
 *   }
 */

#ifndef IR_REMOTE_H
#define IR_REMOTE_H

#include <stdint.h>
#include "ir_nec.h"

/** @brief 遥控事件（完成帧） */
typedef struct {
    uint8_t addr;    /**< 地址码（8bit） */
    uint8_t cmd;     /**< 命令码（8bit） */
    uint8_t repeat;  /**< 1=重复帧（长按连发） */
} ir_remote_event_t;

/** @brief 红外遥控接收设备 */
typedef struct ir_remote_dev {
    const char       *name;            /**< 设备名称 */
    uint8_t           exti_idx;        /**< 边沿捕获通道（bsp_exti 逻辑序号，create 传入） */
    ir_nec_dec_t      dec;             /**< NEC 解码器上下文（含帧统计） */
    ir_remote_event_t volatile last;   /**< 最近完成帧（ISR 写入） */
    volatile uint8_t  pending;         /**< 新帧标志（1=事件待取走） */
} ir_remote_dev_t;

/**
 * @brief   创建红外遥控接收设备（初始化捕获通道并注册边沿回调）
 * @param   [out] dev:      设备实例指针
 * @param   [in]  name:     设备名称
 * @param   [in]  exti_idx: 边沿捕获通道（board_config.h 的 BOARD_xxx_EXTI_IDX）
 * @retval  ERR_OK      成功
 * @retval  ERR_PARAM   参数无效 / 通道未登记
 * @retval  ERR_BUSY    该 EXTI 线已被其他通道占用
 * @retval  其他负值    底层 BSP 返回的错误
 */
int ir_remote_create(ir_remote_dev_t *dev, const char *name, uint8_t exti_idx);

/**
 * @brief   获取并清除最新遥控事件
 * @param   [in]  dev: 设备指针
 * @param   [out] out: 事件输出
 * @retval  ERR_OK     成功（有事件，已取走）
 * @retval  ERR_EMPTY  暂无新事件
 * @retval  ERR_PARAM  参数无效
 */
int ir_remote_get_event(ir_remote_dev_t *dev, ir_remote_event_t *out);

/* ================================================================
 *  全局注册表（增 / 查 / 遍历）
 * ================================================================ */

/**
 * @brief   注册设备到全局注册表
 * @param   [in] dev: 设备指针
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数无效
 * @retval  ERR_FULL   注册表已满
 */
int ir_remote_registry_add(ir_remote_dev_t *dev);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t ir_remote_registry_get_count(void);

/**
 * @brief   按名称查找设备
 * @param   [in] name: 设备名称
 * @retval  设备指针；未找到返回 NULL
 */
ir_remote_dev_t *ir_remote_registry_find(const char *name);

/**
 * @brief   按注册表索引获取设备
 * @param   [in] index: 索引
 * @retval  设备指针；索引无效或该槽为空返回 NULL
 */
ir_remote_dev_t *ir_remote_registry_get_by_index(uint8_t index);

#endif /* IR_REMOTE_H */
