/**
 * @file    sd_dev.h
 * @brief   SD 卡设备驱动抽象层 —— 核心虚表 + 设备信息
 *
 * 设计原则：
 *   - 所有 SD 卡设备（SDIO / SPI）继承 sd_dev_t
 *   - sd_dev_ops_t 为核心虚表，所有设备必须实现
 *   - 应用层通过 sd_dev_t* 操作，不依赖具体通信接口
 *   - 更换通信方式只需新建驱动文件，实现 sd_dev_ops_t
 *
 * 架构对照：
 *   flash_dev_t  → sd_dev_t
 *   flash_dev_ops_t → sd_dev_ops_t
 *
 * 使用示例：
 *   sd_sdio_t sd_card;
 *   sd_sdio_create(&sd_card, "sd0", 0, 11);
 *   sd_dev_read(&sd_card.base, buf, sector, 1);
 */

#ifndef SD_DEV_H
#define SD_DEV_H

#include <stdint.h>
#include "error_code.h"

typedef struct sd_dev sd_dev_t;

/* ================================================================
 *  设备信息（只读，由驱动填充）
 * ================================================================ */

typedef struct sd_dev_info {
    uint32_t block_count;       /**< 总块数（逻辑块）                       */
    uint32_t block_size;        /**< 块大小（字节），通常 512                */
    uint8_t  is_high_capacity;  /**< 是否高容量卡（SDHC/SDXC）             */
    uint8_t  is_write_protected;/**< 是否写保护                            */
} sd_dev_info_t;

/* ================================================================
 *  核心虚表 —— 所有块存储设备必须实现
 *
 *  虚表只包含通用块设备操作，SDIO / SPI 特有配置放在派生结构体中。
 * ================================================================ */

typedef struct sd_dev_ops {
    /**
     * @brief 初始化设备（上电、识别）
     * @retval ERR_OK       成功
     * @retval ERR_HW       硬件初始化失败
     * @retval ERR_NOT_READY 无卡/卡未就绪
     */
    int (*init)(sd_dev_t *dev);

    /**
     * @brief 去初始化设备（释放资源）
     * @retval ERR_OK  成功
     * @retval ERR_HW  硬件去初始化失败
     */
    int (*deinit)(sd_dev_t *dev);

    /**
     * @brief 读取数据块
     * @param buf:         数据缓冲区
     * @param block_addr:  起始块地址（LBA）
     * @param block_count: 块数量
     * @retval ERR_OK    成功
     * @retval ERR_PARAM 参数无效
     * @retval ERR_IO    读取失败
     */
    int (*read_blocks)(sd_dev_t *dev, uint8_t *buf, uint32_t block_addr,
                       uint32_t block_count);

    /**
     * @brief 写入数据块
     * @param buf:         数据缓冲区
     * @param block_addr:  起始块地址（LBA）
     * @param block_count: 块数量
     * @retval ERR_OK    成功
     * @retval ERR_PARAM 参数无效
     * @retval ERR_IO    写入失败
     */
    int (*write_blocks)(sd_dev_t *dev, const uint8_t *buf, uint32_t block_addr,
                        uint32_t block_count);

    /**
     * @brief 检测设备是否存在/可用
     * @retval ERR_OK         设备存在且可用
     * @retval ERR_NOT_READY  设备不存在/不可用
     * @retval <0             其他错误码
     * @note  不可插拔设备（eMMC 等）可固定返回 ERR_OK
     */
    int (*is_available)(sd_dev_t *dev);
} sd_dev_ops_t;

/* ================================================================
 *  基类 —— 所有 SD 卡设备的公共字段
 * ================================================================ */

typedef struct sd_dev {
    const char        *name;   /**< 设备名称（如 "sd0"）        */
    const sd_dev_ops_t *ops;   /**< 操作虚表指针                 */
    sd_dev_info_t      info;   /**< 设备能力信息（驱动填充）      */
} sd_dev_t;

/* ================================================================
 *  核心 dispatch —— 虚表转发 + 参数校验
 * ================================================================ */

/**
 * @brief   初始化 SD 卡设备
 * @param   [in] dev: SD 设备指针
 * @retval  ERR_OK       成功
 * @retval  ERR_HW       硬件初始化失败
 * @retval  ERR_NOT_READY 无卡/卡未就绪
 */
int sd_dev_init(sd_dev_t *dev);

/**
 * @brief   去初始化 SD 卡设备
 * @param   [in] dev: SD 设备指针
 * @retval  ERR_OK  成功
 * @retval  ERR_HW  硬件去初始化失败
 */
int sd_dev_deinit(sd_dev_t *dev);

/**
 * @brief   读取数据块
 * @param   [in]  dev:         SD 设备指针
 * @param   [out] buf:         数据缓冲区
 * @param   [in]  block_addr:  起始块地址（LBA）
 * @param   [in]  block_count: 块数量
 * @retval  ERR_OK    成功
 * @retval  ERR_PARAM 参数无效
 * @retval  ERR_IO    读取失败
 * @note    调用上下文由具体驱动约束（如 sd_sdio 为同步阻塞，仅任务上下文可用）
 */
int sd_dev_read_blocks(sd_dev_t *dev, uint8_t *buf, uint32_t block_addr,
                       uint32_t block_count);

/**
 * @brief   写入数据块
 * @param   [in] dev:         SD 设备指针
 * @param   [in] buf:         数据缓冲区
 * @param   [in] block_addr:  起始块地址（LBA）
 * @param   [in] block_count: 块数量
 * @retval  ERR_OK    成功
 * @retval  ERR_PARAM 参数无效
 * @retval  ERR_IO    写入失败
 * @note    调用上下文由具体驱动约束（如 sd_sdio 为同步阻塞，仅任务上下文可用）
 */
int sd_dev_write_blocks(sd_dev_t *dev, const uint8_t *buf, uint32_t block_addr,
                        uint32_t block_count);

/**
 * @brief   检测设备是否存在/可用
 * @param   [in] dev: SD 设备指针
 * @retval  ERR_OK         设备存在且可用
 * @retval  ERR_NOT_READY  设备不存在/不可用
 * @retval  <0             其他错误码
 * @note    不可插拔设备可固定返回 ERR_OK；可插拔设备（SD 卡）通过 CD 引脚等硬件机制检测
 */
int sd_dev_is_available(sd_dev_t *dev);

/* ================================================================
 *  设备注册表（增/删/查）
 * ================================================================ */

/**
 * @brief   注册 SD 设备到全局注册表
 * @param   [in] dev: SD 设备指针
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  设备指针为 NULL
 * @retval  ERR_FULL   注册表已满
 */
int sd_dev_registry_add(sd_dev_t *dev);

/**
 * @brief   按名称查找已注册的 SD 设备
 * @param   [in] name: 设备名称（如 "sd0"）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:      未找到或名称为 NULL
 */
sd_dev_t* sd_dev_registry_get(const char *name);

/**
 * @brief   从全局注册表注销 SD 设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      名称为 NULL
 * @retval  ERR_NOT_FOUND  未找到匹配的设备
 */
int sd_dev_registry_remove(const char *name);

#endif /* SD_DEV_H */
