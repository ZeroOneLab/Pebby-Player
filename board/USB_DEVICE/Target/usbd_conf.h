/**
 * @file    usbd_conf.h
 * @brief   ST USB Device v2.11.6 FS 类配置，沿用现有 HAL 与时基。
 * @note    上游 Core/Class 保持原样；许可证见组件根目录 LICENSE.md。
 */
#ifndef USBD_CONF_H
#define USBD_CONF_H
#include <stdint.h>
#include <string.h>
#include "stm32f4xx_hal.h"
#include "app_config.h"

#if APP_USB_VCP_EN && (APP_USB_MSC_EN || APP_USB_AUDIO_EN)
#define USE_USBD_COMPOSITE
#define USBD_MAX_SUPPORTED_CLASS      2U
#define USBD_MAX_NUM_INTERFACES        (APP_USB_AUDIO_EN ? 4U : 3U)
#define USBD_CMPSIT_ACTIVATE_CDC      1U
#define USBD_CMPSIT_ACTIVATE_MSC      APP_USB_MSC_EN
#define USBD_COMPOSITE_USE_IAD        1U
#define USBD_CMPST_MAX_CONFDESC_SZ    128U
#else
#define USBD_MAX_SUPPORTED_CLASS      1U
#define USBD_MAX_NUM_INTERFACES       ((APP_USB_VCP_EN || APP_USB_AUDIO_EN) ? 2U : 1U)
#endif
#define USB_CDC_CLASS_ID              0U
#define USB_MSC_CLASS_ID              (APP_USB_VCP_EN ? 1U : 0U)
#define MSC_EPIN_ADDR                 0x83U
#define MSC_EPOUT_ADDR                0x03U
#define USB_AUDIO_CLASS_ID            0U
#define USB_AUDIO_CDC_CLASS_ID        1U
#if APP_USB_AUDIO_EN
uint8_t *usb_device_audio_rx_buffer(void);
#endif
#if APP_USB_AUDIO_EN && APP_USB_VCP_EN
/* 声卡与 MSC 分属不同配置，并在两种模式间复用 EP3。 */
#define USB_AUDIO_DATA_EP             0x03U
#define USB_AUDIO_FEEDBACK_EP         0x83U
#define USB_AUDIO_CONFIG_BUF_SIZE      188U
uint8_t *usb_device_audio_config_buffer(void);
#else
#define USB_AUDIO_DATA_EP             0x01U
#define USB_AUDIO_FEEDBACK_EP         0x81U
#endif
#define MSC_BOT_MAX_LUN               0U
/* 单次介质回调的字节数。512B 时每块都要一次 SD 单块写并等卡编程完成，
   放大可摊薄每次调用的固定开销。2048 与 64KB 堆并存；4096 需再让 4KB 静态 RAM，
   而堆压到 60KB 会导致切歌内存不足，故取 2048。 */
#define MSC_MEDIA_PACKET              APP_USB_MSC_IO_BYTES
#define USBD_MAX_NUM_CONFIGURATION    1U
#define USBD_MAX_STR_DESC_SIZ         128U
/* 电池可独立供电；不能据此假定已完成 VBUS 接入合规验证。 */
#define USBD_SELF_POWERED             1U
#define USBD_DEBUG_LEVEL              0U
#define USBD_LPM_ENABLED              0U
#define USBD_SUPPORT_USER_STRING_DESC 0U
#define USBD_CLASS_USER_STRING_DESC   0U
#define USBD_CLASS_BOS_ENABLED        0U
#define USBD_USER_REGISTER_CALLBACK   0U
#define USBD_CDC_INTERVAL             2000U
#define USBD_MAX_POWER                250U

/* CDC 队列容量，单位为字节；须为 2 的幂且至少容纳一个 FS 包。 */
#define USBD_CDC_TX_BUFFER_SIZE       256U
#define USBD_CDC_RX_BUFFER_SIZE       256U

/* 类静态内存池；枚举发生在 ISR，不使用 RTOS/C 堆。 */
void *usb_device_static_alloc(uint32_t size);
void usb_device_static_free(void *ptr);
#define USBD_malloc usb_device_static_alloc
#define USBD_free   usb_device_static_free
#define USBD_memset memset
#define USBD_memcpy memcpy
#define USBD_Delay  HAL_Delay
#define USBD_UsrLog(...) ((void)0)
#define USBD_ErrLog(...) ((void)0)
#define USBD_DbgLog(...) ((void)0)
#endif /* USBD_CONF_H */
