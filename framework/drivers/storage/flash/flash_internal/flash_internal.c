/**
 * @file    flash_internal.c
 * @brief   内部 Flash 区域设备驱动 —— flash_dev_ops_t 实现
 *
 * ops 地址统一为“区域内偏移”；读写/擦除前做区域边界检查。
 * F4 支持字节编程，写入不采用半字读改写，避免碰相邻字节。
 */

#include "flash_internal.h"

#define LOG_TAG "flash_internal"
#include "log_svc.h"
#include "error_code.h"
#include "common.h"

#include "bsp_flash.h"

/* ================================================================
 *  内部辅助
 * ================================================================ */

static inline uint32_t flash_abs_addr(const flash_internal_t *me, uint32_t addr)
{
    return me->base_addr + addr;
}

static int addr_range_valid(const flash_internal_t *me, uint32_t addr, uint32_t size)
{
    if (!me || size == 0u) return 0;
    if (addr >= me->size) return 0;
    if (size > me->size - addr) return 0;
    return 1;
}

static int find_sector_index(uint32_t abs_addr)
{
    uint8_t count = bsp_flash_get_sector_count();

    for (uint8_t i = 0; i < count; i++) {
        const bsp_flash_sector_t *s = bsp_flash_get_sector_info(i);
        if (abs_addr >= s->start_addr && abs_addr < s->start_addr + s->size) {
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
    flash_internal_t *me = (flash_internal_t *)dev;

    bsp_flash_unlock();
    bsp_flash_lock();

    LOG_I("init OK: base=0x%08lX size=%luKB sectors=%u~%u",
          (unsigned long)me->base_addr,
          (unsigned long)(me->size / 1024u),
          (unsigned)me->sector_start,
          (unsigned)(me->sector_start + me->sector_count - 1u));
    return ERR_OK;
}

static int flash_internal_deinit(flash_dev_t *dev)
{
    UNUSED(dev);
    return ERR_OK;
}

static int flash_internal_erase(flash_dev_t *dev, uint32_t addr, uint32_t size)
{
    flash_internal_t *me = (flash_internal_t *)dev;
    int start_idx, end_idx;
    uint32_t erased = 0;

    if (!addr_range_valid(me, addr, size)) {
        LOG_E("erase: invalid range addr=0x%08lX size=%lu",
              (unsigned long)addr, (unsigned long)size);
        return ERR_PARAM;
    }

    start_idx = find_sector_index(flash_abs_addr(me, addr));
    end_idx   = find_sector_index(flash_abs_addr(me, addr + size - 1u));

    if (start_idx < 0 || end_idx < 0 || start_idx > end_idx ||
        start_idx < (int)me->sector_start ||
        end_idx >= (int)(me->sector_start + me->sector_count)) {
        LOG_E("erase: sector lookup failed (%d~%d)", start_idx, end_idx);
        return ERR_PARAM;
    }

    LOG_I("erase: addr=0x%08lX size=%lu, sectors %d~%d",
          (unsigned long)addr, (unsigned long)size, start_idx, end_idx);

    for (int i = start_idx; i <= end_idx; i++) {
        if (bsp_flash_erase_sector((uint8_t)i) != ERR_OK) {
            LOG_E("erase failed at sector %d (0x%08lX)",
                  i, (unsigned long)bsp_flash_get_sector_info((uint8_t)i)->start_addr);
            return ERR_IO;
        }
        erased += bsp_flash_get_sector_info((uint8_t)i)->size;
    }

    LOG_I("erase done: %lu bytes across %d sectors",
          (unsigned long)erased, end_idx - start_idx + 1);
    return ERR_OK;
}

static int flash_internal_read(flash_dev_t *dev, uint32_t addr,
                               uint8_t *buf, uint32_t size)
{
    flash_internal_t *me = (flash_internal_t *)dev;

    if (!addr_range_valid(me, addr, size) || !buf) {
        LOG_E("read: invalid param addr=0x%08lX buf=%p size=%lu",
              (unsigned long)addr, (void *)buf, (unsigned long)size);
        return ERR_PARAM;
    }

    const uint8_t *src = (const uint8_t *)(uintptr_t)flash_abs_addr(me, addr);
    for (uint32_t i = 0; i < size; i++) {
        buf[i] = src[i];
    }
    return ERR_OK;
}

static int flash_internal_write(flash_dev_t *dev, uint32_t addr,
                                const uint8_t *data, uint32_t size)
{
    flash_internal_t *me = (flash_internal_t *)dev;
    uint32_t pos = 0;

    if (!addr_range_valid(me, addr, size) || !data) {
        LOG_E("write: invalid param addr=0x%08lX data=%p size=%lu",
              (unsigned long)addr, (void *)data, (unsigned long)size);
        return ERR_PARAM;
    }

    while (pos < size) {
        uint32_t byte_addr = flash_abs_addr(me, addr) + pos;
        uint32_t remaining = size - pos;
        int ret;

        /*
         * 只在整个对齐单元都属于本次写入缓冲时使用 word/halfword；
         * 首字节/尾字节一律按字节编程，绝不做“读-改-写”，
         * 避免把相邻字节已有的 0 写成 1。
         */
        if ((byte_addr & 0x3u) == 0u && remaining >= 4u) {
            uint32_t word = ((uint32_t)data[pos + 0])
                          | ((uint32_t)data[pos + 1] << 8)
                          | ((uint32_t)data[pos + 2] << 16)
                          | ((uint32_t)data[pos + 3] << 24);
            ret = bsp_flash_program_word(byte_addr, word);
            pos += 4;
        } else if ((byte_addr & 0x1u) == 0u && remaining >= 2u) {
            uint16_t half = (uint16_t)((uint16_t)data[pos]
                          | ((uint16_t)data[pos + 1] << 8));
            ret = bsp_flash_program_halfword(byte_addr, half);
            pos += 2;
        } else {
            ret = bsp_flash_program_byte(byte_addr, data[pos]);
            pos += 1;
        }

        if (ret != ERR_OK) {
            LOG_E("write: program failed at addr=0x%08lX pos=%lu",
                  (unsigned long)byte_addr, (unsigned long)pos);
            bsp_flash_flush_cache();
            return ERR_IO;
        }
    }

    /* 本次写入结束后再刷 cache，保证后续回读一致 */
    bsp_flash_flush_cache();
    return ERR_OK;
}

static int flash_internal_is_erased(flash_dev_t *dev, uint32_t addr,
                                    uint32_t size)
{
    flash_internal_t *me = (flash_internal_t *)dev;

    if (!addr_range_valid(me, addr, size)) return ERR_PARAM;

    const uint8_t *p = (const uint8_t *)(uintptr_t)flash_abs_addr(me, addr);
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
 *  flash_internal_create_region
 * ================================================================ */

int flash_internal_create_region(flash_internal_t *dev, const char *name,
                                 uint32_t base_addr, uint32_t size)
{
    uint8_t count;
    uint8_t sector_count = 0;
    uint32_t covered = 0;
    int start = -1;
    int ret;

    if (!dev || !name || size == 0u) return ERR_PARAM;

    count = bsp_flash_get_sector_count();

    for (uint8_t i = 0; i < count; i++) {
        if (bsp_flash_get_sector_info(i)->start_addr == base_addr) {
            start = (int)i;
            break;
        }
    }
    if (start < 0) {
        LOG_E("region base 0x%08lX is not sector aligned", (unsigned long)base_addr);
        return ERR_PARAM;
    }

    for (uint8_t i = (uint8_t)start; i < count && covered < size; i++) {
        covered += bsp_flash_get_sector_info(i)->size;
        sector_count++;
    }
    if (covered != size) {
        LOG_E("region size %luKB is not a whole number of sectors",
              (unsigned long)(size / 1024u));
        return ERR_PARAM;
    }

    dev->base_addr    = base_addr;
    dev->size         = size;
    dev->sector_start = (uint8_t)start;
    dev->sector_count = sector_count;

    dev->base.name = name;
    dev->base.ops  = &flash_internal_ops;
    dev->base.info.total_size        = size;
    dev->base.info.erase_granularity = bsp_flash_get_sector_info((uint8_t)start)->size;
    dev->base.info.write_align       = bsp_flash_get_write_align();
    dev->base.info.read_align        = 1u;

    ret = flash_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add failed: %d", ret);
        return ret;
    }

    ret = dev->base.ops->init(&dev->base);
    if (ret != 0) {
        LOG_E("init failed: %d", ret);
        return ret;
    }

    LOG_I("created: %s, base=0x%08lX, %luKB, erase=%luKB, wr_align=%lu",
          dev->base.name,
          (unsigned long)base_addr,
          (unsigned long)(size / 1024u),
          (unsigned long)(dev->base.info.erase_granularity / 1024u),
          (unsigned long)dev->base.info.write_align);
    return ERR_OK;
}
