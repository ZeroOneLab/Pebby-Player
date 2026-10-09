/**
 * @file    bsp_spi.h
 * @brief   BSP 层 SPI 接口 —— 逻辑通道 + 配置表（硬件事实）
 *
 * 与 bsp_uart / bsp_pwm 同构：外部只感知逻辑通道号（board_config.h 的 BOARD_xxx_CH），
 * SPI 外设 / 引脚 / 频率 / 模式 集中在 bsp_spi.c 的 s_ch[] 配置表，换板只改表；
 * SPI1 重映射由表内引脚组自动判断，不单独配置。
 * 表项支持无 MISO 通道（miso_port=NULL，用于单向写设备，MISO 引脚留作他用）。
 *
 * 时钟频率与工作模式（CPOL/CPHA）为通道级固定配置，硬编码于 s_ch[] 表项；
 * 片选（CS）属于“器件选择”而非“SPI 外设”，由调用方经 bsp_gpio 控制，不入本层。
 */

#ifndef BSP_SPI_H
#define BSP_SPI_H

#include <stdint.h>

/**
 * @brief   初始化 SPI 外设（时钟 + 重映射 + GPIO + 主机模式）
 * @param   [in] idx: SPI 逻辑通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 空洞 / 模式无效 / 频率不可表示
 * @note    频率与模式（CPOL/CPHA）为通道级固定配置，硬编码于 s_ch[] 表项；
 *          改表后重新调用本函数即可生效
 */
int bsp_spi_init(uint8_t idx);

/**
 * @brief   SPI 全双工收发（阻塞轮询）
 * @param   [in]  idx: SPI 逻辑通道号
 * @param   [in]  tx: 发送数据（可为 NULL，发送 0xFF）
 * @param   [out] rx: 接收缓冲区（可为 NULL，丢弃接收）
 * @param   [in]  len: 字节数
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 空洞
 */
int bsp_spi_transfer(uint8_t idx, const uint8_t *tx, uint8_t *rx, uint16_t len);

#endif /* BSP_SPI_H */
