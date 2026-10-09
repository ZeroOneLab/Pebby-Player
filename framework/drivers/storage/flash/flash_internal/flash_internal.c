/**
 * @file    flash_internal.c
 * @brief   内部 Flash 设备驱动 —— flash_dev_ops_t 实现
 */

#include "flash_internal.h"

#define LOG_TAG "flash_internal"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_flash.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define INT_FLASH_SECTOR_COUNT  8u

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* ops 入参统一为"设备内偏移"（flash_dev.h 契约）；内部换算为芯片绝对地址 */
static inline uint32_t flash_abs_addr(uint32_t addr)
{
    return bsp_flash_get_base_addr() + addr;
}

static inline int addr_range_valid(uint32_t addr, uint32_t size)
{
    if (size == 0u) return 0;
    if (addr + size > bsp_flash_get_total_size()) return 0;
    if (addr + size < addr) return 0;
    return 1;
}

static int find_sector_index(uint32_t addr)
{
    for (uint8_t i = 0; i < INT_FLASH_SECTOR_COUNT; i++) {
        const bsp_flash_sector_t *s = bsp_flash_get_sector_info(i);
        uint32_t end = s->start_addr + s->size;
        if (addr >= s->start_addr && addr < end) {
            return (int)i;
        }
    }
    return ERR_NOT_FOUND;
}

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int flash_internal_init(flash_dev_t *dev)
{
    UNUSED(dev);
    bsp_flash_unlock();
    bsp_flash_lock();
    LOG_I("init OK, sectors=%u, total=%lu KB",
          INT_FLASH_SECTOR_COUNT,
          (unsigned long)(bsp_flash_get_total_size() / 1024u));
    return ERR_OK;
}

static int flash_internal_deinit(flash_dev_t *dev)
{
    UNUSED(dev);
    return ERR_OK;
}

static int flash_internal_erase(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    int      start_idx, end_idx;
    uint32_t erased = 0;

    UNUSED(dev);

    if (!addr_range_valid(addr, size)) {
        LOG_E("erase: invalid range addr=0x%08lX size=%lu",
              (unsigned long)addr, (unsigned long)size);
        return ERR_PARAM;
    }

    start_idx = find_sector_index(flash_abs_addr(addr));
    end_idx   = find_sector_index(flash_abs_addr(addr + size - 1u));

    if (start_idx < 0 || end_idx < 0 || start_idx > end_idx) {
        LOG_E("erase: sector lookup failed");
        return ERR_PARAM;
    }

    LOG_I("erase: addr=0x%08lX size=%lu, sectors %d~%d",
          (unsigned long)addr, (unsigned long)size, start_idx, end_idx);

    bsp_flash_unlock();

    for (int i = start_idx; i <= end_idx; i++) {
        if (bsp_flash_erase_sector((uint8_t)i) != ERR_OK) {
            LOG_E("erase failed at sector %d (0x%08lX)",
                  i, (unsigned long)bsp_flash_get_sector_info((uint8_t)i)->start_addr);
            bsp_flash_lock();
            return ERR_IO;
        }

        erased += bsp_flash_get_sector_info((uint8_t)i)->size;
    }

    bsp_flash_lock();

    LOG_I("erase done: %lu bytes across %d sectors",
          (unsigned long)erased, end_idx - start_idx + 1);
    return ERR_OK;
}

static int flash_internal_read(flash_dev_t *dev, uint32_t addr,
                                uint8_t *buf, uint32_t size)
{
    UNUSED(dev);

    if (!addr_range_valid(addr, size) || !buf) {
        LOG_E("read: invalid param addr=0x%08lX buf=%p size=%lu",
              (unsigned long)addr, (void *)buf, (unsigned long)size);
        return ERR_PARAM;
    }

    if (size == 0u) return ERR_OK;

    /* Flash 为内存映射，偏移 → 绝对地址后直接拷贝 */
    const uint8_t *src = (const uint8_t *)(uintptr_t)flash_abs_addr(addr);
    for (uint32_t i = 0; i < size; i++) {
        buf[i] = src[i];
    }
    return ERR_OK;
}

