/**
 * @file    bsp_i2s.h
 * @brief   BSP 层 I2S 接口 —— 逻辑通道 DMA 播放
 *
 * 提供通道初始化、播放参数配置、PCM 数据提交和发送完成等待。
 * 调用方使用逻辑通道号与音频参数，硬件引脚、时钟和 DMA 配置由实现管理。
 */

#ifndef BSP_I2S_H
#define BSP_I2S_H

#include <stdint.h>

/**
 * @brief   初始化指定 I2S 通道（时钟 / GPIO / DMA / NVIC / 内部信号量）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @retval  ERR_NO_MEM   DMA 完成信号量创建失败
 * @retval  ERR_IO       DMA 初始化失败
 * @note    重复调用会重新配置硬件；已创建的 DMA 完成信号量会复用。
 */
int bsp_i2s_init(uint8_t idx);

/**
 * @brief   配置采样率并启动播放（PLLI2S + I2SPR 由分频表精确写入）
 * @param   [in] idx:     逻辑通道号
 * @param   [in] freq_hz: 目标采样率（Hz），如 44100 / 48000
 * @param   [in] bits:    位宽（16 或 24）
 * @retval  ERR_OK          成功
 * @retval  ERR_PARAM       无效通道号 / 空洞 / 未初始化
 * @retval  ERR_NOT_SUPPORT 分频表未收录该采样率
 * @retval  ERR_TIMEOUT     PLLI2S 锁定超时
 * @note    采样率与位宽未变时复用已有时钟，不重启 PLL；变化时才先停流再重配。
 */
int bsp_i2s_play_begin(uint8_t idx, uint32_t freq_hz, uint8_t bits);

/**
 * @brief   通过 DMA 发送一段 PCM 数据（16bit 立体声交错）
 * @param   [in] idx: 逻辑通道号
 * @param   [in] pcm: PCM 数据指针
 * @param   [in] len: 字节数
 * @retval  ERR_OK      成功启动 DMA
 * @retval  ERR_PARAM   无效通道号 / 空洞 / 空指针 / 长度为 0
 * @retval  ERR_IO      等待上一次传输完成超时，或 DMA 启动失败
 * @note    首帧立即启动；后续调用阻塞等待上一次 DMA 传输完成（信号量，超时 200ms）
 *          后才启动，保证数据不被覆盖。调用方应在任务上下文使用（含阻塞等待）。
 */
int bsp_i2s_play_write(uint8_t idx, const uint8_t *pcm, uint32_t len);

/**
 * @brief   等待当前 DMA 发送完成
 * @param   [in] idx: 逻辑通道号
 * @param   [in] timeout_ms: 最大等待时间（毫秒）
 * @retval  ERR_OK       发送完成或无待发送数据
 * @retval  ERR_PARAM    无效通道号
 * @retval  ERR_TIMEOUT  等待超时
 */
int bsp_i2s_play_wait(uint8_t idx, uint32_t timeout_ms);

/**
 * @brief   停止播放并关闭 I2S 外设
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 空洞
 */
int bsp_i2s_play_end(uint8_t idx);

#endif
