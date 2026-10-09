/*-----------------------------------------------------------------------*/
/* Low level disk I/O module SKELETON for FatFs     (C)ChaN, 2019        */
/*-----------------------------------------------------------------------*/
/* If a working storage control module is available, it should be        */
/* attached to the FatFs via a glue function rather than modifying it.   */
/* This is an example of glue functions to attach various exsisting      */
/* storage control modules to the FatFs module with a defined API.       */
/*-----------------------------------------------------------------------*/

#include "ff.h"			/* Obtains integer types */
#include "diskio.h"		/* Declarations of disk functions */

#include "sd_dev.h"
#include "app_config.h"

/* Definitions of physical drive number for each drive */
#define DEV_SD      0   /* SD卡 */

static sd_dev_t *dev = 0;  /**< SD 设备指针（diskio.c 内部使用） */

/*-----------------------------------------------------------------------*/
/* Get Drive Status                                                      */
/*-----------------------------------------------------------------------*/

DSTATUS disk_status (
	BYTE pdrv		/* Physical drive nmuber to identify the drive */
)
{
	switch (pdrv) {
	case DEV_SD : {
		return (dev && dev->info.block_count > 0) ? 0 : STA_NODISK;
	}
	}
	return STA_NOINIT;
}



/*-----------------------------------------------------------------------*/
/* Inidialize a Drive                                                    */
/*-----------------------------------------------------------------------*/

DSTATUS disk_initialize (
	BYTE pdrv				/* Physical drive nmuber to identify the drive */
)
{
	switch (pdrv) {
	case DEV_SD : {
		dev = sd_dev_registry_get(APP_SD0_DEV_NAME);
		return (dev) ? 0 : STA_NOINIT;
	}
	}
	return STA_NOINIT;
}



/*-----------------------------------------------------------------------*/
/* Read Sector(s)                                                        */
/*-----------------------------------------------------------------------*/

DRESULT disk_read (
	BYTE pdrv,		/* Physical drive nmuber to identify the drive */
	BYTE *buff,		/* Data buffer to store read data */
	LBA_t sector,	/* Start sector in LBA */
	UINT count		/* Number of sectors to read */
)
{
	switch (pdrv) {
	case DEV_SD : {
		return (dev && sd_dev_read_blocks(dev, buff, (uint32_t)sector, count) == ERR_OK) ? RES_OK : RES_ERROR;
	}
	}

	return RES_PARERR;
}



/*-----------------------------------------------------------------------*/
/* Write Sector(s)                                                       */
/*-----------------------------------------------------------------------*/

#if FF_FS_READONLY == 0

DRESULT disk_write (
	BYTE pdrv,			/* Physical drive nmuber to identify the drive */
	const BYTE *buff,	/* Data to be written */
	LBA_t sector,		/* Start sector in LBA */
	UINT count			/* Number of sectors to write */
)
{
	switch (pdrv) {
	case DEV_SD : {
		return (dev && sd_dev_write_blocks(dev, buff, (uint32_t)sector, count) == ERR_OK) ? RES_OK : RES_ERROR;
	}
	}

	return RES_PARERR;
}

#endif


/*-----------------------------------------------------------------------*/
/* Miscellaneous Functions                                               */
/*-----------------------------------------------------------------------*/

DRESULT disk_ioctl (
	BYTE pdrv,		/* Physical drive nmuber (0..) */
	BYTE cmd,		/* Control code */
	void *buff		/* Buffer to send/receive control data */
)
{
	switch (pdrv) {
	case DEV_SD : {
		if (!dev) return RES_PARERR;

		switch (cmd) {
		case CTRL_SYNC:
			return RES_OK;
		case GET_SECTOR_COUNT:
			*(DWORD *)buff = dev->info.block_count;
			return RES_OK;
		case GET_SECTOR_SIZE:
			*(WORD *)buff = (WORD)dev->info.block_size;
			return RES_OK;
		case GET_BLOCK_SIZE:
			*(DWORD *)buff = dev->info.block_size;
			return RES_OK;
		default:
			return RES_PARERR;
		}
	}
	}

	return RES_PARERR;
}
