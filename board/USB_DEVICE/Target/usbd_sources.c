/**
 * @file    usbd_sources.c
 * @brief   未修改的 ST Core/Class 编译入口，按产品 USB 开关整体裁剪。
 * @note    Keil 直接链接无调用的 .o 也会检查其未解析符号；只关闭 port 会留下
 *          LL 未定义引用。集中在此选取上游源文件，不向上游插入产品宏或提供假桩。
 *          本翻译单元由工程登记；下列原文件不再重复单独编译。
 */
#include "app_config.h"
#if APP_USB_EN
#include "../../../framework/middleware/STM32_USB_Device/Core/Src/usbd_core.c"
#include "../../../framework/middleware/STM32_USB_Device/Core/Src/usbd_ctlreq.c"
#include "../../../framework/middleware/STM32_USB_Device/Core/Src/usbd_ioreq.c"
#if APP_USB_VCP_EN
#include "../../../framework/middleware/STM32_USB_Device/Class/CDC/Src/usbd_cdc.c"
#endif
#if APP_USB_MSC_EN
#include "../../../framework/middleware/STM32_USB_Device/Class/MSC/Src/usbd_msc.c"
#include "../../../framework/middleware/STM32_USB_Device/Class/MSC/Src/usbd_msc_bot.c"
#include "../../../framework/middleware/STM32_USB_Device/Class/MSC/Src/usbd_msc_scsi.c"
#include "../../../framework/middleware/STM32_USB_Device/Class/MSC/Src/usbd_msc_data.c"
#endif
#ifdef USE_USBD_COMPOSITE
#include "../../../framework/middleware/STM32_USB_Device/Class/CompositeBuilder/Src/usbd_composite_builder.c"
#endif
#endif /* APP_USB_EN */
