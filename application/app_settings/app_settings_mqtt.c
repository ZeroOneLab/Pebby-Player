/**
 * @file    app_settings_mqtt.c
 * @brief   MQTT 身份参数组实现 —— 客户端 ID / 用户名 / 设备密钥注册/加载/保存
 */

#include "app_settings_mqtt.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"

#if APP_MQTT_EN

#include "settings_svc.h"
#include "nvs_svc.h"

#define LOG_TAG "app_settings_mqtt"
#include "log_svc.h"

#include "error_code.h"

/* ================================================================
 *  参数组与数据
 * ================================================================ */

/* 参数项 ID（组内表下标） */
enum {
    MQTT_SETTING_CLIENT = 0,    /**< mqtt.client   */
    MQTT_SETTING_USERNAME,      /**< mqtt.username */
    MQTT_SETTING_SECRET,        /**< mqtt.secret   */
};

static settings_group_t s_mqtt_group;   /**< MQTT 身份参数组（本组 save 使用） */

static char s_mqtt_client[64]   = APP_MQTT_CLIENT;
static char s_mqtt_username[32] = APP_MQTT_USERNAME;
static char s_mqtt_secret[128]  = APP_MQTT_SECRET;

/* ================================================================
 *  参数表
 * ================================================================ */

static const param_item_t s_mqtt_settings[] = {
    PARAM_STR("mqtt.client",   s_mqtt_client,   APP_MQTT_CLIENT,   NULL),
    PARAM_STR("mqtt.username", s_mqtt_username, APP_MQTT_USERNAME, NULL),
    PARAM_STR("mqtt.secret",   s_mqtt_secret,   APP_MQTT_SECRET,   NULL),
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 注册并加载 MQTT 身份参数组（默认值或存储值） */
void app_settings_mqtt_init(void)
{
    nvs_store_t *store;
    int ret;

    /* 按名获取存储（幂等 open）；未就绪时降级为仅默认值 */
    store = nvs_svc_store_open(APP_STORAGE_PARAM_STORE_NAME, APP_STORAGE_PARAM_PARTITION);

    ret = settings_svc_register(&s_mqtt_group, store, s_mqtt_settings,
                                (uint16_t)(sizeof(s_mqtt_settings) / sizeof(s_mqtt_settings[0])));
    if (ret != ERR_OK) {
        LOG_E("settings_svc_register failed (%d)", ret);
        return;
    }

    ret = settings_svc_load(&s_mqtt_group);
    if (ret != ERR_OK) {
        LOG_E("settings_svc_load failed (%d)", ret);
        return;
    }

    LOG_I("load \"mqtt.client\" = %s", s_mqtt_client);
}

/* 获取当前 MQTT 客户端 ID */
const char *app_settings_mqtt_client(void)
{
    return s_mqtt_client;
}

/* 获取当前 MQTT 用户名 */
const char *app_settings_mqtt_username(void)
{
    return s_mqtt_username;
}

/* 获取当前设备密钥 */
const char *app_settings_mqtt_secret(void)
{
    return s_mqtt_secret;
}

/* 写入并持久化 MQTT 连接身份（保存后重启生效） */
int app_settings_mqtt_set(const char *client, const char *username,
                          const char *secret)
{
    int ret;

    if (!client || !username || !secret) return ERR_PARAM;
    if (strlen(client) >= sizeof(s_mqtt_client)) return ERR_RANGE;
    if (strlen(username) >= sizeof(s_mqtt_username)) return ERR_RANGE;
    if (strlen(secret) >= sizeof(s_mqtt_secret)) return ERR_RANGE;

    snprintf(s_mqtt_client, sizeof(s_mqtt_client), "%s", client);
    snprintf(s_mqtt_username, sizeof(s_mqtt_username), "%s", username);
    snprintf(s_mqtt_secret, sizeof(s_mqtt_secret), "%s", secret);

    ret = settings_svc_save(&s_mqtt_group, MQTT_SETTING_CLIENT);
    if (ret != ERR_OK) return ret;

    ret = settings_svc_save(&s_mqtt_group, MQTT_SETTING_USERNAME);
    if (ret != ERR_OK) return ret;

    return settings_svc_save(&s_mqtt_group, MQTT_SETTING_SECRET);
}

#endif /* APP_MQTT_EN */
