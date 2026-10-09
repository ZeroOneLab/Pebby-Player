/**
 * @file    hw_config.h
 * @brief   USB-FS-Device 适配接口 —— 板级钩子与端点数据处理声明
 *
 * 实现归属：
 *  - 板级钩子（USB_Cable_Config / Get_SerialNum / LED 指示）→ board/bsp/bsp_usb.c
 *  - MSC 介质访问层（MAL_*、USB_MSC_OnEject）→ framework/services/usb/msc/usb_msc_if.c
 *  - CDC 端点数据处理（USB_CDC_Data_Out / USB_CDC_Data_In）→ framework/services/usb/cdc/usb_cdc_if.c
 */

#ifndef HW_CONFIG_H
#define HW_CONFIG_H

#include "stm32f10x.h"
#include "app_config.h"

#define BULK_MAX_PACKET_SIZE            0x00000040      /**< @brief 批量端点最大包长（字节） */

void USB_Cable_Config(FunctionalState NewState);
void Get_SerialNum(void);
void Led_RW_ON(void);
void Led_RW_OFF(void);
void USB_NotConfigured_LED(void);
void Enter_LowPowerMode(void);
void Leave_LowPowerMode(void);

/* MSC 主机弹出通知（SCSI START STOP UNIT, LoEj=1；USB 中断上下文调用） */
void USB_MSC_OnEject(uint8_t lun);

#if APP_USB_VCP_EN
/* CDC 数据接收（EP4 OUT，USB 中断上下文调用） */
void USB_CDC_Data_Out(void);
/* CDC 发送完成（EP5 IN，USB 中断上下文调用） */
void USB_CDC_Data_In(void);
#endif

#endif /* HW_CONFIG_H */
