/**
 * @file    bsp_dwt.h
 * @brief   DWT 周期计数器补充定义
 *
 * 工程自带的 CMSIS core_cm3.h（旧版 v3.x）未提供 DWT（Data Watchpoint and
 * Trace）单元定义（只有 CoreDebug / ITM）。本文件补充最小可用定义
 * （CYCCNT / CTRL），供：
 *   - bsp_system.c  : DWT 周期计数 → 毫秒 tick（bsp_system_get_tick_ms）
 *   - bsp_delay.c   : DWT 微秒 spin-wait 延时（bsp_delay_us）
 *
 * 若所用 CMSIS 已定义 DWT，则整段跳过，避免重复定义。
 */

#ifndef BSP_DWT_H
#define BSP_DWT_H

#include <stdint.h>

#if !defined(DWT)

/* DWT 寄存器布局（与标准 CMSIS DWT_Type 前段一致，Cortex-M3 基址 0xE0001000） */
typedef struct {
    volatile uint32_t CTRL;      /*!< 0x00 DWT Control Register              */
    volatile uint32_t CYCCNT;    /*!< 0x04 DWT Cycle Count Register          */
    volatile uint32_t CPICNT;    /*!< 0x08 CPI Count Register                */
    volatile uint32_t EXCCNT;    /*!< 0x0C Exception Overhead Count Register */
    volatile uint32_t SLEEPCNT;  /*!< 0x10 Sleep Count Register              */
    volatile uint32_t LSUCNT;    /*!< 0x14 Load/Store Unit Count Register    */
    volatile uint32_t FOLDCNT;   /*!< 0x18 Folded Instruction Count Register */
    volatile uint32_t PCSR;      /*!< 0x1C Program Counter Sample Register   */
} DWT_Type;

#define DWT_BASE  (0xE0001000UL)                  /*!< DWT Base Address (Cortex-M3) */
#define DWT       ((DWT_Type *)DWT_BASE)          /*!< DWT configuration struct     */

/* DWT Control Register Definitions */
#define DWT_CTRL_CYCCNTENA_Pos  0                 /*!< DWT CTRL: CYCCNTENA Position */
#define DWT_CTRL_CYCCNTENA_Msk  (1ul << DWT_CTRL_CYCCNTENA_Pos)  /*!< DWT CTRL: CYCCNTENA Mask */

#endif /* !defined(DWT) */

#endif /* BSP_DWT_H */
