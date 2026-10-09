/**
 * @file    ir_nec.h
 * @brief   NEC 红外遥控协议解码器 —— 电平段序列 → 完整帧
 *
 * 设计模式：
 *   - 纯软件状态机：喂入"电平段（电平 + 时长）"序列，输出完整帧
 *   - 无硬件 / OS 依赖，可独立移植与单元测试
 *
 * 使用示例：
 *   ir_nec_dec_t   dec;
 *   ir_nec_frame_t frame;
 *
 *   ir_nec_reset(&dec);
 *   // 每次信号边沿调用一次（段电平 + 段时长由边沿捕获层提供）：
 *   if (ir_nec_feed(&dec, 0, 9000, &frame) == ERR_OK) {
 *       // frame.addr / frame.cmd / frame.repeat
 *   }
 */

#ifndef IR_NEC_H
#define IR_NEC_H

#include <stdint.h>
#include "error_code.h"

/** @brief 解码输出帧 */
typedef struct {
    uint8_t addr;    /**< 地址码（8bit） */
    uint8_t cmd;     /**< 命令码（8bit） */
    uint8_t repeat;  /**< 1=重复帧（长按连发，addr/cmd 沿用上一帧键码） */
} ir_nec_frame_t;

/** @brief 解码器上下文 */
typedef struct {
    uint8_t  state;      /**< 状态机状态（内部使用） */
    uint8_t  bit_cnt;    /**< 已接收载荷位数（0~32） */
    uint32_t data;       /**< 组装中的 32 位载荷（A + ~A + C + ~C，LSB 优先） */
    uint8_t  last_addr;  /**< 上一帧地址（重复帧沿用） */
    uint8_t  last_cmd;   /**< 上一帧命令（重复帧沿用） */
    uint32_t frames;     /**< 成功帧计数（含重复帧） */
    uint32_t errors;     /**< 错帧计数（帧内异常丢弃） */
} ir_nec_dec_t;

/**
 * @brief   复位解码器（状态机与统计清零）
 * @param   [in] dec: 解码器上下文
 * @retval  无
 */
void ir_nec_reset(ir_nec_dec_t *dec);

/**
 * @brief   喂入一个电平段
 * @param   [in]  dec:      解码器上下文
 * @param   [in]  level:    段电平（0=低段，1=高段）
 * @param   [in]  width_us: 段持续时长（µs）
 * @param   [out] out:      输出帧（可为 NULL；仅在返回 ERR_OK 时有效）
 * @retval  ERR_OK    成功产出一帧
 * @retval  ERR_EMPTY 尚无完整帧（继续喂入）
 * @retval  ERR_PARAM 参数无效（dec 为空）
 * @note    每检测到一次信号边沿调用一次；时间窗口按 NEC 标准预留容差，
 *          非标遥控器可在 ir_nec.c 顶部调整窗口宏
 */
int ir_nec_feed(ir_nec_dec_t *dec, uint8_t level, uint32_t width_us,
                ir_nec_frame_t *out);

#endif /* IR_NEC_H */
