/**
 * @file    flash_dev.h
 * @brief   Flash 设备驱动抽象层 —— 核心虚表、设备信息与注册表
 *
 * 设备通过 flash_dev_ops_t 实现读写、擦除与几何信息查询。
 * 读写和擦除地址均为设备内偏移，范围由设备暴露的区域决定。
 */

#ifndef FLASH_DEV_H
#define FLASH_DEV_H

#include <stdint.h>

/* ================================================================
 *  前向声明
 * ================================================================ */

typedef struct flash_dev      flash_dev_t;
typedef struct flash_dev_ops  flash_dev_ops_t;
typedef struct flash_dev_info flash_dev_info_t;

/* ================================================================
 *  设备信息（只读，由驱动填充）
 * ================================================================ */

typedef struct flash_dev_info {
    const char *model;          /**< 芯片型号（驱动识别结果，如 "W25Q64JV"；未知时填 name）*/
    uint32_t total_size;        /**< 总容量（字节）                           */
    uint32_t erase_granularity; /**< 最小擦除单元（字节），0 = 不支持擦除      */
    uint32_t write_align;       /**< 最小写入对齐（字节），1 = 无要求          */
    uint32_t read_align;        /**< 最小读取对齐（字节），1 = 无要求          */
} flash_dev_info_t;

/* ================================================================
 *  核心虚表 —— 所有 Flash 设备必须实现
 * ================================================================ */

typedef struct flash_dev_ops {
    /**
     * @brief 初始化 Flash 设备（解锁控制寄存器等）
     * @retval 0=成功, <0=错误码
     */
    int (*init)(flash_dev_t *dev);

    /**
     * @brief 去初始化 Flash 设备（上锁、释放资源）
     * @retval 0=成功, <0=错误码
     */
    int (*deinit)(flash_dev_t *dev);

    /**
     * @brief 擦除指定地址范围
     * @param dev:  设备指针
     * @param addr: 起始地址（字节，设备内偏移）
     * @param size: 擦除长度（字节），驱动自动按扇区拆分
     * @retval 0=成功, <0=错误码
     */
    int (*erase)(flash_dev_t *dev, uint32_t addr, uint32_t size);

    /**
     * @brief 从 Flash 读取数据
     * @param dev:  设备指针
     * @param addr: 源地址（字节，设备内偏移）
     * @param buf:  目标缓冲区
     * @param size: 读取长度（字节）
     * @retval 0=成功, <0=错误码
     */
    int (*read)(flash_dev_t *dev, uint32_t addr, uint8_t *buf, uint32_t size);

    /**
     * @brief 向 Flash 写入数据（写入前须已擦除）
     * @param dev:  设备指针
     * @param addr: 目标地址（字节，设备内偏移）
     * @param data: 源数据
     * @param size: 数据长度（字节）
     * @retval 0=成功, <0=错误码
     */
    int (*write)(flash_dev_t *dev, uint32_t addr, const uint8_t *data, uint32_t size);

    /**
     * @brief 检查指定地址范围是否处于擦除态（全 0xFF）
     * @param dev:  设备指针
     * @param addr: 起始地址（字节，设备内偏移）
     * @param size: 检查长度（字节）
     * @retval 1=全部为 0xFF（已擦除）, 0=含非 0xFF, <0=参数非法
     */
    int (*is_erased)(flash_dev_t *dev, uint32_t addr, uint32_t size);
} flash_dev_ops_t;

/* ================================================================
 *  基类 —— 所有 Flash 设备的公共字段
 * ================================================================ */

typedef struct flash_dev {
    const char            *name;   /**< 设备名称（功能逻辑名，如 "flash0"）   */
    const flash_dev_ops_t *ops;    /**< 操作虚表指针                          */
    flash_dev_info_t       info;   /**< 设备能力信息（驱动填充）               */
} flash_dev_t;

/* ================================================================
 *  核心 dispatch —— 虚表转发 + 参数校验
 * ================================================================ */

/**
 * @brief   初始化 Flash 设备
 * @param   [in] dev: Flash 设备指针
 * @retval  0=成功, <0=错误码
 */
int flash_dev_init(flash_dev_t *dev);

/**
 * @brief   去初始化 Flash 设备
 * @param   [in] dev: Flash 设备指针
 * @retval  0=成功, <0=错误码
 */
int flash_dev_deinit(flash_dev_t *dev);

/**
 * @brief   擦除 Flash 设备指定地址范围
 * @param   [in] dev:  Flash 设备指针
 * @param   [in] addr: 起始地址（设备内偏移）
 * @param   [in] size: 擦除长度（字节）
 * @retval  0=成功, <0=错误码
 */
int flash_dev_erase(flash_dev_t *dev, uint32_t addr, uint32_t size);

/**
 * @brief   从 Flash 设备读取数据
 * @param   [in]  dev:  Flash 设备指针
 * @param   [in]  addr: 源地址（设备内偏移）
 * @param   [out] buf:  目标缓冲区
 * @param   [in]  size: 读取长度（字节）
 * @retval  0=成功, <0=错误码
 */
int flash_dev_read(flash_dev_t *dev, uint32_t addr, uint8_t *buf, uint32_t size);

/**
 * @brief   向 Flash 设备写入数据
 * @param   [in] dev:  Flash 设备指针
 * @param   [in] addr: 目标地址（设备内偏移）
 * @param   [in] data: 源数据
 * @param   [in] size: 数据长度（字节）
 * @retval  0=成功, <0=错误码
 */
int flash_dev_write(flash_dev_t *dev, uint32_t addr, const uint8_t *data, uint32_t size);

/**
 * @brief   检查 Flash 设备指定地址范围是否处于擦除态
 * @param   [in] dev:  Flash 设备指针
 * @param   [in] addr: 起始地址（设备内偏移）
 * @param   [in] size: 检查长度（字节）
 * @retval  1=已擦除, 0=未擦除, <0=参数非法
 */
int flash_dev_is_erased(flash_dev_t *dev, uint32_t addr, uint32_t size);

/* ================================================================
 *  设备注册表（增/删/查）
 * ================================================================ */

/**
 * @brief   注册 Flash 设备到全局注册表
 * @param   [in] dev: Flash 设备指针
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  设备指针为 NULL
 * @retval  ERR_FULL   注册表已满
 */
int flash_dev_registry_add(flash_dev_t *dev);

/**
 * @brief   按名称查找已注册的 Flash 设备
 * @param   [in] name: 设备名称（如 "flash0"）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:      未找到或名称为 NULL
 */
flash_dev_t* flash_dev_registry_get(const char *name);

/**
 * @brief   从全局注册表注销 Flash 设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      名称为 NULL
 * @retval  ERR_NOT_FOUND  未找到匹配的设备
 */
int flash_dev_registry_remove(const char *name);

#endif /* FLASH_DEV_H */
