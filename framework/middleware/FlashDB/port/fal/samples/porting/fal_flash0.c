/**
 * @file    fal_flash0.c
 * @brief   FAL 单 Flash 适配器 —— 委托 flash_dev 注册表（硬件无关）
 *
 * 框架约定：一个产品只有一个 Flash 语义。芯片是片内 Flash 还是 SPI NOR
 * 由 board_config.h 选型决定，本文件不区分、不感知（同 aht30/sht30 之于 env）。
 * 使能：APP_FLASH0_DEV_EN=1（fal_cfg.h 的 FAL_FLASH_DEV_TABLE 按宏挂载）。
 * 依赖：对应的 flash_xxx_create() 必须先于 fal_init() 调用，
 *       确保 flash_dev_registry 中存在对应设备（APP_FLASH0_DEV_NAME）。
 */

#include <fal.h>
#include "flash_dev.h"
#include "app_config.h"
#include "board_config.h"
#include "error_code.h"

/* ================================================================
 *  FAL ops —— 委托给 flash_dev_t（按设备注册名解析，地址=设备内偏移）
 * ================================================================ */

static int init(void)
{
    return flash_dev_registry_get(APP_FLASH0_DEV_NAME) ? 0 : -1;
}

static int read(long offset, uint8_t *buf, size_t size)
{
    flash_dev_t *dev = flash_dev_registry_get(APP_FLASH0_DEV_NAME);
    if (!dev) return -1;

    return flash_dev_read(dev, (uint32_t)offset, buf, (uint32_t)size) == ERR_OK ? (int)size : -1;
}

static int write(long offset, const uint8_t *buf, size_t size)
{
    flash_dev_t *dev = flash_dev_registry_get(APP_FLASH0_DEV_NAME);
    if (!dev) return -1;

    return flash_dev_write(dev, (uint32_t)offset, buf, (uint32_t)size) == ERR_OK ? (int)size : -1;
}

static int erase(long offset, size_t size)
{
    flash_dev_t *dev = flash_dev_registry_get(APP_FLASH0_DEV_NAME);
    if (!dev) return -1;

    return flash_dev_erase(dev, (uint32_t)offset, (uint32_t)size) == ERR_OK ? (int)size : -1;
}

/* ================================================================
 *  FAL 设备描述符（唯一 Flash 设备；字段取自 board 统一别名）
 * ================================================================ */

const struct fal_flash_dev fal_flash0 = {
    .name       = APP_FLASH0_DEV_NAME,
    .addr       = FLASH_KV_START,       /* 设备只暴露 KV 区，防止误擦 Boot/App */
    .len        = FLASH_KV_SIZE,
    .blk_size   = BOARD_FLASH_ERASE_GRAN,
    .ops        = { init, read, write, erase },
    .write_gran = BOARD_FLASH_WRITE_GRAN,
};
