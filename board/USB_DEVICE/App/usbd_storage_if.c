/**
 ******************************************************************************
 * @file    usbd_storage_if.c
 * @brief   ST MSC 存储回调 —— LUN0 只做转发，介质策略在 usb_msc_svc
 *
 * 本文件不识别卡、不挂载卷、不修改 MSC 内部状态；就绪/容量/块读写全部
 * 由 usb_msc_svc 提供。这样 USB 类只看到标准存储接口，产品策略集中在服务层。
 *
 * Copyright (c) 2026 STMicroelectronics.
 * All rights reserved.
 *
 * This software is licensed under terms that can be found in the LICENSE file
 * in the root directory of this software component.
 * If no LICENSE file comes with this software, it is provided AS-IS.
 ******************************************************************************
 */
#include "usbd_storage_if.h"

#if APP_USB_MSC_EN

#include <stddef.h>

#include "usb_msc_svc.h"
#include "usb_device.h"

#define STORAGE_LUN  0u

static int8_t STORAGE_Init_FS(uint8_t lun)
{
    (void)lun;
    /* 枚举只准备协议；识别卡由服务在任务上下文完成。 */
    return 0;
}

static int8_t STORAGE_IsReady_FS(uint8_t lun)
{
    return (lun == STORAGE_LUN && usb_msc_svc_media_ready()) ? 0 : -1;
}

static int8_t STORAGE_GetCapacity_FS(uint8_t lun, uint32_t *blocks, uint16_t *size)
{
    if (lun != STORAGE_LUN || blocks == NULL || size == NULL) return -1;
    return (int8_t)usb_msc_svc_media_capacity(blocks, size);
}

static int8_t STORAGE_IsWriteProtected_FS(uint8_t lun)
{
    (void)lun;
    return 0; /* 当前 SDIO 卡槽无写保护检测。 */
}

/* 工作任务已屏蔽 USB IRQ。CDC 可能是上次使用的类，返回前恢复它。 */
static void storage_complete(int result)
{
    uint32_t saved = g_usb_device.classId;
    g_usb_device.classId = USB_MSC_CLASS_ID;
    SCSI_CompleteIO(&g_usb_device, result);
    g_usb_device.classId = saved;
}

void USBD_MSC_CancelIO(void)
{
    usb_msc_svc_cancel();
}

static int8_t STORAGE_Read_FS(uint8_t lun, uint8_t *buf, uint32_t addr, uint16_t count)
{
    if (lun != STORAGE_LUN || buf == NULL) return -1;
    return usb_msc_svc_submit(0u, buf, addr, count, storage_complete) == 0 ?
           MSC_IO_PENDING : -1;
}

static int8_t STORAGE_Write_FS(uint8_t lun, uint8_t *buf, uint32_t addr, uint16_t count)
{
    if (lun != STORAGE_LUN || buf == NULL) return -1;
    return usb_msc_svc_submit(1u, buf, addr, count, storage_complete) == 0 ?
           MSC_IO_PENDING : -1;
}

static int8_t STORAGE_GetMaxLun_FS(void)
{
    return 0;
}

static int8_t STORAGE_Inquirydata_FS[36] = {
    0x00, (int8_t)0x80, 0x02, 0x02, 31, 0, 0, 0,
    'P','e','b','b','y',' ',' ',' ',
    'S','D',' ','C','a','r','d',' ','R','e','a','d','e','r',' ',' ',
    '1','.','0','0'
};

USBD_StorageTypeDef USBD_Storage_Interface_fops_FS = {
    STORAGE_Init_FS,
    STORAGE_GetCapacity_FS,
    STORAGE_IsReady_FS,
    STORAGE_IsWriteProtected_FS,
    STORAGE_Read_FS,
    STORAGE_Write_FS,
    STORAGE_GetMaxLun_FS,
    STORAGE_Inquirydata_FS
};

#endif /* APP_USB_MSC_EN */
