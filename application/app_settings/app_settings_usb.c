/**
 * @file    app_settings_usb.c
 * @brief   虚拟串口和 USB 声卡连接偏好。实时会话不写入存储。
 */
#include "app_settings_usb.h"

#include <stddef.h>

#include "app_config.h"
#include "error_code.h"

#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
#include "os_svc.h"
#if APP_USB_VCP_EN
#include "usbd_cdc_if.h"
#endif
#if APP_USB_AUDIO_EN
static volatile uint8_t s_audio_auto; /* 仅在 NVS 提交成功后发布给主任务 */
#endif
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"
#include "settings_svc.h"

#if APP_USB_VCP_EN
static uint8_t s_cdc_enabled = APP_USB_CDC_DEFAULT;
#endif
#if APP_USB_AUDIO_EN
static uint8_t s_audio_saved;
#endif

enum {
#if APP_USB_VCP_EN
    USB_SETTING_CDC_ENABLED,
#endif
#if APP_USB_AUDIO_EN
    USB_SETTING_AUDIO_AUTO,
#endif
};

static settings_group_t s_usb_group;
static const param_item_t s_usb_settings[] = {
#if APP_USB_VCP_EN
    PARAM_U8("usb.cdc_enabled", s_cdc_enabled, APP_USB_CDC_DEFAULT, 0u, 1u, NULL),
#endif
#if APP_USB_AUDIO_EN
    PARAM_U8("usb.audio_auto", s_audio_saved, 0u, 0u, 1u, NULL),
#endif
};
#endif
static uint8_t s_initialized;
#endif

/* USB 接入总线前加载参数，失败时仍能使用默认通信状态。 */
int app_settings_usb_init(void)
{
#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
#if APP_STORAGE_PARAM_EN || APP_USB_VCP_EN
    int ret;
#endif
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (s_initialized) {
#if APP_STORAGE_PARAM_EN
        return s_usb_group.store ? ERR_OK : ERR_NOT_READY;
#else
        return ERR_OK;
#endif
    }
#if APP_STORAGE_PARAM_EN
    nvs_store_t *store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME,
                                          APP_STORAGE_PARAM_PARTITION);
    ret = settings_svc_register(&s_usb_group, store, s_usb_settings,
                               (uint16_t)(sizeof(s_usb_settings) / sizeof(s_usb_settings[0])));
    if (ret != ERR_OK) return ret;
    ret = settings_svc_load(&s_usb_group);
    if (ret != ERR_OK) return ret;
#if APP_USB_AUDIO_EN
    s_audio_auto = s_audio_saved;
#endif
#endif
#if APP_USB_VCP_EN
#if APP_STORAGE_PARAM_EN
    ret = usb_cdc_if_set_enabled(s_cdc_enabled);
#else
    ret = usb_cdc_if_set_enabled(APP_USB_CDC_DEFAULT);
#endif
    if (ret != ERR_OK) return ret;
#endif
    s_initialized = 1u;
#if APP_STORAGE_PARAM_EN
    return store ? ERR_OK : ERR_NOT_READY;
#else
    return ERR_OK;
#endif
#else
    return ERR_NOT_SUPPORT;
#endif
}

/* 界面从数据面回读实际状态。 */
uint8_t app_settings_usb_get_enabled(void)
{
#if APP_USB_VCP_EN
    return usb_cdc_if_is_enabled();
#else
    return 0u;
#endif
}

/* 保存成功后才切换通信，避免保存失败造成界面与重启状态不一致。 */
int app_settings_usb_set_enabled(uint8_t enabled)
{
#if APP_USB_VCP_EN
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (enabled > 1u) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
#if APP_STORAGE_PARAM_EN
    uint8_t previous = s_cdc_enabled;
    int ret;
    s_cdc_enabled = enabled;
    ret = settings_svc_save(&s_usb_group, USB_SETTING_CDC_ENABLED);
    if (ret != ERR_OK) {
        s_cdc_enabled = previous;
        return ret;
    }
#endif
    return usb_cdc_if_set_enabled(enabled);
#else
    (void)enabled;
    return ERR_NOT_SUPPORT;
#endif
}

#if APP_USB_AUDIO_EN
uint8_t app_settings_usb_audio_auto(void)
{
    return s_audio_auto;
}

int app_settings_usb_set_audio_auto(uint8_t enabled)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (enabled > 1u) return ERR_PARAM;
    if (!s_initialized) return ERR_NOT_READY;
    if (enabled == s_audio_auto) return ERR_OK;
#if APP_STORAGE_PARAM_EN
    s_audio_saved = enabled;
    int rc = settings_svc_save(&s_usb_group, USB_SETTING_AUDIO_AUTO);
    if (rc != ERR_OK) {
        s_audio_saved = s_audio_auto;
        return rc;
    }
#endif
    s_audio_auto = enabled;
    return ERR_OK;
}
#endif

/* 恢复参数默认值，不切换 USB 模式。 */
int app_settings_usb_reset(void)
{
#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
    int ret = ERR_OK;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_initialized) return ERR_NOT_READY;
#if APP_STORAGE_PARAM_EN
    if (!s_usb_group.store) return ERR_NOT_READY;
    ret = settings_svc_reset_all(&s_usb_group);
#endif
#if APP_USB_AUDIO_EN
    if (ret == ERR_OK) s_audio_auto = 0u;
#endif
#if APP_USB_VCP_EN
#if APP_STORAGE_PARAM_EN
    int cdc_ret = usb_cdc_if_set_enabled(s_cdc_enabled);
#else
    int cdc_ret = usb_cdc_if_set_enabled(APP_USB_CDC_DEFAULT);
#endif
    if (ret == ERR_OK) ret = cdc_ret;
#endif
    return ret;
#else
    return ERR_NOT_SUPPORT;
#endif
}
