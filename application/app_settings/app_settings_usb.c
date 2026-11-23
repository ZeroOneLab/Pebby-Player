/**
 * @file    app_settings_usb.c
 * @brief   USB 虚拟串口和声卡音量参数组
 */
#include "app_settings_usb.h"

#include <stddef.h>

#include "app_config.h"
#include "error_code.h"

#if APP_USB_VCP_EN || APP_USB_AUDIO_EN
#include "os_svc.h"
#if APP_USB_AUDIO_EN
#include "usb_audio_svc.h"
static uint8_t s_audio_volume = APP_USB_AUDIO_VOLUME_DEFAULT;
#endif
#if APP_USB_VCP_EN
#include "usbd_cdc_if.h"
#endif
#if APP_STORAGE_PARAM_EN
#include "nvs_svc.h"
#include "settings_svc.h"

#if APP_USB_VCP_EN
static uint8_t s_cdc_enabled = 1u;
#endif
#if APP_USB_AUDIO_EN
static void audio_volume_apply(const param_item_t *item)
{
    usb_audio_svc_set_volume(*(const uint8_t *)item->var);
}
#endif

enum {
#if APP_USB_VCP_EN
    USB_SETTING_CDC_ENABLED,
#endif
#if APP_USB_AUDIO_EN
    USB_SETTING_AUDIO_VOLUME,
#endif
};

static settings_group_t s_usb_group;
static const param_item_t s_usb_settings[] = {
#if APP_USB_VCP_EN
    PARAM_U8("usb.cdc_enabled", s_cdc_enabled, 1u, 0u, 1u, NULL),
#endif
#if APP_USB_AUDIO_EN
    PARAM_U8("usb.audio_volume", s_audio_volume, APP_USB_AUDIO_VOLUME_DEFAULT,
             0u, AUDIO_DEV_VOLUME_MAX, audio_volume_apply),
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
#endif
#if APP_USB_VCP_EN
#if APP_STORAGE_PARAM_EN
    ret = usb_cdc_if_set_enabled(s_cdc_enabled);
#else
    ret = usb_cdc_if_set_enabled(1u);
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
uint8_t app_settings_usb_get_audio_volume(void)
{
    return s_audio_volume;
}

void app_settings_usb_set_audio_volume(uint8_t volume)
{
    if (volume > AUDIO_DEV_VOLUME_MAX) return;
    s_audio_volume = volume;
    usb_audio_svc_set_volume(volume);
}

int app_settings_usb_save_audio_volume(void)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_initialized) return ERR_NOT_READY;
#if APP_STORAGE_PARAM_EN
    return settings_svc_save(&s_usb_group, USB_SETTING_AUDIO_VOLUME);
#else
    return ERR_OK;
#endif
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
#if APP_USB_VCP_EN
    int cdc_ret = usb_cdc_if_set_enabled(s_cdc_enabled);
    if (ret == ERR_OK) ret = cdc_ret;
#endif
#else
#if APP_USB_AUDIO_EN
    app_settings_usb_set_audio_volume(APP_USB_AUDIO_VOLUME_DEFAULT);
#endif
#if APP_USB_VCP_EN
    ret = usb_cdc_if_set_enabled(1u);
#endif
#endif
    return ret;
#else
    return ERR_NOT_SUPPORT;
#endif
}
