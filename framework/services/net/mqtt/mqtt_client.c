/**
 * @file    mqtt_client.c
 * @brief   MQTT 客户端实现 —— 会话生命周期 + 订阅路由 + 收信 + 连接事件
 *
 * 协议栈、TCP 连接与心跳都在模组 AT 固件里，本文件负责会话、收信、补订与状态检测。
 */

#include "mqtt_client.h"

#include <stdio.h>
#include <string.h>

#include "error_code.h"
#include "os_svc.h"
#include "net_svc.h"

#define LOG_TAG "mqtt_client"
#include "log_svc.h"

/* ================================================================
 *  时间常量
 * ================================================================ */

#define MQTT_TASK_PERIOD_MS     100u      /**< 任务空转节拍（ms）        */
#define MQTT_CONN_RETRY_MS      30000u    /**< 建连失败重试间隔（ms）    */
#define MQTT_STATE_POLL_MS      15000u    /**< 会话状态检测周期（ms）    */
#define MQTT_STOP_WAIT_MS       3000u     /**< 退出等待上限（ms）        */

/* ================================================================
 *  订阅登记表
 * ================================================================ */

typedef struct {
    char          filter[MQTT_SUB_FILTER_LEN]; /**< 主题过滤串（本模块自持）        */
    mqtt_msg_cb_t on_msg;   /**< 订阅回调，可 NULL（只订不处理）                 */
    void         *user;     /**< 回调透传                                        */
    uint8_t       qos;      /**< 订阅申请的 QoS（0/1/2）                         */
    uint8_t       active;   /**< 0 = 待退订；1 = 待订阅；2 = 模组已确认           */
    uint8_t       used;     /**< 1 = 槽位已被占用（含退订等待中，不可复用）        */
} mqtt_sub_t;

/* ================================================================
 *  客户端状态
 * ================================================================ */

static mqtt_conn_cfg_t  *s_conn;      /**< 连接档（调用方持有）            */
static net_dev_base_t   *s_dev;       /**< 网络设备（提供 mqtt_ops）       */
static mqtt_event_cb_t   s_on_event;  /**< 连接状态回调，可 NULL           */
static os_mutex_handle_t s_lock;      /**< 递归锁：收信 / 发布 / 订阅表     */
static os_task_handle_t  s_task;      /**< 客户端任务句柄                  */

static uint8_t  s_run;                /**< 1 = 任务运行中（deinit 握手）    */
static uint8_t  s_connected;          /**< 1 = 会话可用（可收发）           */
static int      s_event;              /**< 待投递的连接事件（-1 = 无）      */
static uint32_t s_next_try_ms;        /**< 下次允许建连的时刻               */
static uint32_t s_state_at;           /**< 下次会话状态检测时刻             */

static mqtt_sub_t s_subs[MQTT_MAX_SUBSCRIPTIONS];

/* ================================================================
 *  订阅登记
 * ================================================================ */

/* 取主题串在登记表中的下标，未登记返回 -1 */
static int sub_find(const char *topic_filter)
{
    for (uint8_t i = 0; i < MQTT_MAX_SUBSCRIPTIONS; i++) {
        if (s_subs[i].active != 0u &&
            strcmp(s_subs[i].filter, topic_filter) == 0)
            return (int)i;
    }
    return -1;
}

/* 登记订阅：本地动作（任意任务），网络下发由 sync_subs 在任务里做 */
static int sub_register(const char *topic_filter, uint8_t qos,
                        mqtt_msg_cb_t on_msg, void *user)
{
    uint8_t i;
    size_t  len;

    if (sub_find(topic_filter) >= 0)
        return ERR_EXIST;

    /* 超长直接拒绝，不截断 */
    len = strlen(topic_filter);
    if (len >= MQTT_SUB_FILTER_LEN)
        return ERR_RANGE;

    /* 退订等待中的槽位仍被占用，只有已释放（used=0）的槽位可复用 */
    for (i = 0; i < MQTT_MAX_SUBSCRIPTIONS; i++) {
        if (s_subs[i].used == 0u)
            break;
    }
    if (i >= MQTT_MAX_SUBSCRIPTIONS)
        return ERR_FULL;

    memcpy(s_subs[i].filter, topic_filter, len + 1u);
    s_subs[i].on_msg = on_msg;
    s_subs[i].user   = user;
    s_subs[i].qos    = qos;
    s_subs[i].active = 1u;
    s_subs[i].used   = 1u;
    return ERR_OK;
}

