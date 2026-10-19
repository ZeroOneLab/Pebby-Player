/**
 * @file    boot_diskio.c
 * @brief   FatFs disk I/O 最小实现（只读，SDIO 轮询）
 */

#include "ff.h"
#include "diskio.h"

#include <string.h>

#include "boot_sdio.h"

#define BOOT_SECTOR_SIZE  512u

static uint8_t s_buf[BOOT_SECTOR_SIZE] __attribute__((aligned(4)));

DSTATUS disk_status(BYTE pdrv)
{
    if (pdrv != 0u) return STA_NOINIT;
    return boot_sdio_is_ready() ? 0 : STA_NOINIT;
}

DSTATUS disk_initialize(BYTE pdrv)
{
    if (pdrv != 0u) return STA_NOINIT;
    if (boot_sdio_init() != 0) return STA_NOINIT;
    return 0;
}

DRESULT disk_read(BYTE pdrv, BYTE *buff, LBA_t sector, UINT count)
{
    if (pdrv != 0u || !buff || count == 0u) return RES_PARERR;
    if (!boot_sdio_is_ready()) return RES_NOTRDY;

    for (UINT i = 0; i < count; i++) {
        if (boot_sdio_read_blocks(s_buf, (uint32_t)(sector + i), 1u) != 0) {
            return RES_ERROR;
        }
        memcpy(buff + i * BOOT_SECTOR_SIZE, s_buf, BOOT_SECTOR_SIZE);
    }
    return RES_OK;
}

DRESULT disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count)
{
    (void)pdrv;
    (void)buff;
    (void)sector;
    (void)count;
    return RES_WRPRT;
}

DRESULT disk_ioctl(BYTE pdrv, BYTE cmd, void *buff)
{
    if (pdrv != 0u) return RES_PARERR;

    switch (cmd) {
    case CTRL_SYNC:
        return RES_OK;

    case GET_SECTOR_COUNT:
        if (!buff) return RES_PARERR;
        *(DWORD *)buff = boot_sdio_get_block_count();
        return (*(DWORD *)buff) ? RES_OK : RES_ERROR;

    case GET_SECTOR_SIZE:
        if (!buff) return RES_PARERR;
        *(WORD *)buff = BOOT_SECTOR_SIZE;
        return RES_OK;

    case GET_BLOCK_SIZE:
        if (!buff) return RES_PARERR;
        *(DWORD *)buff = 1u;
        return RES_OK;

    default:
        return RES_PARERR;
    }
}
