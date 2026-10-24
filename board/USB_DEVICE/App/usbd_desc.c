/**
 * @file    usbd_desc.c
 * @brief   FS CDC/MSC 设备描述符。VID/PID 为 ST 示例开发标识，非本产品的量产授权。
 */
#include "app_config.h"
#if APP_USB_EN
#include "usbd_desc.h"
#include "usbd_ctlreq.h"
#include "bsp_system.h"

/* ST 示例开发标识；正式发布前须换成项目有权使用的 VID/PID。 */
#define USBD_VID                   0x0483u
#define USBD_PID                   0x5740u
#define USBD_LANGID_STRING         0x0409u
#define USBD_MANUFACTURER_STRING   "Pebby"
#ifdef USE_USBD_COMPOSITE
#define USBD_FUNCTION_STRING       "CDC + SD Reader"
#elif APP_USB_VCP_EN
#define USBD_FUNCTION_STRING       "CDC ACM"
#else
#define USBD_FUNCTION_STRING       "SD Reader"
#endif
#define USBD_PRODUCT_STRING        APP_PRODUCT_MODEL " " USBD_FUNCTION_STRING
#define USBD_CONFIGURATION_STRING  USBD_FUNCTION_STRING
#define USBD_INTERFACE_STRING      USBD_FUNCTION_STRING

static uint8_t s_device_desc[USB_LEN_DEV_DESC] = {
    USB_LEN_DEV_DESC, USB_DESC_TYPE_DEVICE,
    0x00u, 0x02u,                 /* USB 2.0 */
#ifdef USE_USBD_COMPOSITE
    0xefu, 0x02u, 0x01u,         /* IAD 复合设备 */
#elif APP_USB_VCP_EN
    0x02u, 0x02u, 0x00u,
#else
    0x00u, 0x00u, 0x00u,         /* 类由接口描述符声明 */
#endif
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
    return string_desc(USBD_PRODUCT_STRING, len);
}
static uint8_t *serial_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    return string_desc(bsp_system_get_chip_id(), len);
}
static uint8_t *configuration_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    return string_desc(USBD_CONFIGURATION_STRING, len);
}
static uint8_t *interface_desc(USBD_SpeedTypeDef speed, uint16_t *len)
{
    (void)speed;
    return string_desc(USBD_INTERFACE_STRING, len);
}
USBD_DescriptorsTypeDef g_usb_descriptors = {
    device_desc, lang_desc, manufacturer_desc, product_desc,
    serial_desc, configuration_desc, interface_desc
};
#endif /* APP_USB_EN */
