/**
 * @file    net_dev.c
 * @brief   网络设备抽象层实现 —— 入网虚表转发 + 原生 MQTT dispatch + 注册表
 *
 * 说明：本层不持锁。设备独占由各驱动按自己的资源粒度保证（AT 模组用
 *      at_session_lock 按通道串行），故两个设备即使同时操作也互不牵连。
 */

#include "net_dev.h"

#include <string.h>

#define LOG_TAG "net_dev"

#include "log_svc.h"
#include "error_code.h"

/* ================================================================
 *  链路 dispatch —— 虚表转发 + 参数校验
 * ================================================================ */

int net_dev_init(net_dev_base_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->init)
        return ERR_PARAM;

    return dev->ops->init(dev);
}

int net_dev_deinit(net_dev_base_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->deinit)
        return ERR_PARAM;

    return dev->ops->deinit(dev);
}

int net_dev_get_status(net_dev_base_t *dev)
{
    int ret;

    if (!dev)
        return ERR_PARAM;

    /* 设备未实现主动查询不算错误：状态置 UNKNOWN 由上层展示 */
    if (!dev->ops || !dev->ops->get_status) {
        dev->state = NET_DEV_STATE_UNKNOWN;
        return ERR_NOT_SUPPORT;
    }

    ret = dev->ops->get_status(dev);   /* 驱动负责刷新 dev->state */

    if (ret != ERR_OK)
        dev->state = NET_DEV_STATE_ERR;

    return ret;
}

int net_dev_get_ip(net_dev_base_t *dev, char *buf, uint16_t size)
{
    int ret;

    if (!buf || size == 0u)
        return ERR_PARAM;

    buf[0] = '\0';                     /* 失败路径统一交回空串 */

    if (!dev || !dev->ops || !dev->ops->get_ip)
        return (!dev) ? ERR_PARAM : ERR_NOT_SUPPORT;

    ret = dev->ops->get_ip(dev, buf, size);

    if (ret != ERR_OK)
        buf[0] = '\0';

    return ret;
}

int net_dev_get_rssi(net_dev_base_t *dev, int16_t *rssi_dbm)
{
    int ret;

    if (!rssi_dbm)
        return ERR_PARAM;

    *rssi_dbm = 0;                     /* 失败路径统一交回 0（= 无有效强度） */

    if (!dev || !dev->ops || !dev->ops->get_rssi)
        return (!dev) ? ERR_PARAM : ERR_NOT_SUPPORT;

    ret = dev->ops->get_rssi(dev, rssi_dbm);

    if (ret != ERR_OK)
        *rssi_dbm = 0;

    return ret;
}

int net_dev_get_time(net_dev_base_t *dev, const char *server, int8_t tz_hours,
                     uint32_t *out_epoch)
{
    if (!server || server[0] == '\0' || !out_epoch)
        return ERR_PARAM;
    if (!dev)
        return ERR_PARAM;
    if (!dev->ops || !dev->ops->get_time)
        return ERR_NOT_SUPPORT;

    *out_epoch = 0u;

    return dev->ops->get_time(dev, server, tz_hours, out_epoch);
}

/* ================================================================
 *  原生 MQTT dispatch —— 虚表转发 + 参数校验
 *
 *  只做校验与转发，语义在驱动的 ops 里。recv_msg 不做空指针兜底以外的处理
 *  ——"消息装不下"由驱动判定并丢弃，上层据 ERR_RANGE 决定是否告警。
 * ================================================================ */

int net_dev_mqtt_connect(net_dev_base_t *dev, const char *host, uint16_t port,
                         const char *client_id, const char *username,
                         const char *password, uint16_t keepalive_s,
                         uint8_t clean_session)
{
    if (!dev || !host || host[0] == '\0' || port == 0u)
        return ERR_PARAM;
    /* 身份三元组缺一不可：部分提供只会让模组侧留下半套配置 */
    if (!client_id || client_id[0] == '\0')
        return ERR_PARAM;
    if (!username || username[0] == '\0')
        return ERR_PARAM;
    if (!password || password[0] == '\0')
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->connect)
        return ERR_NOT_SUPPORT;

    return dev->mqtt_ops->connect(dev, host, port, client_id, username,
                                  password, keepalive_s, clean_session);
}