static int flash_internal_write(flash_dev_t *dev, uint32_t addr,
                                 const uint8_t *data, uint32_t size)
{
    uint32_t pos = 0;

    UNUSED(dev);

    if (!addr_range_valid(addr, size) || !data) {
        LOG_E("write: invalid param addr=0x%08lX data=%p size=%lu",
              (unsigned long)addr, (void *)data, (unsigned long)size);
        return ERR_PARAM;
    }

    if (size == 0u) return ERR_OK;

    bsp_flash_unlock();

    while (pos < size) {
        uint32_t byte_addr = flash_abs_addr(addr) + pos;
        uint32_t remaining = size - pos;
        uint8_t  ret       = 1;

        if ((byte_addr & 0x3u) == 0u && remaining >= 4u) {
            uint32_t word;
            word = ((uint32_t)data[pos + 0])
                 | ((uint32_t)data[pos + 1] << 8)
                 | ((uint32_t)data[pos + 2] << 16)
                 | ((uint32_t)data[pos + 3] << 24);
            ret = (bsp_flash_program_word(byte_addr, word) == ERR_OK) ? 0 : 1;
            pos += 4;
        }
        else if ((byte_addr & 0x1u) == 0u && remaining >= 2u) {
            uint16_t half = ((uint16_t)data[pos])
                          | ((uint16_t)data[pos + 1] << 8);
            ret = (bsp_flash_program_halfword(byte_addr, half) == ERR_OK) ? 0 : 1;
            pos += 2;
        }
        else {
            uint16_t half;
            uint32_t aligned_addr = byte_addr & ~0x1u;

            if ((byte_addr & 0x1u) == 0u) {
                half = data[pos] | 0xFF00u;
            } else {
                half = ((uint16_t)data[pos] << 8) | 0x00FFu;
            }

            ret = (bsp_flash_program_halfword(aligned_addr, half) == ERR_OK) ? 0 : 1;
            pos += 1;
        }

        if (ret != 0) {
            LOG_E("write: program failed at addr=0x%08lX pos=%lu",
                  (unsigned long)byte_addr, (unsigned long)pos);
            bsp_flash_lock();
            return ERR_IO;
        }
    }

    bsp_flash_lock();
    return ERR_OK;
}

static int flash_internal_is_erased(flash_dev_t *dev, uint32_t addr,
                                     uint32_t size)
{
    UNUSED(dev);

    if (!addr_range_valid(addr, size)) return ERR_PARAM;

    const uint8_t *p = (const uint8_t *)(uintptr_t)flash_abs_addr(addr);
    for (uint32_t i = 0; i < size; i++) {
        if (p[i] != 0xFFu) return 0;
    }
    return 1;
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const flash_dev_ops_t flash_internal_ops = {
    .init      = flash_internal_init,
    .deinit    = flash_internal_deinit,
    .erase     = flash_internal_erase,
    .read      = flash_internal_read,
    .write     = flash_internal_write,
    .is_erased = flash_internal_is_erased,
};

/* ================================================================
 *  flash_internal_create
 * ================================================================ */

int flash_internal_create(flash_internal_t *dev, const char *name)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name = name;
    dev->base.ops  = &flash_internal_ops;

    dev->base.info.total_size        = bsp_flash_get_total_size();
    dev->base.info.erase_granularity = bsp_flash_get_sector_info(0)->size;   /* 逻辑扇区 32KB */
    dev->base.info.write_align       = bsp_flash_get_write_align();
    dev->base.info.read_align        = 1u;

    int ret = flash_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add failed: %d", ret);
        return ret;
    }

    ret = dev->base.ops->init(&dev->base);
    if (ret != 0) {
        LOG_E("init failed: %d", ret);
        return ret;
    }

    LOG_I("created: %s, %luKB, erase=%luKB, wr_align=%lu",
          dev->base.name,
          (unsigned long)(dev->base.info.total_size / 1024u),
          (unsigned long)(dev->base.info.erase_granularity / 1024u),
          (unsigned long)dev->base.info.write_align);
    return ERR_OK;
}
