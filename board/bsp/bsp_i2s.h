/**
 * @file    bsp_i2s.h
 * @brief   BSP 层 I2S 接口 —— 多通道 DMA 播放（主发送）
 *
 * 逻辑通道号 → 硬件 I2S / 引脚 / DMA 流（硬件绑定硬编码于 bsp_i2s.c 的 s_ch 配置表，
 * 外部只感知通道号）。
 *
 * 职责划分：引脚、复用功能、DMA 流、中断号、PLLI2S 分频表等硬件事实全部收敛在
 *   BSP 配置表，换板只改表；调用方只传通道号与音频参数。
 *
 * 当前登记通道：仅 0 号（I2S3：MCLK=PC7 / LRCK=PA15 / SCLK=PB3 / SDIN=PB5）。
 *   新增通道（如 I2S2/SPI2）只需在表中追加一项，并把 `xxx_IRQHandler` 里
 *   对应的判断补上即可。
 *
 * 时钟模型：PLLI2S 由 BSP 按目标采样率查表精确配置，MCLK 由 I2S 外设输出（256×Fs），
 *   不依赖 HAL 的近似音频频率换算。
 *
 * 使用示例：
 *   bsp_i2s_init(0);
 *   bsp_i2s_play_begin(0, 44100, 16);
 *   bsp_i2s_play_write(0, pcm, len);
 *   bsp_i2s_play_end(0);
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
 * @note    通道号 → 硬件 I2S / 引脚 / DMA 流的映射集中在 bsp_i2s.c 的 s_ch 配置表；
 *          改表后重新调用本函数即可生效：硬件（时钟 / DMA / NVIC）无条件重配，
 *          仅内核对象（DMA 完成信号量）按"已创建则复用"处理。
 *          仅当该通道占用了 JTAG 引脚（PA15/PB3/PB4）时才释放 JTAG（保留 SWD）。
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
 * @note    重复调用会按新采样率重配时钟并复位 I2S 外设（必要时先停流）。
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
