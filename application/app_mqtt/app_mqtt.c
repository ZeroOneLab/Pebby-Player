/**
 * @file    app_mqtt.c
 * @brief   云接入主流程 —— 连接装配 + 应用任务 + 周期上报 + 下行应答
 *
 * 三条链路：
 *   上行：mqtt_prop_report_due() → mqtt_cloud_pack_report() → mqtt_client_publish()
 *   下行：mqtt_client 回调 → mqtt_cloud_handle_downlink() → mqtt_cloud_pack_reply() → publish
 *   连接：客户端内部任务自愈重连，状态变化回调 app_mqtt_event()
 */

#include "app_mqtt.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"

#define LOG_TAG "app_mqtt"
#include "log_svc.h"

#include "common.h"
#include "error_code.h"
#include "os_svc.h"
#include "app_settings_mqtt.h"
#include "net_dev.h"
#include "app_mqtt_sensor.h"
#include "app_mqtt_ctrl.h"

#if APP_MQTT_CLOUD == APP_MQTT_CLOUD_ONENET
#include "onenet_mqtt.h"
#else
#error "APP_MQTT_CLOUD: no platform header mapped (see app_config.h)"
#endif

#if APP_MQTT_EN

static const mqtt_cloud_t *const APP_CLOUD = &mqtt_cloud_onenet;

/* ================================================================
 *  资源
 * ================================================================ */

/* 连接档：客户端只存指针，故必须是静态存储 */
static mqtt_conn_cfg_t s_conn;

/* 上行组包缓冲 */
static uint8_t s_mqtt_json_buf[1024];

/* 下行应答组包缓冲：与上行分开，两个任务各写各的 */
static uint8_t s_reply_buf[256];

/* ================================================================
 *  上行
 * ================================================================ */

/* 上报一张表：组包 → 发布 */
static void table_report(const mqtt_prop_table_t *tbl, mqtt_topic_t topic)
{
    uint16_t pkt_len = 0;
    int      pkt_id  = 0;
    int      ret;

    ret = mqtt_cloud_pack_report(APP_CLOUD, &s_conn, tbl,
                                 (char *)s_mqtt_json_buf, sizeof(s_mqtt_json_buf),
                                 &pkt_id, &pkt_len);
    if (ret != ERR_OK) {
        if (ret != ERR_EMPTY)
            LOG_W("%s: pack failed: %s", tbl->name, err_code_name(ret));
        return;
    }

    ret = mqtt_client_publish(mqtt_client_get_topic(&s_conn, topic),
                              s_mqtt_json_buf, pkt_len, 0u, 0u, 2000);
    if (ret == ERR_OK)
        LOG_D("%s: report id=%d, %u bytes", tbl->name, pkt_id,
              (unsigned)pkt_len);
    else
        LOG_W("%s: publish failed: %s", tbl->name, err_code_name(ret));
}

/* ================================================================
 *  下行：属性设置
 * ================================================================ */

static void on_property_set(const char *topic, const uint8_t *payload,
                            uint16_t len)
{
    uint16_t    reply_len = 0;
    int         id  = 0;
    int         code;
    const char *txt;
    int         ret;

    UNUSED(topic);

    ret = mqtt_cloud_handle_downlink(APP_CLOUD, app_mqtt_ctrl_table(),
                                     (const char *)payload, len, &id);
    switch (ret) {
    case ERR_OK:        code = 200; txt = "success";   break;
    case ERR_NOT_FOUND: code = 404; txt = "not found"; break;
    case ERR_FAIL:      code = 400; txt = "bad value"; break;
    default:
        LOG_W("downlink rejected: %s", err_code_name(ret));
        return;                                 /* 报文非法：不应答 */
    }

    if (mqtt_cloud_pack_reply(APP_CLOUD, (char *)s_reply_buf, sizeof(s_reply_buf),
                              id, code, txt, &reply_len) != ERR_OK)
        return;

    /* 回调运行在客户端任务上下文且不持锁：此处发布是安全的 */
    (void)mqtt_client_publish(mqtt_client_get_topic(&s_conn,
                                                    MQTT_TOPIC_PROPERTY_SET_REPLY),
                              s_reply_buf, reply_len, 0u, 0u, 2000);
    LOG_I("[RX] set id=%d -> %d (%s)", id, code, txt);
}

/* 上报应答 */
static void on_post_reply(const char *topic, const uint8_t *payload, uint16_t len)
{
    UNUSED(topic);
    LOG_D("[RX] post reply: %.*s", (int)len, (const char *)payload);
}

/* ================================================================
 *  连接状态回调（客户端任务触发，不持锁）
 * ================================================================ */

