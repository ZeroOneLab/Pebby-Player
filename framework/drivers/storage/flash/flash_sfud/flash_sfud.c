/**
 * @file    flash_sfud.c
 * @brief   外部 SPI NOR Flash 驱动 —— SFUD 封装为 flash_dev_ops_t
 */

#include "flash_sfud.h"

#include "sfud.h"
#include "error_code.h"
#include "common.h"
#include "flash_dev.h"

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int flash_sfud_init(flash_dev_t *dev)
{
    (void)dev;
    return ERR_OK;
}

static int flash_sfud_deinit(flash_dev_t *dev)
{
    (void)dev;
    return ERR_OK;
}

static int flash_sfud_erase(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    flash_sfud_t *me = (flash_sfud_t *)dev;
    return (sfud_erase(sfud_get_device(me->sfud_idx), addr, size) == SFUD_SUCCESS)
           ? ERR_OK : ERR_IO;
}

static int flash_sfud_read(flash_dev_t *dev, uint32_t addr, uint8_t *buf, uint32_t size)
{
    flash_sfud_t *me = (flash_sfud_t *)dev;
    return (sfud_read(sfud_get_device(me->sfud_idx), addr, size, buf) == SFUD_SUCCESS)
           ? ERR_OK : ERR_IO;
}

static int flash_sfud_write(flash_dev_t *dev, uint32_t addr, const uint8_t *data, uint32_t size)
{
    flash_sfud_t *me = (flash_sfud_t *)dev;
    return (sfud_write(sfud_get_device(me->sfud_idx), addr, size, data) == SFUD_SUCCESS)
           ? ERR_OK : ERR_IO;
}

static int flash_sfud_is_erased(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    flash_sfud_t *me = (flash_sfud_t *)dev;
    uint8_t chunk[32];

    while (size > 0) {
        uint32_t n = (size > sizeof(chunk)) ? (uint32_t)sizeof(chunk) : size;
        if (sfud_read(sfud_get_device(me->sfud_idx), addr, n, chunk) != SFUD_SUCCESS)
            return ERR_IO;
        for (uint32_t i = 0; i < n; i++) {
            if (chunk[i] != 0xFF) return 0;   /* 含非 0xFF，未擦除 */
        }
        addr += n;
        size -= n;
    }
    return 1;
}

static const flash_dev_ops_t s_ops = {
    .init      = flash_sfud_init,
    .deinit    = flash_sfud_deinit,
    .erase     = flash_sfud_erase,
    .read      = flash_sfud_read,
    .write     = flash_sfud_write,
    .is_erased = flash_sfud_is_erased,
};

/* ================================================================
 *  创建
 * ================================================================ */

int flash_sfud_create(flash_sfud_t *dev, const char *name, uint8_t sfud_idx)
{
    const sfud_flash *flash;

    if (!dev || !name) return ERR_PARAM;

    dev->base.name = name;
    dev->base.ops  = &s_ops;
    dev->sfud_idx  = sfud_idx;

    /* 初始化 SFUD（触发 bsp_spi + CS + 芯片识别） */
    if (sfud_init() != SFUD_SUCCESS) return ERR_HW;

    flash = sfud_get_device(sfud_idx);
    if (!flash || !flash->init_ok) return ERR_HW;

    /* 回填设备能力信息（W25Q64：8MB / 4KB 扇区 / 字节对齐） */
    dev->base.info.model             = flash->chip.name;
    dev->base.info.total_size        = flash->chip.capacity;
    dev->base.info.erase_granularity = flash->chip.erase_gran;
    dev->base.info.write_align       = 1u;
    dev->base.info.read_align        = 1u;

    return flash_dev_registry_add(&dev->base);
}
