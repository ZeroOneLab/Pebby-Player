/**
 * @file    sd_sdio.h
 * @brief   SD 卡（SDIO 协议）驱动 —— sd_dev_t 实现
 *
 * 本驱动实现 SD 存储卡协议（识别 / 块读写 / CSD 解析），
 * 底层通过 bsp_sdio 总线原语与硬件通信。
 */

#ifndef SD_SDIO_H
#define SD_SDIO_H

#include "../sd_dev.h"

/* ================================================================
 *  具体类型 —— 继承 sd_dev_t
 * ================================================================ */

typedef struct {
    sd_dev_t base;      /**< 基类（必须放在第一个） */
    uint8_t  sdio_idx;  /**< SDIO 总线通道号（bsp_sdio 逻辑通道） */
    uint8_t  cd_idx;    /**< 卡检测 GPIO 索引（bsp_gpio 逻辑序号） */
    uint32_t rca;       /**< 卡相对地址（CMD3 返回，CMD7/CMD9/CMD13 使用） */
    uint32_t ocr;       /**< OCR 寄存器（ACMD41 读取） */
    uint8_t  is_init;   /**< 识别完成标志 */
} sd_sdio_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   创建 SDIO SD 卡设备实例
 * @param   [out] dev:      设备实例指针
 * @param   [in]  name:     设备名称
 * @param   [in]  sdio_idx: SDIO 总线通道号（bsp_sdio 逻辑通道）
 * @param   [in]  cd_idx:   卡检测 GPIO 索引（bsp_gpio 逻辑序号）
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  参数无效
 * @retval  ERR_FULL   注册表已满
 */
int sd_sdio_create(sd_sdio_t *dev, const char *name,
                   uint8_t sdio_idx, uint8_t cd_idx);

#endif /* SD_SDIO_H */
