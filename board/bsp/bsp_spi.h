/**
 * @file    bsp_spi.h
 * @brief   BSP 层 SPI 接口 —— 逻辑通道 + 配置表（硬件事实）
 *
 * 与 bsp_uart / bsp_pwm 同构：外部只感知逻辑通道号（board_config.h 的 BOARD_xxx_SPI_IDX），
 * SPI 外设 / 引脚 / 复用号 / 频率 / 模式 集中在 bsp_spi.c 的 s_ch[] 配置表，换板只改表。
 * 表项允许无 MISO（miso_port=NULL）：该通道按单线只发送配置，MISO 引脚留作他用。
 *
 * 时钟频率与工作模式（CPOL/CPHA）为通道级固定配置，硬编码于 s_ch[] 表项；
 * 实际时钟由「不超过目标频率的最高分频档」自动推导，可用 bsp_spi_get_clock_hz() 回读。
 *
 * 片选（CS）属于“器件选择”而非“SPI 外设”，由调用方经 bsp_gpio 控制，不入本层。
 */

#ifndef BSP_SPI_H
#define BSP_SPI_H

#include <stdint.h>

/**
 * @brief   初始化 SPI 外设（时钟 + GPIO 复用 + 主机模式）
 * @param   [in] idx: SPI 逻辑通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 空洞 / 模式无效 / 频率不可表示
 * @retval  ERR_FAIL     HAL 初始化失败
 * @note    频率与模式（CPOL/CPHA）为通道级固定配置，硬编码于 s_ch[] 表项；
 *          改表后重新调用本函数即可生效（幂等）
 */
int bsp_spi_init(uint8_t idx);

/**
 * @brief   读取指定通道的实际总线时钟
 * @param   [in]  idx:     SPI 逻辑通道号
 * @param   [out] out_hz:  实际时钟频率（Hz）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 空洞 / 输出指针为空 / 尚未初始化
 */
int bsp_spi_get_clock_hz(uint8_t idx, uint32_t *out_hz);

/**
 * @brief   SPI 只发送（阻塞）
 * @param   [in] idx:        SPI 逻辑通道号
 * @param   [in] data:       发送缓冲区
 * @param   [in] size:       字节数
 * @param   [in] timeout_ms: 整包发送超时（ms，超时来源 = HAL_GetTick 的 DWT 毫秒 tick）
 * @retval  ERR_OK       成功
 * @retval  ERR_TIMEOUT  等待超时
 * @retval  ERR_PARAM    通道无效 / 空洞 / 空指针
 */
int bsp_spi_send(uint8_t idx, const uint8_t *data, uint16_t size,
                 uint32_t timeout_ms);

/**
 * @brief   SPI 全双工收发（阻塞）
 * @param   [in]  idx:        SPI 逻辑通道号
 * @param   [in]  tx:         发送缓冲区（可为 NULL，发送 0xFF）
 * @param   [out] rx:         接收缓冲区（可为 NULL，丢弃接收）
 * @param   [in]  size:       字节数
 * @param   [in]  timeout_ms: 整包超时（ms）
 * @retval  ERR_OK            成功
 * @retval  ERR_TIMEOUT       等待超时
 * @retval  ERR_PARAM         通道无效 / 空洞 / 收发缓冲区同时为空
 * @retval  ERR_NOT_SUPPORT   单线只发送通道不支持接收
 * @note    单线只发送通道（表项 miso_port=NULL）只允许 rx=NULL；
 *          片选由调用方经 bsp_gpio 在整包前后自行控制
 */
int bsp_spi_transfer(uint8_t idx, const uint8_t *tx, uint8_t *rx, uint16_t size,
                     uint32_t timeout_ms);

#endif /* BSP_SPI_H */