/* 注销订阅：只标记退订，UNSUBSCRIBE 由 sync_subs 下发，成功后释放槽位 */
static int sub_unregister(const char *topic_filter)
{
    int slot = sub_find(topic_filter);

    if (slot < 0)
        return ERR_NOT_FOUND;

    s_subs[slot].active = 0u;
    return ERR_OK;
}

/* 下发订阅变更（仅客户端任务调用，持锁）
 *
 * 按登记表逐项对账：待订的下发 SUBSCRIBE、待退的下发 UNSUBSCRIBE。
 * 失败不改状态，下一拍自动重试——故不需要额外的脏标记或重试计时器。
 */
static void sync_subs(void)
{
    for (uint8_t i = 0; i < MQTT_MAX_SUBSCRIPTIONS; i++) {
        int ret;

        if (s_subs[i].used == 0u)
            continue;

        if (s_subs[i].active == 1u) {
            ret = net_dev_mqtt_subscribe(s_dev, s_subs[i].filter, s_subs[i].qos);
            if (ret == ERR_OK) {
                s_subs[i].active = 2u;                  /* 已下发，不再重发 */
                LOG_D("subscribed: %s", s_subs[i].filter);
            } else {
                LOG_W("subscribe failed: %s (%s)", s_subs[i].filter,
                      err_code_name(ret));
            }
        } else if (s_subs[i].active == 0u) {
            ret = net_dev_mqtt_unsubscribe(s_dev, s_subs[i].filter);
            if (ret == ERR_OK) {
                LOG_D("unsubscribed: %s", s_subs[i].filter);
                memset(&s_subs[i], 0, sizeof(s_subs[i]));   /* 释放槽位 */
            } else {
                LOG_W("unsubscribe failed: %s (%s)", s_subs[i].filter,
                      err_code_name(ret));
            }
        }
    }
}

/* 补订：重连后把已生效的订阅全部退回"待下发"（clean_session 下 broker 已丢弃） */
static void sub_resync(void)
{
    for (uint8_t i = 0; i < MQTT_MAX_SUBSCRIPTIONS; i++) {
        if (s_subs[i].active == 2u)
            s_subs[i].active = 1u;
    }
}

/* ================================================================
 *  会话
 * ================================================================ */

/* 关闭会话并标记断开事件（未连接时无动作） */
static void session_close(void)
{
    if (!s_connected)
        return;

    s_connected = 0u;
    (void)net_dev_mqtt_disconnect(s_dev);       /* 模组侧已有会话时收掉 */
    s_event = MQTT_EV_DISCONNECTED;
    LOG_D("session down");
}

/* 建链：失败不动状态、不报事件，由调用方排下一次重试 */
static int session_connect(void)
{
    const mqtt_conn_cfg_t *conn = s_conn;
    int ret;

    /* 身份三元组缺一不可：凭据由平台 init() 算好后回填，未就绪时等下一拍 */
    if (conn->username[0] == '\0' || conn->password[0] == '\0') {
        LOG_W("credential not ready, connect deferred");
        return ERR_AGAIN;
    }

    ret = net_dev_mqtt_connect(s_dev, conn->host, conn->port, conn->client_id,
                               conn->username, conn->password,
                               conn->keepalive_s, conn->clean_session);
    if (ret != ERR_OK) {
        LOG_W("connect failed: %s:%u (%s)", conn->host, (unsigned)conn->port,
              err_code_name(ret));
        return ret;
    }

    s_connected = 1u;
    s_event     = MQTT_EV_CONNECTED;
    sub_resync();                               /* 重连后订阅全部重新下发 */
    LOG_D("session up: %s:%u (keepalive=%us, client_id=%s)",
          conn->host, (unsigned)conn->port, (unsigned)conn->keepalive_s,
          conn->client_id);
    return ERR_OK;
}

/* ================================================================
 *  投递
 * ================================================================ */

/* 收信投递：按主题串精确匹配登记表，命中即回调（仅客户端任务调用，持锁） */
static void deliver_downlink(const char *topic, const uint8_t *payload,
                             uint16_t len)
{
    for (uint8_t i = 0; i < MQTT_MAX_SUBSCRIPTIONS; i++) {
        if (s_subs[i].active != 2u || s_subs[i].on_msg == NULL)
            continue;
        /* 入参主题指向驱动内部缓存，与本表存储不是同一块内存，故比对内容 */
        if (strcmp(s_subs[i].filter, topic) != 0)
            continue;

        s_subs[i].on_msg(topic, payload, len);
        return;
    }

    LOG_D("no subscriber for topic: %s", topic);
}

