/**
 * @file    bsp_sdio.h
 * @brief   BSP 层 SDIO 接口 —— SD 卡总线与卡对象
 *
 * 与 bsp_i2s / bsp_uart 同构：外部只感知逻辑通道号，外设 / 引脚 / 复用功能 /
 * 时钟 / 线宽策略集中在 bsp_sdio.c 的 s_ch[] 配置表，换板只改表。
 *
 * 职责边界：本层提供引脚 / 复位 / 总线时钟 / 线宽 / 卡识别 / 数据块读写；
 *   命令级协议（CMD0/CMD8/ACMD41/CMD2/CMD3/CMD9/CMD7/ACMD6 等）由 HAL_SD 完成，
 *   故本层不暴露“发任意命令”的原语。
 *
 * 使用示例：
 *   bsp_sdio_init(BOARD_SD_0_SDIO_CH);                 // 复位 + 时钟 + 卡识别
 *   bsp_sdio_get_bus_wide(ch, &wide);                  // 查板级支持的线宽
 *   if (wide >= BSP_SDIO_BUS_4B)
 *       bsp_sdio_set_bus_wide(ch, BSP_SDIO_BUS_4B);    // 切 4 线
 *   bsp_sdio_read_blocks(ch, buf, lba, 1, 500);        // 单块读
 */

#ifndef BSP_SDIO_H
#define BSP_SDIO_H

#include <stdint.h>

/* ================================================================
 *  总线宽度
 * ================================================================ */

#define BSP_SDIO_BUS_1B  0u  /**< 1-bit 总线 */
#define BSP_SDIO_BUS_4B  1u  /**< 4-bit 总线 */

/* ================================================================
 *  接口
 * ================================================================ */

/**
 * @brief   初始化指定通道并完成卡识别
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK           成功（卡已进入 Transfer 态，可按块读写）
 * @retval  ERR_PARAM        无效通道号 / 空洞
 * @retval  ERR_NOT_READY    无卡或卡无响应
 * @retval  ERR_NOT_SUPPORT  卡块长非 512 字节
 * @note    结束后总线为 1-bit 识别线宽；需要 4 线的板应另行调用 bsp_sdio_set_bus_wide()。
 */
int bsp_sdio_init(uint8_t idx);

/**
 * @brief   去初始化：关 SDIO 电源与总线时钟
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 空洞
 * @note    引脚的端口时钟保持开启（与 bsp_gpio 的“只开不关”约定一致）。
 */
int bsp_sdio_deinit(uint8_t idx);

/**
 * @brief   设置总线时钟
 * @param   [in]  idx:       逻辑通道号
 * @param   [in]  freq_hz:   目标物理频率（Hz）
 * @param   [out] actual_hz: 实际频率（分频为离散档位，可回传；可为 NULL）
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 频率为 0
 * @note    SDIO_CK = SDIOCLK / (2*div + 2)，向上取整保证不超过目标频率，
 *          最高档为 SDIOCLK/2；SDIOCLK 由 RCC 的 PLL 参数推导，随晶振自动跟随。
 */
int bsp_sdio_set_clock(uint8_t idx, uint32_t freq_hz, uint32_t *actual_hz);

/**
 * @brief   设置总线宽度（含对卡的线宽通知）
 * @param   [in] idx:  逻辑通道号
 * @param   [in] mode: BSP_SDIO_BUS_1B / BSP_SDIO_BUS_4B
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 模式无效 / 卡不在 Transfer 态
 * @retval  ERR_IO     卡侧线宽切换失败
 */
int bsp_sdio_set_bus_wide(uint8_t idx, uint8_t mode);

/**
 * @brief   查询板级支持的总线宽度
 * @param   [in]  idx:  逻辑通道号
 * @param   [out] mode: 宽度（BSP_SDIO_BUS_1B / BSP_SDIO_BUS_4B）
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 输出指针为空
 * @note    识别阶段恒为 1 线且不改变本值，调用方据此决定是否切换线宽。
 */
int bsp_sdio_get_bus_wide(uint8_t idx, uint8_t *mode);

/**
 * @brief   查询卡容量
 * @param   [in]  idx:         逻辑通道号
 * @param   [out] block_count: 总块数（可为 NULL）
 * @param   [out] block_size:  块大小（字节，可为 NULL）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      无效通道号 / 两个输出指针都为空
 * @retval  ERR_NOT_READY  卡未识别
 */
int bsp_sdio_get_info(uint8_t idx, uint32_t *block_count, uint32_t *block_size);

/**
 * @brief   读数据块（同步阻塞）
 * @param   [in]  idx:        逻辑通道号
 * @param   [out] buf:        数据缓冲区
 * @param   [in]  lba:        起始块地址（块单位）
 * @param   [in]  block_cnt:  块数量（0 视为成功且不动作）
 * @param   [in]  timeout_ms: 单次传输超时（ms）
 * @retval  ERR_OK           成功
 * @retval  ERR_PARAM        无效通道号 / 空指针 / 卡未识别
 * @retval  ERR_BUSY         卡不在 Transfer 态
 * @retval  ERR_RANGE        起始块 + 块数超出卡容量
 * @retval  ERR_TIMEOUT      传输超时
 * @retval  ERR_CRC          命令 / 数据 CRC 校验失败
 * @retval  ERR_OVERFLOW     FIFO 溢出
 * @retval  ERR_IO           其它 I/O 错误
 * @note    仅任务上下文可用；传输窗口内关中断（RX FIFO 仅 128 字节，
 *          须 CPU 及时搬空），关中断时长与块数成正比，单块 512B @12MHz 4-bit 约 85µs。
 */
int bsp_sdio_read_blocks(uint8_t idx, uint8_t *buf, uint32_t lba,
                         uint32_t block_cnt, uint32_t timeout_ms);

/**
 * @brief   写数据块（同步阻塞）
 * @param   [in] idx:        逻辑通道号
 * @param   [in] buf:        数据缓冲区
 * @param   [in] lba:        起始块地址（块单位）
 * @param   [in] block_cnt:  块数量（0 视为成功且不动作）
 * @param   [in] timeout_ms: 单次传输超时（ms）
 * @retval  ERR_OK           成功（返回时卡已完成编程）
 * @retval  ERR_PARAM        无效通道号 / 空指针 / 卡未识别
 * @retval  ERR_BUSY         卡不在 Transfer 态
 * @retval  ERR_RANGE        起始块 + 块数超出卡容量
 * @retval  ERR_TIMEOUT      传输超时
 * @retval  ERR_CRC          命令 / 数据 CRC 校验失败
 * @retval  ERR_OVERFLOW     FIFO 下溢
 * @retval  ERR_IO           其它 I/O 错误
 * @note    仅任务上下文可用。
 */
int bsp_sdio_write_blocks(uint8_t idx, const uint8_t *buf, uint32_t lba,
                          uint32_t block_cnt, uint32_t timeout_ms);

#endif /* BSP_SDIO_H */
