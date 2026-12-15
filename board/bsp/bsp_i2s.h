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

/** @brief 指定采样率和位宽的 DMA 正在正常供数时返回 1。 */
uint8_t bsp_i2s_play_is_running_at(uint8_t idx, uint32_t freq_hz, uint8_t bits);

/**
 * @brief   配置采样率并启动循环 DMA（空闲发送零帧）
 * @param   [in] idx:     逻辑通道号
 * @param   [in] freq_hz: 目标采样率（Hz），如 44100 / 48000
 * @param   [in] bits:    位宽（16 或 24）
 * @retval  ERR_OK          成功
 * @retval  ERR_PARAM       无效通道号 / 空洞 / 未初始化
 * @retval  ERR_NOT_SUPPORT 分频表未收录该采样率
 * @retval  ERR_TIMEOUT     PLLI2S 锁定或 DMA 首次传输超时
 * @retval  ERR_IO          初始化或启动 DMA 失败
 * @note    采样率与位宽未变时复用正在运行的 DMA；变化时先停流再重配。
 */
int bsp_i2s_play_begin(uint8_t idx, uint32_t freq_hz, uint8_t bits);

/**
 * @brief   静音并排空后按原位宽换钟，期间临时用 TIM3_CH2 输出 MCLK。
 * @retval  ERR_NOT_SUPPORT 目标采样率或临时 MCLK 不可用，原时钟未改动
 * @retval  ERR_NOT_READY   原 DMA 未运行或已报错
 * @retval  ERR_BUSY        仍有待播 PCM
 * @note    仅用于板上 I2S3，调用方串行控制输出。启动错误同 bsp_i2s_play_begin。
 */
int bsp_i2s_play_reclock(uint8_t idx, uint32_t freq_hz);

/** 在已静音且排空的 I2S3 上用 TIM3 保持 MCLK，暂停 DMA 和 PLLI2S。
 *  必须与 begin/end 串行。begin 恢复传输，end 释放临时时钟。 */
int bsp_i2s_play_hold_mclk(uint8_t idx);

/**
 * @brief   提交一块 PCM 到两块 DMA 输出队列
 * @param   [in] idx: 逻辑通道号
 * @param   [in] pcm: PCM 数据指针
 * @param   [in] len: 字节数，须为 4 的倍数，DMA 半字数不能超过 UINT16_MAX
 * @retval  ERR_OK      已提交，PCM 可能仍被异步引用
 * @retval  ERR_PARAM   通道、指针、对齐或长度无效
 * @retval  ERR_BUSY    队列已满
 * @retval  ERR_IO      DMA 启动或传输失败
 * @note    PCM 为半字对齐的 16-bit 双声道交错数据，最多同时持有两块指针。
 *          单一任务生产者改写下一块前须 wait_writable；完成 ISR 接续下一块。
 *          返回失败不表示此前提交的 PCM 已释放。
 */
int bsp_i2s_play_write(uint8_t idx, const uint8_t *pcm, uint32_t len);

/**
 * @brief   等待下一块循环使用的 PCM 可改写
 * @param   [in] idx:          逻辑通道号
 * @param   [in] buffer_count: 调用方的 PCM 缓冲数量，取 1 或 2
 * @param   [in] timeout_ms:   最大等待时间（毫秒）
 * @retval  ERR_OK            下一块 PCM 已释放
 * @retval  ERR_PARAM         通道或缓冲数量无效
 * @retval  ERR_TIMEOUT       等待超时
 * @retval  ERR_IO            DMA 传输失败
 * @note    仅限任务上下文。单缓冲等待队列排空，双缓冲允许保留最近提交的一块。
 */
int bsp_i2s_play_wait_writable(uint8_t idx, uint8_t buffer_count, uint32_t timeout_ms);

/**
 * @brief   等待当前 DMA 发送完成
 * @param   [in] idx: 逻辑通道号
 * @param   [in] timeout_ms: 最大等待时间（毫秒）
 * @retval  ERR_OK       发送完成或无待发送数据
 * @retval  ERR_PARAM    无效通道号
 * @retval  ERR_TIMEOUT  等待超时
 * @retval  ERR_IO       DMA 传输失败
 * @note    成功后此前提交的 PCM 全部输出，循环 DMA 继续发送零帧。
 *          超时或失败不能据此复用缓冲。
 */
int bsp_i2s_play_wait(uint8_t idx, uint32_t timeout_ms);

/**
 * @brief   停止播放并关闭 I2S 外设
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 空洞
 */
int bsp_i2s_play_end(uint8_t idx);

/**
 * @brief   读取 DMA 输出队列的断流统计
 * @param   [in] idx: 已初始化的逻辑通道
 * @param   [out] count: 断流次数
 * @param   [out] max_ms: 最长断流时长（ms）
 * @param   [in] reset: 非零时返回清零前的值，并重新开始统计
 * @retval  ERR_OK 已读取统计
 * @retval  ERR_PARAM 通道或输出指针无效
 * @note    仅限任务上下文。重新配置、关闭 I2S 或显式清零时重置统计。
 */
int bsp_i2s_play_gaps(uint8_t idx, uint32_t *count, uint32_t *max_ms, uint8_t reset);

#endif
