/**
 * @file    bsp_sdio.h
 * @brief   BSP 层 SDIO 接口 —— SD 卡识别、总线配置与数据块读写
 *
 * 通过逻辑通道号完成初始化与同步数据块读写，时钟和线宽由通道配置定义。
 * 提供卡容量查询，不暴露任意卡命令收发接口。
 */

#ifndef BSP_SDIO_H
#define BSP_SDIO_H

#include <stdint.h>

/**
 * @brief   初始化指定通道，完成卡识别并应用通道运行配置
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK           成功（卡已进入 Transfer 态，可按块读写）
 * @retval  ERR_PARAM        无效通道号 / 通道配置无效
 * @retval  ERR_RANGE        目标时钟低于分频器可实现的最低频率
 * @retval  ERR_NO_MEM       内部同步对象创建失败
 * @retval  ERR_IO           DMA 初始化失败
 * @retval  ERR_NOT_READY    无卡或卡无响应
 * @retval  ERR_NOT_SUPPORT  卡块长非 512 字节
 * @retval  其他错误码       卡总线配置失败
 * @note    仅任务上下文可用。识别阶段使用 HAL 的低速时钟；4-bit 切换失败时
 *          尝试恢复 1-bit，恢复失败则初始化失败。成功后可直接按块读写。
 */
int bsp_sdio_init(uint8_t idx);

/**
 * @brief   去初始化：关 SDIO 电源与总线时钟
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  无效通道号 / 空洞
 * @note    反初始化后引脚的端口时钟保持开启。
 */
int bsp_sdio_deinit(uint8_t idx);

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
 * @param   [in]  timeout_ms: 每批 DMA 及卡就绪等待超时（ms）
 * @retval  ERR_OK           成功
 * @retval  ERR_PARAM        无效通道号 / 空指针 / 卡未识别
 * @retval  ERR_BUSY         卡不在 Transfer 态
 * @retval  ERR_RANGE        起始块 + 块数超出卡容量
 * @retval  ERR_TIMEOUT      传输超时
 * @retval  ERR_CRC          命令 / 数据 CRC 校验失败
 * @retval  ERR_OVERFLOW     FIFO 溢出
 * @retval  ERR_IO           其它 I/O 错误
 * @note    仅任务上下文可用；字对齐缓冲每批最多读 8 个扇区，非对齐逐扇区中转。
 *          等待完成期间不屏蔽中断，返回后不再访问缓冲区。
 */
int bsp_sdio_read_blocks(uint8_t idx, uint8_t *buf, uint32_t lba,
                         uint32_t block_cnt, uint32_t timeout_ms);

/**
 * @brief   写数据块（同步阻塞）
 * @param   [in] idx:        逻辑通道号
 * @param   [in] buf:        数据缓冲区
 * @param   [in] lba:        起始块地址（块单位）
 * @param   [in] block_cnt:  块数量（0 视为成功且不动作）
 * @param   [in] timeout_ms: 单扇区传输超时（ms）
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

/**
 * @brief   独占通道时同步轮询读块，无 RTOS 等待
 * @param   [in] idx: SDIO 逻辑通道
 * @param   [out] buf: 数据缓冲区
 * @param   [in] lba: 起始块号
 * @param   [in] block_cnt: 块数，0 不执行传输
 * @param   [in] timeout_ms: 本次传输及卡就绪等待预算（ms）
 * @retval  ERR_OK 成功；错误码同任务块接口
 * @note    允许 ISR 调用；调用者须保证无本地文件访问、DMA 或初始化并发。
 *          轮询阶段临时限制 SDIO 时钟，返回前恢复原分频；不影响任务 DMA 档位。
 *          返回前完成传输；不关闭全局中断。HAL_GetTick 必须在调用上下文持续计时。
 */
int bsp_sdio_read_blocks_polling(uint8_t idx, uint8_t *buf, uint32_t lba,
                                 uint32_t block_cnt, uint32_t timeout_ms);

/**
 * @brief   独占通道时同步轮询写块，返回前等待卡完成编程
 * @param   [in] idx: SDIO 逻辑通道
 * @param   [in] buf: 数据缓冲区
 * @param   [in] lba: 起始块号
 * @param   [in] block_cnt: 块数，0 不执行传输
 * @param   [in] timeout_ms: 本次传输及卡就绪等待预算（ms）
 * @retval  ERR_OK 成功；错误码同任务块接口
 * @note    上下文与独占要求同 bsp_sdio_read_blocks_polling。
 */
int bsp_sdio_write_blocks_polling(uint8_t idx, const uint8_t *buf, uint32_t lba,
                                  uint32_t block_cnt, uint32_t timeout_ms);

#endif /* BSP_SDIO_H */
