/**
 * @file    bsp_uart.h
 * @brief   BSP 层 UART 接口 —— 多通道收发（轮询 / 中断回调两种接收模型）
 *
 * 逻辑通道号 → 硬件串口（硬件绑定硬编码于 bsp_uart.c，外部只感知通道号）
 *
 * 职责划分：引脚 / 时钟 / 中断 / 波特率等硬件事实全部硬编码在 BSP 配置表，
 *   换板只改表；调用方只传通道号。
 *
 * 当前登记通道：仅 0 号（USART1，日志 / SHELL 共用），其余通道随驱动移植再登记。
 *
 * 接收模型：
 *   - 默认轮询：bsp_uart_recv() 阻塞等 RXNE，按调用方时序收包；
 *   - 中断消费：bsp_uart_set_rx_hook() 注册回调，每收一个字节在 ISR 上下文回调。
 *
 * 使用示例：
 *   bsp_uart_init(0);                            // 轮询接收通道
 *   bsp_uart_recv(0, buf, size, 100);
 *
 *   bsp_uart_init(0);                            // 中断回调接收通道
 *   bsp_uart_set_rx_hook(0, on_uart_rx, NULL);   // on_uart_rx 每字节在 ISR 回调
 */

#ifndef BSP_UART_H
#define BSP_UART_H

#include <stdint.h>

/**
 * @brief   初始化指定逻辑通道对应的硬件串口（时钟/GPIO/USART/NVIC）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK    成功
 * @retval  ERR_PARAM 无效通道号 / 空洞 / 波特率为 0
 * @note    通道号 → 硬件串口/引脚/波特率的映射集中在 bsp_uart.c 的 s_ch 配置表
 *          （波特率硬编码于表项）；改表后重新调用本函数即可生效（幂等）。
 *          RXNE 中断仅在调用 bsp_uart_set_rx_hook() 注册回调后使能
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
 * @brief   串口发送
 * @param   [in] idx:        串口通道号
 * @param   [in] data:       发送数据缓冲区
 * @param   [in] size:       发送字节数
 * @param   [in] timeout_ms: 整包发送超时（ms，超时来源 = HAL_GetTick 的 DWT 毫秒 tick）
 * @retval  ERR_OK      成功
 * @retval  ERR_TIMEOUT 等待超时
 * @retval  ERR_PARAM   无效通道号 / 空洞 / 空指针
 */
int bsp_uart_send(uint8_t idx, const uint8_t *data, uint16_t size,
                  uint32_t timeout_ms);

/**
 * @brief   串口接收
 * @param   [in]  idx:        串口通道号
 * @param   [out] data:       接收数据缓冲区
 * @param   [in]  size:       期望接收字节数
 * @param   [in]  timeout_ms: 整包接收超时（ms，超时来源 = HAL_GetTick 的 DWT 毫秒 tick）
 * @retval  ERR_OK      收齐 size 字节
 * @retval  ERR_TIMEOUT 等待超时
 * @retval  ERR_PARAM   无效通道号 / 空洞 / 空指针
 */
int bsp_uart_recv(uint8_t idx, uint8_t *data, uint16_t size,
                  uint32_t timeout_ms);

/** UART 通道接收回调（ISR 上下文，可一次交付多字节；中断模式 len 恒为 1，DMA 模式为一批字节数） */
typedef void (*bsp_uart_rx_hook_t)(void *arg, const uint8_t *data, uint16_t len);

/**
 * @brief   注册 / 注销指定通道的接收回调（中断上下文交付，长度见回调说明）
 * @param   [in] idx:  串口通道号
 * @param   [in] hook: 回调函数（NULL=注销；未注册回调的通道不使能 RXNE 中断）
 * @param   [in] arg:  回调透传参数
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @note    与 bsp_uart_recv() 二选一：已注册回调的通道勿再调用轮询接收，
 *          未注册的通道可安全使用轮询接收（两者互不抢数据）。
 */
int bsp_uart_set_rx_hook(uint8_t idx, bsp_uart_rx_hook_t hook, void *arg);

#endif
