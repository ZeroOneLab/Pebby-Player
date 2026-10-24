/**
 * @file    usbd_storage_if.h
 * @brief   ST MSC 存储回调声明；介质策略见 usb_msc_svc.h
 */
#ifndef USBD_STORAGE_IF_H
#define USBD_STORAGE_IF_H

#include "app_config.h"

#if APP_USB_MSC_EN

#include "usbd_msc.h"

/* LUN0 存储回调；由 usb_device.c 注册到 MSC 类。 */
extern USBD_StorageTypeDef USBD_Storage_Interface_fops_FS;

#endif /* APP_USB_MSC_EN */

#endif /* USBD_STORAGE_IF_H */
