/**
 * @file    usb_conf.h
 * @brief   STM32 USB-FS middleware configuration（复合设备：MSC + CDC）
 *
 * 端点与 PMA 分配（PMA 共 512B；0x000 起为端点表，EP0~EP5 六个表项占 0x30）：
 *   0x030 EP0 RX 64B | 0x070 EP0 TX 64B
 *   0x0B0 EP1 TX 64B | 0x0F0 EP2 RX 64B（MSC 数据）
 *   0x130 EP3 TX 16B | 0x140 EP4 RX 64B | 0x180 EP5 TX 64B（CDC）
 */

#ifndef USB_CONF_H
#define USB_CONF_H

#include "app_config.h"

#define EP_NUM                          6u
#define BTABLE_ADDRESS                  0x00u
#define ENDP0_RXADDR                    0x30u
#define ENDP0_TXADDR                    0x70u
#define ENDP1_TXADDR                    0xB0u
#define ENDP2_RXADDR                    0xF0u
#define ENDP3_TXADDR                    0x130u
#define ENDP4_RXADDR                    0x140u
#define ENDP5_TXADDR                    0x180u

/* 配置描述符接口号（按启用功能组合：CDC 通信 / CDC 数据 / MSC） */
#if APP_USB_VCP_EN
#define USB_CDC_COMM_INTERFACE          0u
#define USB_CDC_DATA_INTERFACE          1u
#if APP_USB_MSC_EN
#define USB_MSC_INTERFACE               2u
#define USB_INTERFACE_NUM               3u
#else
#define USB_INTERFACE_NUM               2u
#endif
#elif APP_USB_MSC_EN
#define USB_MSC_INTERFACE               0u
#define USB_INTERFACE_NUM               1u
#else
#define USB_INTERFACE_NUM               0u
#endif

#define IMR_MSK (CNTR_CTRM  | CNTR_WKUPM | CNTR_SUSPM | CNTR_ERRM | \
                 CNTR_SOFM | CNTR_ESOFM | CNTR_RESETM)

/* 端点回调：EP1_IN / EP2_OUT 由 MSC 实现（usb_endp.c，APP_USB_MSC_EN=1 时）；
   EP3_IN 为 CDC 通知端点（设备不主动发送，无处理）；
   EP4_OUT / EP5_IN 由 CDC 实现（usb_endp.c，APP_USB_VCP_EN=1 时）；
   其余端点未使用 */
#define EP2_IN_Callback                 NOP_Process
#define EP3_IN_Callback                 NOP_Process
#define EP4_IN_Callback                 NOP_Process
#define EP6_IN_Callback                 NOP_Process
#define EP7_IN_Callback                 NOP_Process
#define EP1_OUT_Callback                NOP_Process
#define EP3_OUT_Callback                NOP_Process
#define EP5_OUT_Callback                NOP_Process
#define EP6_OUT_Callback                NOP_Process
#define EP7_OUT_Callback                NOP_Process
#if !APP_USB_MSC_EN
#define EP1_IN_Callback                 NOP_Process
#define EP2_OUT_Callback                NOP_Process
#endif
#if !APP_USB_VCP_EN
#define EP4_OUT_Callback                NOP_Process
#define EP5_IN_Callback                 NOP_Process
#endif

#endif /* USB_CONF_H */
