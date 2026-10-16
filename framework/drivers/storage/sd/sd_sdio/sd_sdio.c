/**
 * @file    sd_sdio.c
 * @brief   SD 卡（SDIO 协议）驱动 —— sd_dev_ops_t 实现
 *
 * 设备层：把 bsp_sdio 的总线与卡对象翻译成 sd_dev_t 虚表，并填充卡容量信息；
 * 命令级协议与寄存器操作均在 bsp_sdio 之下完成。
 *
 * 块读写为同步阻塞，只允许在任务上下文调用。
 */

#include "sd_sdio.h"

#define LOG_TAG "sd_sdio"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_sdio.h"
#include "bsp_gpio.h"
#include "board_config.h"

#include <string.h>

/* ================================================================
 *  可调参数
 * ================================================================ */

#define SD_SDIO_BLOCK_TIMEOUT_MS   500u    /**< 单次块传输超时（ms） */

/* ================================================================
 *  虚表声明
 * ================================================================ */

static int sd_sdio_init(sd_dev_t *dev);
static int sd_sdio_deinit(sd_dev_t *dev);
static int sd_sdio_read_blocks(sd_dev_t *dev, uint8_t *buf,
                               uint32_t block_addr, uint32_t block_count);
static int sd_sdio_write_blocks(sd_dev_t *dev, const uint8_t *buf,
                                uint32_t block_addr, uint32_t block_count);
static int sd_sdio_is_available(sd_dev_t *dev);

static const sd_dev_ops_t s_sd_sdio_ops = {
    .init         = sd_sdio_init,
    .deinit       = sd_sdio_deinit,
    .read_blocks  = sd_sdio_read_blocks,
    .write_blocks = sd_sdio_write_blocks,
    .is_available = sd_sdio_is_available,
};

/* ================================================================
 *  sd_sdio_create
 * ================================================================ */

int sd_sdio_create(sd_sdio_t *dev, const char *name,
                   uint8_t sdio_idx, uint8_t cd_idx)
{
    if (!dev) return ERR_PARAM;

    dev->base.name = name;
    dev->base.ops  = &s_sd_sdio_ops;
    dev->sdio_idx  = sdio_idx;
    dev->cd_idx    = cd_idx;

    /* 未识别时容量必须为空，否则 disk_status 会误报就绪 */
    memset(&dev->base.info, 0, sizeof(dev->base.info));

    bsp_gpio_init(dev->cd_idx);

    return sd_dev_registry_add(&dev->base);
}

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int sd_sdio_init(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    uint32_t blocks, block_size, actual_hz;
    int rc;

    /* 复位软件状态：容量不得残留到下次识别 */
    memset(&d->base.info, 0, sizeof(d->base.info));

    /* 卡识别与总线初始化 */
    rc = bsp_sdio_init(d->sdio_idx);
    if (rc != ERR_OK) return rc;

    rc = bsp_sdio_get_info(d->sdio_idx, &blocks, &block_size);
    if (rc != ERR_OK) {
        bsp_sdio_deinit(d->sdio_idx);
        return rc;
    }
    d->base.info.block_count = blocks;
    d->base.info.block_size  = block_size;

    /* 识别阶段恒 1 线，按板级支持的宽度切换；切宽失败不致命，只影响吞吐 */
    uint8_t bus_wide = BSP_SDIO_BUS_1B;
    if (bsp_sdio_get_bus_wide(d->sdio_idx, &bus_wide) == ERR_OK &&
        bus_wide >= BSP_SDIO_BUS_4B) {
        rc = bsp_sdio_set_bus_wide(d->sdio_idx, BSP_SDIO_BUS_4B);
        if (rc != ERR_OK) {
            LOG_W("%s wide-bus switch failed (%d), stay 1-bit", d->base.name, rc);
        }
    }

    rc = bsp_sdio_set_clock(d->sdio_idx, BOARD_SD_0_SDIO_CLK_RUN_HZ, &actual_hz);
    if (rc != ERR_OK) {
        bsp_sdio_deinit(d->sdio_idx);
        memset(&d->base.info, 0, sizeof(d->base.info));
        return rc;
    }

    LOG_I("%s init OK, size=%lu MB, blocks=%lu (%luB each), clock=%lu Hz",
          d->base.name,
          (unsigned long)((uint64_t)d->base.info.block_count *
                          d->base.info.block_size / 1048576u),
          (unsigned long)d->base.info.block_count,
          (unsigned long)d->base.info.block_size,
          (unsigned long)actual_hz);

    return ERR_OK;
}

static int sd_sdio_deinit(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;

    bsp_sdio_deinit(d->sdio_idx);

    /* 清零设备信息，使 disk_status 返回未就绪 */
    memset(&d->base.info, 0, sizeof(d->base.info));

    LOG_I("%s deinit OK", d->base.name);
    return ERR_OK;
}

static int sd_sdio_read_blocks(sd_dev_t *dev, uint8_t *buf,
                               uint32_t block_addr, uint32_t block_count)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    int rc;

    if (block_count == 0u) return ERR_OK;

    rc = bsp_sdio_read_blocks(d->sdio_idx, buf, block_addr, block_count,
                              SD_SDIO_BLOCK_TIMEOUT_MS);
    if (rc != ERR_OK) {
        LOG_E("%s read failed: addr=%lu, count=%lu, rc=%d",
              d->base.name, (unsigned long)block_addr,
              (unsigned long)block_count, rc);
    }
    return rc;
}

static int sd_sdio_write_blocks(sd_dev_t *dev, const uint8_t *buf,
                                uint32_t block_addr, uint32_t block_count)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    int rc;

    if (block_count == 0u) return ERR_OK;

    rc = bsp_sdio_write_blocks(d->sdio_idx, buf, block_addr, block_count,
                               SD_SDIO_BLOCK_TIMEOUT_MS);
    if (rc != ERR_OK) {
        LOG_E("%s write failed: addr=%lu, count=%lu, rc=%d",
              d->base.name, (unsigned long)block_addr,
              (unsigned long)block_count, rc);
    }
    return rc;
}

/* 卡是否在位：读卡检测引脚并与板级有效电平比对 */
static int sd_sdio_is_available(sd_dev_t *dev)
{
    sd_sdio_t *d = (sd_sdio_t *)dev;
    uint8_t raw, active;

    if (bsp_gpio_read(d->cd_idx, &raw) != ERR_OK ||
        bsp_gpio_get_active_level(d->cd_idx, &active) != ERR_OK)
        return ERR_NOT_READY;

    return (raw == active) ? ERR_OK : ERR_NOT_READY;
}
