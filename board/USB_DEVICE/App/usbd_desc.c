/**
 * @file    usbd_desc.c
 * @brief   FS USB 设备描述符。开发标识使用 ST VID。
 */
#include "app_config.h"
#if APP_USB_EN
#include "usb_device.h"
#include "usbd_desc.h"
#include "usbd_ctlreq.h"
#include "bsp_system.h"

/* 正式发布前须换成项目有权使用的 VID/PID。 */
#define USBD_VID                   0x0483u
#define USBD_LANGID_STRING         0x0409u
#define USBD_MANUFACTURER_STRING   "Pebby"
#define USBD_PID                   0x5740u
#if APP_USB_VCP_EN
#define USBD_AUDIO_PID             0x5731u
#define USBD_AUDIO_CLASS           0xefu, 0x02u, 0x01u
#define USBD_AUDIO_CONFIG_STRING   "USB Audio + CDC"
#else
#define USBD_AUDIO_PID             0x5730u
#define USBD_AUDIO_CLASS           0x00u, 0x00u, 0x00u
#define USBD_AUDIO_CONFIG_STRING   "USB Audio"
#endif
#define USBD_AUDIO_STRING          "USB Audio"
#if APP_USB_VCP_EN && APP_USB_MSC_EN
#define USBD_FUNCTION_STRING       "CDC + SD Reader"
#elif APP_USB_VCP_EN
#define USBD_FUNCTION_STRING       "CDC ACM"
#else
#define USBD_FUNCTION_STRING       "SD Reader"
#endif
#ifdef USE_USBD_COMPOSITE
#define USBD_DEVICE_CLASS          0xefu, 0x02u, 0x01u  /* IAD 复合设备 */
#elif APP_USB_VCP_EN
#define USBD_DEVICE_CLASS          0x02u, 0x02u, 0x00u
#else
#define USBD_DEVICE_CLASS          0x00u, 0x00u, 0x00u
#endif

#if APP_USB_AUDIO_EN
static const uint8_t s_data_class[] = { USBD_DEVICE_CLASS };
static const uint8_t s_audio_class[] = { USBD_AUDIO_CLASS };
#endif

static uint8_t s_device_desc[USB_LEN_DEV_DESC] = {
    USB_LEN_DEV_DESC, USB_DESC_TYPE_DEVICE,
    0x00u, 0x02u,                 /* USB 2.0 */
    USBD_DEVICE_CLASS,
    USB_MAX_EP0_SIZE,
    LOBYTE(USBD_VID), HIBYTE(USBD_VID),
    LOBYTE(USBD_PID), HIBYTE(USBD_PID),
    0x00u, 0x01u,
    USBD_IDX_MFC_STR, USBD_IDX_PRODUCT_STR, USBD_IDX_SERIAL_STR,
    USBD_MAX_NUM_CONFIGURATION
};
static uint8_t s_lang_desc[USB_LEN_LANGID_STR_DESC] = {
    USB_LEN_LANGID_STR_DESC, USB_DESC_TYPE_STRING,
    LOBYTE(USBD_LANGID_STRING), HIBYTE(USBD_LANGID_STRING)
};
static uint8_t s_string_desc[USBD_MAX_STR_DESC_SIZ];

static uint8_t *device_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) {
        memcpy(&s_device_desc[4], s_audio_class, sizeof(s_audio_class));
        s_device_desc[10] = LOBYTE(USBD_AUDIO_PID);
        s_device_desc[11] = HIBYTE(USBD_AUDIO_PID);
    } else {
        memcpy(&s_device_desc[4], s_data_class, sizeof(s_data_class));
        s_device_desc[10] = LOBYTE(USBD_PID);
        s_device_desc[11] = HIBYTE(USBD_PID);
    }
#endif
    *len = sizeof(s_device_desc);
    return s_device_desc;
}
static uint8_t *lang_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    *len = sizeof(s_lang_desc);
    return s_lang_desc;
}
static uint8_t *string_desc(const char *text, uint16_t *len)
{
    USBD_GetString((uint8_t *)text, s_string_desc, len);
    return s_string_desc;
}
static uint8_t *manufacturer_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    return string_desc(USBD_MANUFACTURER_STRING, len);
}
static uint8_t *product_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO)
        return string_desc(APP_PRODUCT_MODEL " " USBD_AUDIO_STRING, len);
#endif
    return string_desc(APP_PRODUCT_MODEL " " USBD_FUNCTION_STRING, len);
}
static uint8_t *serial_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    return string_desc(bsp_system_get_chip_id(), len);
}
static uint8_t *configuration_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO)
        return string_desc(USBD_AUDIO_CONFIG_STRING, len);
#endif
    return string_desc(USBD_FUNCTION_STRING, len);
}
static uint8_t *interface_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    return configuration_desc(speed, len);
}
USBD_DescriptorsTypeDef g_usb_descriptors = {
    device_desc, lang_desc, manufacturer_desc, product_desc,
    serial_desc, configuration_desc, interface_desc
};
#endif /* APP_USB_EN */
