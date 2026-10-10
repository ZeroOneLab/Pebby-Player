/**
 * @file    sd_sdio.h
 * @brief   SD 卡（SDIO 协议）驱动 —— sd_dev_t 实现
 *
 * 把 SD 卡能力暴露给 sd_dev_t 虚表；卡识别与块读写由 bsp_sdio 提供。
 */

#ifndef SD_SDIO_H
#define SD_SDIO_H

#include "../sd_dev.h"

/* ================================================================
 *  具体类型 —— 继承 sd_dev_t
 * ================================================================ */

typedef struct {
    sd_dev_t base;      /**< 基类（必须放在第一个）                */
    uint8_t  sdio_idx;  /**< SDIO 总线通道号（bsp_sdio 逻辑通道）  */
    uint8_t  cd_idx;    /**< 卡检测 GPIO 索引（bsp_gpio 逻辑序号） */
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