int net_dev_mqtt_disconnect(net_dev_base_t *dev)
{
    if (!dev)
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->disconnect)
        return ERR_NOT_SUPPORT;

    return dev->mqtt_ops->disconnect(dev);
}

int net_dev_mqtt_subscribe(net_dev_base_t *dev, const char *topic_filter,
                           uint8_t qos)
{
    if (!dev || !topic_filter || topic_filter[0] == '\0')
        return ERR_PARAM;
    if (qos > 2u)
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->subscribe)
        return ERR_NOT_SUPPORT;

    return dev->mqtt_ops->subscribe(dev, topic_filter, qos);
}

int net_dev_mqtt_unsubscribe(net_dev_base_t *dev, const char *topic_filter)
{
    if (!dev || !topic_filter || topic_filter[0] == '\0')
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->unsubscribe)
        return ERR_NOT_SUPPORT;

    return dev->mqtt_ops->unsubscribe(dev, topic_filter);
}

int net_dev_mqtt_publish(net_dev_base_t *dev, const char *topic,
                         const uint8_t *payload, uint16_t len,
                         uint8_t qos, uint8_t retain, uint32_t timeout_ms)
{
    if (!dev || !topic || topic[0] == '\0')
        return ERR_PARAM;
    if (len > 0u && payload == NULL)
        return ERR_PARAM;
    if (qos > 2u)
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->publish)
        return ERR_NOT_SUPPORT;

    return dev->mqtt_ops->publish(dev, topic, payload, len, qos, retain,
                                  timeout_ms);
}

int net_dev_mqtt_recv_msg(net_dev_base_t *dev, const char **topic,
                          const uint8_t **payload, uint16_t *len,
                          uint32_t timeout_ms)
{
    if (!dev || !topic || !payload || !len)
        return ERR_PARAM;
    if (!dev->mqtt_ops || !dev->mqtt_ops->recv_msg)
        return ERR_NOT_SUPPORT;

    /* 无消息时驱动返回 ERR_TIMEOUT，出参保持未定义 → 先置安全值 */
    *topic   = NULL;
    *payload = NULL;
    *len     = 0u;

    return dev->mqtt_ops->recv_msg(dev, topic, payload, len, timeout_ms);
}

net_dev_mqtt_state_t net_dev_mqtt_get_state(net_dev_base_t *dev)
{
    int st;

    if (!dev || !dev->mqtt_ops || !dev->mqtt_ops->get_state)
        return NET_DEV_MQTT_STATE_UNINIT;

    st = dev->mqtt_ops->get_state(dev);

    /* 驱动越界应答一律归一为 UNKNOWN，避免上层拿到无意义的值 */
    if (st < (int)NET_DEV_MQTT_STATE_UNINIT || st > (int)NET_DEV_MQTT_STATE_UNKNOWN)
        return NET_DEV_MQTT_STATE_UNKNOWN;

    return (net_dev_mqtt_state_t)st;
}

/* ================================================================
 *  设备注册表
 * ================================================================ */

#define NET_DEV_REGISTRY_MAX  2

static net_dev_base_t *s_registry[NET_DEV_REGISTRY_MAX];
static uint8_t          s_registry_cnt;

int net_dev_registry_add(net_dev_base_t *dev)
{
    if (!dev)
        return ERR_PARAM;
    if (s_registry_cnt >= NET_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

/* 注册表在启动阶段写入、之后只读，故读接口不加锁 */
net_dev_base_t* net_dev_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int net_dev_registry_remove(const char *name)
{
    if (!name)
        return ERR_PARAM;

    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            s_registry[i] = s_registry[--s_registry_cnt];
            return ERR_OK;
        }
    }
    return ERR_NOT_FOUND;
}

uint8_t net_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

net_dev_base_t* net_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
