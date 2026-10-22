/**
 * @file    bsp_uart.h
 * @brief   BSP 层 UART 接口 —— 多通道收发（轮询 / 中断回调两种接收模型）
 *
 * 通过逻辑通道号访问串口；引脚、时钟、中断和波特率由通道配置定义。
 *
 * 接收模型：
 *   - 默认轮询：bsp_uart_recv() 阻塞等 RXNE，按调用方时序收包；
 *   - 中断消费：bsp_uart_set_rx_hook() 注册回调，每收一个字节在 ISR 上下文回调。
 *
 * 上下文约定：
 *   - bsp_uart_init() / bsp_uart_send() / bsp_uart_recv() 只在调度器启动后的任务上下文调用；
 *   - ISR、启动失败、HardFault、栈溢出等异常停机使用 bsp_uart_send_raw()。
 *
 * 使用示例：
 *   // 调度器启动后，任务上下文
 *   bsp_uart_init(idx);
 *   bsp_uart_recv(idx, buf, size, 100);
 *
 *   bsp_uart_init(idx);
 *   bsp_uart_set_rx_hook(idx, on_uart_rx, NULL);   // on_uart_rx 每字节在 ISR 回调
 */

#ifndef BSP_UART_H
#define BSP_UART_H

#include <stdint.h>

/**
 * @brief   初始化指定逻辑通道对应的硬件串口（时钟/GPIO/USART/NVIC）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK     成功，普通发送可用
 * @retval  ERR_NO_MEM 硬件已初始化，但 TX 互斥锁创建失败；普通发送不可用，raw 发送仍可用
 * @retval  ERR_FAIL   HAL 串口初始化失败
 * @retval  ERR_PARAM  无效通道号 / 空洞 / 波特率为 0
 * @note    正常初始化在调度器启动后的任务上下文调用；bsp_system_boot_fail() 可在
 *          调度器启动前调用，仅为 raw 故障输出准备硬件与 TX 锁，之后不进入普通收发。
 *          通道号 → 硬件串口/引脚/波特率的映射集中在 bsp_uart.c 的 s_ch 配置表；
 *          重复调用会重新应用表配置，但不会重建 TX 锁，不要在收发过程中调用。
 *          RXNE 中断仅在调用 bsp_uart_set_rx_hook() 注册回调后使能。
 */
int bsp_uart_init(uint8_t idx);

/**
 * @brief   读取指定通道的波特率
 * @param   [in]  idx:      串口通道号
 * @param   [out] out_baud: 波特率（bps）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞 / 输出指针为空
 */
int bsp_uart_get_baud(uint8_t idx, uint32_t *out_baud);

/**
 * @brief   串口发送（任务上下文，内部使用 os_svc TX 锁）
 * @param   [in] idx:        串口通道号
 * @param   [in] data:       发送数据缓冲区
 * @param   [in] size:       发送字节数
 * @param   [in] timeout_ms: 含共享 TX 锁等待的整包超时（ms）；UINT32_MAX 为永久等待
 * @retval  ERR_OK            成功
 * @retval  ERR_TIMEOUT       等待 TX 锁或 HAL 发送超时
 * @retval  ERR_BUSY          HAL 发送忙
 * @retval  ERR_IO            HAL 发送错误
 * @retval  ERR_NO_MEM        通道已初始化，但 TX 锁创建失败
 * @retval  ERR_PARAM         无效参数
 * @retval  ERR_NOT_READY     通道未初始化
 * @retval  ERR_WRONG_CONTEXT 中断上下文调用
 * @note    只在调度器启动后的任务上下文调用；不要在挂起调度或临界区中调用。
 *          本锁只保证单次 bsp_uart_send() 的原子性；整行日志、整帧 AT 的原子性
 *          由上层事务锁负责。ISR、NMI、HardFault 等异常诊断使用 bsp_uart_send_raw()。
 */
int bsp_uart_send(uint8_t idx, const uint8_t *data, uint16_t size,
                  uint32_t timeout_ms);

/**
 * @brief   串口接收（任务上下文，轮询接收）
 * @param   [in]  idx:        串口通道号
 * @param   [out] data:       接收数据缓冲区
 * @param   [in]  size:       期望接收字节数
 * @param   [in]  timeout_ms: 整包接收超时（ms，超时来源 = HAL_GetTick 的 DWT 毫秒 tick）
 * @retval  ERR_OK       收齐 size 字节
 * @retval  ERR_TIMEOUT  等待超时
 * @retval  ERR_BUSY     HAL 接收忙，或该通道已注册接收回调
 * @retval  ERR_IO       HAL 接收错误
 * @retval  ERR_PARAM    无效通道号 / 空洞 / 空指针
 * @retval  ERR_NOT_READY 通道未初始化
 * @note    与 bsp_uart_set_rx_hook() 二选一：已注册回调的通道调用本函数返回 ERR_BUSY。
 *          轮询接收与 bsp_uart_send() 不保证并发；需要全双工时使用中断回调接收。
 */
int bsp_uart_recv(uint8_t idx, uint8_t *data, uint16_t size,
                  uint32_t timeout_ms);

/**
 * @brief   原始发送：直接轮询 USART 寄存器，不使用 os_svc、HAL 状态机或毫秒时基
 * @param   [in] idx: 已配置的串口通道
 * @param   [in] data: 输出数据
 * @param   [in] size: 字节数
 * @retval  ERR_OK        已发完
 * @retval  ERR_NOT_READY 串口未使能
 * @retval  ERR_TIMEOUT   轮询次数耗尽
 * @retval  ERR_PARAM     参数无效
 * @note    每个硬件标志等待有固定次数上限，不承诺精确超时时长。
 *          只用于 BSP 内部启动失败、HardFault、栈溢出等异常停机；app/service 不得
 *          作为常规发送路径使用。可能打断正常输出，不保证消息边界。
 */
int bsp_uart_send_raw(uint8_t idx, const uint8_t *data, uint16_t size);

/** UART 通道接收回调（ISR 上下文；当前实现为中断模式，len 恒为 1） */
typedef void (*bsp_uart_rx_hook_t)(void *arg, const uint8_t *data, uint16_t len);

/**
 * @brief   注册 / 注销指定通道的接收回调（中断上下文交付）
 * @param   [in] idx:  串口通道号
 * @param   [in] hook: 回调函数（NULL=注销；未注册回调的通道不使能 RXNE 中断）
 * @param   [in] arg:  回调透传参数
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @note    与 bsp_uart_recv() 二选一：已注册回调的通道勿再调用轮询接收。
 *          hook/arg 成对更新在关中断区间内完成；仍建议在启动阶段注册一次，
 *          不要在高速接收过程中频繁切换。
 */
int bsp_uart_set_rx_hook(uint8_t idx, bsp_uart_rx_hook_t hook, void *arg);

#endif
