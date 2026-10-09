/**
 * @file    bsp_exti.h
 * @brief   BSP 层 EXTI 接口 —— 外部中断线边沿捕获（带 µs 级段时长）
 *
 * 与 bsp_gpio / bsp_uart 同构：外部只感知逻辑通道号
 * （board_config.h 的 BOARD_xxx_EXTI_IDX），端口 / 引脚 / 默认模式集中在
 * bsp_exti.c 的 s_ch[] 配置表，换板只改表。
 *
 * 中断模型：默认不使能中断；经 bsp_exti_set_hook() 注册回调后才使能
 * 该通道中断。回调在中断上下文报告"边沿后的电平 + 边沿前电平段的时长"。
 *
 * 边界：EXTI 通道占用的引脚归本表管理（同引脚不重复登记到 bsp_gpio 表）；
 * 一条 EXTI 线同一时刻只能绑定一个引脚（同线冲突注册返回 ERR_BUSY）。
 *
 * 用法：
 *   bsp_exti_init(0, BSP_EXTI_EDGE_BOTH);      // 配置引脚与触发沿（中断未使能）
 *   bsp_exti_set_hook(0, on_edge, arg);        // 注册回调，使能中断
 *   ...
 *   bsp_exti_set_hook(0, NULL, NULL);          // 注销，关闭中断
 */

#ifndef BSP_EXTI_H
#define BSP_EXTI_H

#include <stdint.h>

/** @brief 边沿触发方式 */
typedef enum {
    BSP_EXTI_EDGE_RISING  = 0x1u,  /**< 上升沿 */
    BSP_EXTI_EDGE_FALLING = 0x2u,  /**< 下降沿 */
    BSP_EXTI_EDGE_BOTH    = 0x3u,  /**< 上升沿 + 下降沿 */
} bsp_exti_edge_t;

/**
 * @brief   边沿事件回调（中断上下文执行，须简短、禁止阻塞）
 * @param   [in] idx:         逻辑通道号
 * @param   [in] level:       边沿后的新电平（0=低 1=高）
 * @param   [in] duration_us: 边沿前电平的持续时长（µs，即两次边沿的间隔）
 * @param   [in] arg:         注册时透传的参数
 */
typedef void (*bsp_exti_hook_t)(uint8_t idx, uint8_t level,
                                uint32_t duration_us, void *arg);

/**
 * @brief   初始化指定通道（引脚模式 + EXTI 触发配置），中断不使能
 * @param   [in] idx:  逻辑通道号（board_config.h 的 BOARD_xxx_EXTI_IDX）
 * @param   [in] edge: 边沿触发方式（BSP_EXTI_EDGE_RISING / FALLING / BOTH）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞 / edge 非法
 * @note    中断在 bsp_exti_set_hook() 注册回调后才使能；重复调用可重配触发沿
 */
int bsp_exti_init(uint8_t idx, bsp_exti_edge_t edge);

/**
 * @brief   注册 / 注销边沿回调（注册后使能该通道中断）
 * @param   [in] idx:  逻辑通道号
 * @param   [in] hook: 回调函数（NULL=注销并关闭该通道中断）
 * @param   [in] arg:  回调透传参数
 * @retval  ERR_OK        成功
 * @retval  ERR_PARAM     无效通道号 / 空洞
 * @retval  ERR_NOT_READY 通道未初始化（须先 bsp_exti_init）
 * @retval  ERR_BUSY      同一 EXTI 线的其他通道已注册
 * @note    时长基准为 DWT 周期计数（依赖 bsp_system_init 已使能 DWT）；
 *          回调在中断上下文执行，须简短、禁止阻塞
 */
int bsp_exti_set_hook(uint8_t idx, bsp_exti_hook_t hook, void *arg);

#endif /* BSP_EXTI_H */
