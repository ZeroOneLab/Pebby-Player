/**
 * @file    app_settings_net.c
 * @brief   网络参数组实现 —— WiFi 凭据注册/加载/保存
 */

#include "app_settings_net.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"

#include "settings_svc.h"
#include "nvs_svc.h"

#define LOG_TAG "app_settings_net"
#include "log_svc.h"

#include "error_code.h"

/* ================================================================
 *  参数组与数据
 * ================================================================ */

#define WIFI_SSID_BUF_SIZE      33u     /**< SSID 缓冲区（32 字符 + '\0'） */
#define WIFI_PWD_BUF_SIZE       65u     /**< 密码缓冲区（64 字符 + '\0'） */

/* 参数项 ID（组内表下标） */
enum {
    NET_SETTING_SSID = 0,   /**< net.ssid */
    NET_SETTING_PWD,        /**< net.pwd  */
};

static settings_group_t s_net_group;   /**< 网络参数组（本组 save 使用） */

static char s_wifi_ssid[WIFI_SSID_BUF_SIZE] = APP_NET0_WIFI_SSID;
static char s_wifi_pwd[WIFI_PWD_BUF_SIZE]  = APP_NET0_WIFI_PASSWORD;

/* ================================================================
 *  参数表
 * ================================================================ */

static const param_item_t s_net_settings[] = {
    PARAM_STR("net.ssid", s_wifi_ssid, APP_NET0_WIFI_SSID,     NULL),
    PARAM_STR("net.pwd",  s_wifi_pwd,  APP_NET0_WIFI_PASSWORD, NULL),
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 注册并加载网络参数组（默认值或存储值） */
void app_settings_net_init(void)
{
    nvs_store_t *store;
    int ret;

    /* 按名获取存储（幂等 open）；未就绪时降级为仅默认值 */
    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);

    ret = settings_svc_register(&s_net_group, store, s_net_settings,
                                (uint16_t)(sizeof(s_net_settings) / sizeof(s_net_settings[0])));
    if (ret != ERR_OK) {
        LOG_E("settings_svc_register failed (%d)", ret);
        return;
    }

    ret = settings_svc_load(&s_net_group);
    if (ret != ERR_OK) {
        LOG_E("settings_svc_load failed (%d)", ret);
        return;
    }

    LOG_I("load \"net.ssid\" = %s", s_wifi_ssid);
}

/* 获取当前 SSID */
const char *app_settings_net_ssid(void)
{
    return s_wifi_ssid;
}

/* 获取当前密码 */
const char *app_settings_net_pwd(void)
{
    return s_wifi_pwd;
}

/* 写入并持久化 WiFi 凭据（保存后重启生效） */
int app_settings_net_set_wifi(const char *ssid, const char *pwd)
{
    int ret;

    if (!ssid || !pwd) return ERR_PARAM;
    if (strlen(ssid) >= sizeof(s_wifi_ssid)) return ERR_RANGE;
    if (strlen(pwd) >= sizeof(s_wifi_pwd)) return ERR_RANGE;

    snprintf(s_wifi_ssid, sizeof(s_wifi_ssid), "%s", ssid);
    snprintf(s_wifi_pwd, sizeof(s_wifi_pwd), "%s", pwd);

    ret = settings_svc_save(&s_net_group, NET_SETTING_SSID);
    if (ret != ERR_OK) return ret;

    return settings_svc_save(&s_net_group, NET_SETTING_PWD);
}
