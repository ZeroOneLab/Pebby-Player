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
#define USBD_READER_STRING         "SD Reader"
#define USBD_CONSOLE_STRING        "CDC ACM"

static const uint8_t s_reader_class[] = { 0x00u, 0x00u, 0x00u };
#if APP_USB_VCP_EN
#ifdef USE_USBD_COMPOSITE
static const uint8_t s_console_class[] = { 0xefu, 0x02u, 0x01u }; /* CDC IAD */
#else
static const uint8_t s_console_class[] = { 0x02u, 0x02u, 0x00u };
#endif
#endif
#if APP_USB_AUDIO_EN
static const uint8_t s_audio_class[] = { USBD_AUDIO_CLASS };
#endif

static uint8_t s_device_desc[USB_LEN_DEV_DESC] = {
    USB_LEN_DEV_DESC, USB_DESC_TYPE_DEVICE,
    0x00u, 0x02u,                 /* USB 2.0 */
    0x00u, 0x00u, 0x00u,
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
    const uint8_t *device_class = s_reader_class;
    uint16_t pid = USBD_PID;
    (void)speed;
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) {
        device_class = s_audio_class;
        pid = USBD_AUDIO_PID;
    }
#endif
#if APP_USB_VCP_EN
    if (usb_device_mode() == USB_DEVICE_MODE_CONSOLE) device_class = s_console_class;
#endif
    memcpy(&s_device_desc[4], device_class, sizeof(s_reader_class));
    s_device_desc[10] = LOBYTE(pid);
    s_device_desc[11] = HIBYTE(pid);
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
#if APP_USB_VCP_EN
    if (usb_device_mode() == USB_DEVICE_MODE_CONSOLE)
        return string_desc(APP_PRODUCT_MODEL " " USBD_CONSOLE_STRING, len);
#endif
    return string_desc(APP_PRODUCT_MODEL " " USBD_READER_STRING, len);
}
static uint8_t *serial_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    string_desc(bsp_system_get_chip_id(), len);
#if APP_USB_VCP_EN && APP_USB_MSC_EN
    /* 两种数据会话共用开发 PID。串口加后缀，避免主机复用读卡器的设备实例。 */
    if (usb_device_mode() == USB_DEVICE_MODE_CONSOLE && *len + 4u <= sizeof(s_string_desc)) {
        memcpy(&s_string_desc[*len], "-\0C", 4u);
        *len += 4u;
        s_string_desc[0] = (uint8_t)*len;
    }
#endif
    return s_string_desc;
}
static uint8_t *configuration_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO)
        return string_desc(USBD_AUDIO_CONFIG_STRING, len);
#endif
#if APP_USB_VCP_EN
    if (usb_device_mode() == USB_DEVICE_MODE_CONSOLE)
        return string_desc(USBD_CONSOLE_STRING, len);
#endif
    return string_desc(USBD_READER_STRING, len);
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