/* 事件投递：把"待上报的翻转"翻成一次回调；没有翻转则什么都不做
 * （翻转只由 session_connect / session_close 标记，故本函数不轮询状态） */
static void deliver_event(void)
{
    mqtt_event_t ev;

    if (s_event < 0)
        return;

    ev      = (mqtt_event_t)s_event;
    s_event = -1;                               /* 先清再回调：回调里可再发布 */
    if (s_on_event != NULL)
        s_on_event(ev);
}

/* ================================================================
 *  客户端任务（本模块唯一的协议驱动者）
 * ================================================================ */

static void client_task(void *arg)
{
    UNUSED(arg);

    LOG_I("task started");

    while (s_run) {
        uint32_t now;
        uint8_t  need_connect = 0u;
        uint8_t  need_state   = 0u;

        now = os_svc_get_tick_ms();

        if (!net_svc_is_linked()) {
            s_connected = 0u;
        } else {
            if (!s_connected && (int32_t)(now - s_next_try_ms) >= 0)
                need_connect = 1u;
            if (s_connected && (int32_t)(now - s_state_at) >= 0) {
                s_state_at = now + MQTT_STATE_POLL_MS;
                need_state = 1u;
            }
        }

        /* 1) 链路不可用：收掉会话（未连接时 session_close 自己会跳过） */
        if (!net_svc_is_linked())
            session_close();

        /* 2) 建连：未连上就按固定间隔重试 */
        if (need_connect) {
            if (session_connect() != ERR_OK)
                s_next_try_ms = os_svc_get_tick_ms() + MQTT_CONN_RETRY_MS;
        }

        if (mqtt_client_is_connected()) {
            const char    *topic = NULL;
            const uint8_t *payload = NULL;
            uint16_t       len = 0u;

            /* 3) 收信：一拍取空（timeout = 0，不等待） */
            while (net_dev_mqtt_recv_msg(s_dev, &topic, &payload, &len,
                                         0u) == ERR_OK)
                deliver_downlink(topic, payload, len);

            /* 4) 状态检测：真发一次 AT+MQTTCONN?（节流），UNKNOWN 只告警不拆链 */
            if (need_state) {
                int st = net_dev_mqtt_get_state(s_dev);

                if (st == NET_DEV_MQTT_STATE_DISCONNECTED ||
                    st == NET_DEV_MQTT_STATE_UNINIT) {
                    session_close();
                } else if (st == NET_DEV_MQTT_STATE_UNKNOWN) {
                    LOG_W("state unknown, session kept");
                }
            }

            /* 5) 订阅补发：待订的补订、待退的注销 */
            if (mqtt_client_is_connected())
                sync_subs();
        }

        deliver_event();                        /* 回调里可发布，故不持锁 */
        os_svc_task_delay(MQTT_TASK_PERIOD_MS);
    }

    session_close();
    s_task = NULL;
    LOG_I("task stopped");
    os_svc_task_delete(NULL);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int mqtt_client_init(mqtt_conn_cfg_t *conn, const mqtt_client_cfg_t *cfg)
{
    if (conn == NULL || cfg == NULL || cfg->dev == NULL)
        return ERR_PARAM;
    if (conn->host[0] == '\0' || conn->port == 0u)
        return ERR_PARAM;
    if (!net_dev_has_mqtt(cfg->dev))
        return ERR_PARAM;
    if (s_conn != NULL)
        return ERR_EXIST;

    s_lock = os_svc_mutex_create_recursive();
    if (s_lock == NULL) {
        LOG_E("mutex create failed");
        return ERR_NO_MEM;
    }

    s_conn        = conn;
    s_dev         = cfg->dev;
    s_on_event    = cfg->on_event;
    s_event       = -1;
    s_connected   = 0u;
    s_run         = 1u;
    s_next_try_ms = os_svc_get_tick_ms();
    s_state_at    = os_svc_get_tick_ms() + MQTT_STATE_POLL_MS;

    s_task = os_svc_task_create("mqtt_client", client_task, NULL, 512u, OS_PRIO_NORMAL);
    if (s_task == NULL) {
        LOG_E("task create failed");
        (void)os_svc_mutex_delete(s_lock);
        s_lock = NULL;
        s_conn = NULL;
        s_dev  = NULL;
        s_run  = 0u;
        return ERR_NO_MEM;
    }

    LOG_I("client ready: %s:%u", conn->host, (unsigned)conn->port);
    return ERR_OK;
}

int mqtt_client_deinit(void)
{
    uint32_t waited = 0u;

    if (s_conn == NULL)
        return ERR_NOT_READY;

    s_run = 0u;

    /* 等任务自行退出（退出前会收掉会话） */
    while (s_task != NULL && waited < MQTT_STOP_WAIT_MS) {
        os_svc_task_delay(10u);
        waited += 10u;
    }
    if (s_task != NULL) {
        LOG_W("task did not stop in time");
        return ERR_TIMEOUT;
    }

    (void)os_svc_mutex_delete(s_lock);
    s_lock      = NULL;
    s_conn      = NULL;
    s_dev       = NULL;
    s_on_event  = NULL;
    s_connected = 0u;
    s_event     = -1;
    memset(s_subs, 0, sizeof(s_subs));
    return ERR_OK;
}

int mqtt_client_publish(const char *topic, const uint8_t *payload, uint16_t len,
                        uint8_t qos, uint8_t retain, uint32_t timeout_ms)
{
    int ret;

    if (s_conn == NULL)
        return ERR_NOT_READY;
    if (topic == NULL || topic[0] == '\0' || qos > 2u)
        return ERR_PARAM;
    if (len > 0u && payload == NULL)
        return ERR_PARAM;
    if (!s_connected)
        return ERR_NET_DOWN;            /* 不缓存：由调用方决定重试策略 */

    /* 只在锁内做状态判定：net_dev_mqtt_publish 最长阻塞数秒，
     * 持锁发送会把别的任务的 subscribe / 上报一起卡住 */
    (void)os_svc_mutex_lock_recursive(s_lock, OS_WAIT_FOREVER);
    if (!s_connected) {                 /* 等锁期间掉线 */
        (void)os_svc_mutex_unlock_recursive(s_lock);
        return ERR_NET_DOWN;
    }
    (void)os_svc_mutex_unlock_recursive(s_lock);

    ret = net_dev_mqtt_publish(s_dev, topic, payload, len, qos, retain,
                               timeout_ms);
    if (ret != ERR_OK) {
        /* 发送类失败要区分"会话已断"与"这一帧没发出去"：查一次状态再决定，
         * 避免一次模组抖动就把整条会话拆掉（查询失败按 UNKNOWN 处理，不拆） */
        if (ret == ERR_TIMEOUT || ret == ERR_HW || ret == ERR_NET_DOWN) {
            int st = net_dev_mqtt_get_state(s_dev);

            if (st == NET_DEV_MQTT_STATE_DISCONNECTED ||
                st == NET_DEV_MQTT_STATE_UNINIT)
                session_close();
        }
        LOG_W("publish failed: %s (topic=%s len=%u)", err_code_name(ret), topic,
              (unsigned)len);
    }

    deliver_event();                    /* 发布期间若掉了线，补报事件 */
    return ret;
}

int mqtt_client_subscribe(const char *topic_filter, uint8_t qos,
                          mqtt_msg_cb_t on_msg, void *user)
{
    int ret;

    if (s_conn == NULL)
        return ERR_NOT_READY;
    if (topic_filter == NULL || topic_filter[0] == '\0' || qos > 2u)
        return ERR_PARAM;

    if (strpbrk(topic_filter, "+#") != NULL) {
        LOG_W("filter '%s' contains wildcard: downlink routing matches exact "
              "topic only", topic_filter);
    }

    (void)os_svc_mutex_lock_recursive(s_lock, OS_WAIT_FOREVER);
    ret = sub_register(topic_filter, qos, on_msg, user);
    (void)os_svc_mutex_unlock_recursive(s_lock);
    return ret;
}

int mqtt_client_unsubscribe(const char *topic_filter)
{
    int ret;

    if (s_conn == NULL)
        return ERR_NOT_READY;
    if (topic_filter == NULL || topic_filter[0] == '\0')
        return ERR_PARAM;

    (void)os_svc_mutex_lock_recursive(s_lock, OS_WAIT_FOREVER);
    ret = sub_unregister(topic_filter);
    (void)os_svc_mutex_unlock_recursive(s_lock);
    return ret;
}

const char *mqtt_client_get_topic(mqtt_conn_cfg_t *conn, mqtt_topic_t id)
{
    if (conn == NULL || (unsigned)id >= (unsigned)MQTT_TOPIC_COUNT)
        return NULL;
    if (conn->topic[id][0] == '\0')
        return NULL;

    return conn->topic[id];
}

int mqtt_client_is_connected(void)
{
    return (s_conn != NULL && s_connected) ? 1 : 0;
}
