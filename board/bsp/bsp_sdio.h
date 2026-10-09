/**
 * @file    bsp_sdio.h
 * @brief   BSP 层 SDIO 接口（STM32F103 / 标准外设库）—— 总线传输原语
 *
 * 与 bsp_spi / bsp_uart 同构：外部只感知逻辑通道号，外设 / 引脚 / 时钟 /
 * 分频 集中在 bsp_sdio.c 内部。
 *
 * 本层只提供 SDIO 总线物理收发原语（命令收发 / 数据搬移 / 时钟 / 位宽），
 * 不感知设备协议；设备协议由驱动层实现。
 *
 * 使用示例：
 *   bsp_sdio_init(BOARD_SD_0_SDIO_CH);
 *   bsp_sdio_send_cmd(ch, 7, rca << 16, BSP_SDIO_RESP_SHORT, resp, 200); // 纯命令
 *   bsp_sdio_block_read(ch, 17, addr, buf, 512, 512, 1000);              // 块读
 *   bsp_sdio_block_write(ch, 24, addr, buf, 512, 512, 1000);             // 块写
 *
 * 时钟：SDIO_CK = HCLK / (2*(ClockDiv+1))，HCLK = 系统主频。
 *       调用方只传“目标物理频率（Hz）”，分频计算在本层内部完成。
 */

#ifndef BSP_SDIO_H
#define BSP_SDIO_H

#include <stdint.h>
#include "error_code.h"

/* ================================================================
 *  响应类型
 * ================================================================ */

#define BSP_SDIO_RESP_NONE   0u  /**< 无响应 */
#define BSP_SDIO_RESP_SHORT  1u  /**< 短响应（48 位，含 CRC，占 RESP1） */
#define BSP_SDIO_RESP_LONG   2u  /**< 长响应（136 位，含 CRC，占 RESP1~4） */
#define BSP_SDIO_RESP_R3     3u  /**< 短响应（48 位，无有效 CRC，不检查 CRC） */

/* ================================================================
 *  总线宽度
 * ================================================================ */

#define BSP_SDIO_BUS_1B  0u  /**< 1-bit 总线 */
#define BSP_SDIO_BUS_4B  1u  /**< 4-bit 总线 */
#define BSP_SDIO_BUS_8B  2u  /**< 8-bit 总线 */

/* ================================================================
 *  接口
 * ================================================================ */

/**
 * @brief   初始化 SDIO 外设（时钟 + GPIO + 上电 + 默认低速）
 * @param   [in] channel: SDIO 通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效
 * @note    不含任何卡识别；默认时钟 = board_config.h 的 BOARD_SD_0_SDIO_CLK_INIT_HZ
 */
int bsp_sdio_init(uint8_t channel);

/**
 * @brief   去初始化 SDIO 外设
 * @param   [in] channel: SDIO 通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效
 */
int bsp_sdio_deinit(uint8_t channel);

/**
 * @brief   设置 SDIO 时钟频率
 * @param   [in]  channel:   SDIO 通道号
 * @param   [in]  freq_hz:   目标物理频率（Hz），分频由本层按系统主频换算
 * @param   [out] actual_hz: 实际频率（分频为离散档位，可回传；可为 NULL）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 频率为 0
 * @note    SDIO_CK = HCLK / (2*(div+1))，向上取整保证不超过目标频率
 */
int bsp_sdio_set_clock(uint8_t channel, uint32_t freq_hz, uint32_t *actual_hz);

/**
 * @brief   运行期切换 SDIO 总线宽度
 * @param   [in] channel: SDIO 通道号
 * @param   [in] mode:    BSP_SDIO_BUS_1B / BSP_SDIO_BUS_4B
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 模式无效
 */
int bsp_sdio_set_bus_wide(uint8_t channel, uint8_t mode);

/**
 * @brief   查询本板目标总线宽度（板级硬件事实，由通道配置表 bus_wide 决定）
 * @param   [in]  channel: SDIO 通道号
 * @param   [out] mode:    总线宽度（BSP_SDIO_BUS_1B / BSP_SDIO_BUS_4B）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 输出指针为空
 * @note    总线宽度为板级硬件属性（数据线数量），上层按需查询。
 */
int bsp_sdio_get_bus_wide(uint8_t channel, uint8_t *mode);

/**
 * @brief   发送一条命令并等待响应（阻塞轮询）
 * @param   [in]  channel:   SDIO 通道号
 * @param   [in]  cmd:       命令索引（CMD0~CMD63）
 * @param   [in]  arg:       命令参数
 * @param   [in]  resp_type: BSP_SDIO_RESP_NONE / SHORT / LONG
 * @param   [out] resp:      响应寄存器数组（NONE 可传 NULL；SHORT 用 [0]；LONG 用 [0..3]）
 * @param   [in]  timeout_ms: 超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效
 * @retval  ERR_TIMEOUT  命令超时
 * @retval  ERR_IO       命令 CRC 错误
 */
int bsp_sdio_send_cmd(uint8_t channel, uint8_t cmd, uint32_t arg,
                      uint8_t resp_type, uint32_t resp[4], uint32_t timeout_ms);

/**
 * @brief   块读：数据路径使能(DPSM) → 发读命令 → 搬出 FIFO，全程关中断。
 *          数据路径必须先于命令使能（CMD 后卡即推数据），本函数封装该硬件顺序，
 *          调用方无需（也不应）拆开调用。
 * @param   [in]  channel:    SDIO 通道号
 * @param   [in]  cmd:        读命令索引（如 SD CMD17 单块 / CMD18 多块）
 * @param   [in]  arg:        命令参数（块地址）
 * @param   [out] buf:        数据缓冲区（需 4 字节对齐）
 * @param   [in]  len:        数据长度（字节，须为 4 的倍数）
 * @param   [in]  block_size: 块大小（字节，如 512），用于 DPSM 块配置
 * @param   [in]  timeout_ms: 超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 参数无效
 * @retval  ERR_TIMEOUT  命令/数据超时
 * @retval  ERR_IO       数据 CRC / 接收溢出错误
 */
int bsp_sdio_block_read(uint8_t channel, uint8_t cmd, uint32_t arg,
                        uint8_t *buf, uint32_t len, uint32_t block_size,
                        uint32_t timeout_ms);

/**
 * @brief   块写：数据路径使能(DPSM) → 发写命令 → 填入 FIFO，全程关中断。
 * @param   [in] channel:    SDIO 通道号
 * @param   [in] cmd:        写命令索引（如 SD CMD24 单块 / CMD25 多块）
 * @param   [in] arg:        命令参数（块地址）
 * @param   [in] buf:        数据缓冲区（需 4 字节对齐）
 * @param   [in] len:        数据长度（字节，须为 4 的倍数）
 * @param   [in] block_size: 块大小（字节，如 512），用于 DPSM 块配置
 * @param   [in] timeout_ms: 超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    通道无效 / 参数无效
 * @retval  ERR_TIMEOUT  命令/数据超时
 * @retval  ERR_IO       发送下溢错误
 */
int bsp_sdio_block_write(uint8_t channel, uint8_t cmd, uint32_t arg,
                         const uint8_t *buf, uint32_t len, uint32_t block_size,
                         uint32_t timeout_ms);

#endif /* BSP_SDIO_H */
