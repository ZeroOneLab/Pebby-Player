/**
 * @file    bsp_spi.h
 * @brief   BSP 层 SPI 接口 —— 逻辑通道发送与收发
 *
 * 通道配置定义硬件绑定、目标频率与工作模式；实际频率可通过接口回读。
 * 支持全双工收发与单线只发送，具体能力由通道配置决定。
 * 本接口不管理设备片选。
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
 * @note    目标频率与模式（CPOL/CPHA）由通道配置定义，重复调用会重新配置硬件。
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