static void app_mqtt_event(mqtt_event_t ev)
{
    if (ev == MQTT_EV_CONNECTED) {
        LOG_I("cloud connected");
    } else if (ev == MQTT_EV_DISCONNECTED) {
        LOG_W("cloud offline");

        /* 会话已断开：重算凭据，客户端下一轮重连即用新凭据 */
        if (mqtt_cloud_init(APP_CLOUD, &s_conn) != ERR_OK)
            LOG_W("credential refresh failed");
    } else {
        LOG_W("unhandled mqtt event: %d", (int)ev);
    }
}

/* ================================================================
 *  应用任务
 * ================================================================ */

static void app_mqtt_task(void *arg)
{
    uint32_t prev = os_svc_get_tick_ms();

    UNUSED(arg);

    while (1) {
        if (mqtt_client_is_connected()) {
            if (mqtt_prop_report_due(app_mqtt_sensor_table()))
                table_report(app_mqtt_sensor_table(), MQTT_TOPIC_PROPERTY_POST);

            if (mqtt_prop_report_due(app_mqtt_ctrl_table()))
                table_report(app_mqtt_ctrl_table(), MQTT_TOPIC_PROPERTY_POST);
        }

        os_svc_task_delay_until(&prev, 100u);
    }
}

/* ================================================================
 *  装配：连接档 → 平台 init → 客户端 → 订阅 → 任务
 * ================================================================ */

int app_mqtt_init(void)
{
    mqtt_client_cfg_t cfg;
    net_dev_base_t   *dev;
    int               ret;

    /* 1) 连接身份：由应用填（broker 与主题由平台 init 填，password 由平台算） */
    memset(&s_conn, 0, sizeof(s_conn));
    s_conn.keepalive_s        = APP_MQTT_KEEPALIVE_S;
    s_conn.clean_session      = 1u;
    s_conn.credential_valid_s = APP_MQTT_VALID_S;
    (void)snprintf(s_conn.client_id, sizeof(s_conn.client_id), "%s",
                   app_settings_mqtt_client());
    (void)snprintf(s_conn.username, sizeof(s_conn.username), "%s",
                   app_settings_mqtt_username());
    (void)snprintf(s_conn.secret, sizeof(s_conn.secret), "%s",
                   app_settings_mqtt_secret());

    /* 2) 平台初始化：填 broker + 主题串 + 算凭据（可信时间未就绪时返回
     *    ERR_AGAIN，由应用任务在凭据为空时重试，不阻塞启动流程） */
    ret = mqtt_cloud_init(APP_CLOUD, &s_conn);
    if (ret != ERR_OK && ret != ERR_AGAIN) {
        LOG_E("cloud init failed: %s", err_code_name(ret));
        return ERR_FAIL;
    }
    if (ret == ERR_AGAIN)
        LOG_W("cloud init deferred: precondition not ready");

    /* 3) 网络设备 */
    dev = net_dev_registry_find(APP_NET0_DEV_NAME);
    if (dev == NULL) {
        LOG_E("net device \"%s\" not registered", APP_NET0_DEV_NAME);
        return ERR_NOT_FOUND;
    }

    /* 4) 客户端 */
    memset(&cfg, 0, sizeof(cfg));
    cfg.dev      = dev;
    cfg.on_event = app_mqtt_event;

    ret = mqtt_client_init(&s_conn, &cfg);
    if (ret != ERR_OK) {
        LOG_E("client init failed: %s", err_code_name(ret));
        return ERR_FAIL;
    }

    /* 5) 订阅由应用决定（客户端掉线重连后自动补订，故只登记这一次）。
     *    失败不算致命（掉线时仍可收发），但必须报出来：静默失败会表现为
     *    "下行永远没反应"，很难查 */
    {
        const char *t_set  = mqtt_client_get_topic(&s_conn,
                                                   MQTT_TOPIC_PROPERTY_SET);
        const char *t_prep = mqtt_client_get_topic(&s_conn,
                                                   MQTT_TOPIC_PROPERTY_POST_REPLY);

        if (t_set != NULL) {
            ret = mqtt_client_subscribe(t_set, 0u, on_property_set, NULL);
            if (ret != ERR_OK)
                LOG_E("subscribe \"%s\" failed: %s", t_set, err_code_name(ret));
        } else {
            LOG_E("property set topic not configured by cloud plugin");
        }

        if (t_prep != NULL) {
            ret = mqtt_client_subscribe(t_prep, 0u, on_post_reply, NULL);
            if (ret != ERR_OK)
                LOG_W("subscribe \"%s\" failed: %s", t_prep,
                      err_code_name(ret));
        }
    }

    /* 6) 应用任务：业务周期（凭据刷新 + 到期上报） */
    if (os_svc_task_create("app_mqtt", app_mqtt_task, NULL, 512u,
                           OS_PRIO_NORMAL) == NULL) {
        LOG_E("task create failed");
        return ERR_NO_MEM;
    }

    LOG_I("app_mqtt ready: %s:%u dev=%s cloud=%s", s_conn.host,
          (unsigned)s_conn.port, s_conn.client_id, APP_CLOUD->name);
    return ERR_OK;
}

#endif /* APP_MQTT_EN */
