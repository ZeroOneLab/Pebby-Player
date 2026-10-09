/**
 * @file    esp8266_mqtt.c
 * @brief   ESP8266 原生 MQTT 实现（AT+MQTT*，协议栈在模组固件内）
 *
 * 建链顺序：MQTTCLEAN → MQTTUSERCFG → MQTTCLIENTID → MQTTUSERNAME
 *           → MQTTPASSWORD → MQTTCONNCFG → MQTTCONN，最后以 AT+MQTTCONN?
 *           确认状态。
 *
 * 身份字段走 MQTTCLIENTID / MQTTUSERNAME / MQTTPASSWORD 三条独立指令
 */

#include "esp8266_mqtt.h"

#include "esp8266.h"

#define LOG_TAG "esp8266_mqtt"
#include "log_svc.h"

#include "at_driver.h"
#include "error_code.h"
#include "os_svc.h"

#include <stdio.h>
#include <string.h>

/* ================================================================
 *  下行消息记录体缓冲
 * ================================================================ */

static char mqtt_recv_msg_buf[ESP8266_MQTT_RECV_BUF_SIZE];

/* ================================================================
 *  MQTT 状态查询
 * ================================================================ */

/* 查询 MQTT 会话状态（AT+MQTTCONN?）：<state> 0~6 归一为三态 */
static int _mqtt_get_state(net_dev_base_t *base)
{
    esp8266_t  *dev = container_of(base, esp8266_t, base);
    uint8_t     channel = dev->at_ch;
    uint8_t     resp_buf[128];   
    at_resp_t   resp = { resp_buf, sizeof(resp_buf), 0 };
    char        state[8];
    at_cmd_config_t cfg;

    AT_STR_CMD_DEF(cfg, "AT+MQTTCONN?", "+MQTTCONN:", 1, 20, 800);
    if (at_cmd_exec(channel, &cfg, &resp) != AT_OK) {
        LOG_W("state query no response");
        return NET_DEV_MQTT_STATE_UNKNOWN;
    }

    /* 应答：+MQTTCONN:<LinkID>,<state>,<scheme>,"host",port,"path",<reconnect>
       响应可能夹带 URC 记录：按行首关键字定位后再切字段，参数 1 即 state */
    if (at_resp_param_get(&resp, "+MQTTCONN:", 1, state, sizeof(state)) < 0)
        return NET_DEV_MQTT_STATE_UNKNOWN;

    switch (state[0]) {
    case '0': return NET_DEV_MQTT_STATE_UNINIT;         /* 模组侧无配置  */
    case '1':
    case '2':
    case '3': return NET_DEV_MQTT_STATE_DISCONNECTED;   /* 未连接        */
    case '4':
    case '5':
    case '6': return NET_DEV_MQTT_STATE_CONNECTED;      /* 已连接        */
    default:  return NET_DEV_MQTT_STATE_UNKNOWN;
    }
}

/* ================================================================
 *  net_dev_mqtt_ops_t 实现
 * ================================================================ */

/* 连接 broker：清残留 → 用户配置 → 三条身份字段 → 连接参数 → 建链 → 确认 */
static int _mqtt_connect(net_dev_base_t *base, const char *host, uint16_t port,
                         const char *client_id, const char *username,
                         const char *password, uint16_t keepalive_s,
                         uint8_t clean_session)
{
    uint8_t channel = container_of(base, esp8266_t, base)->at_ch;
    char    cmd_buf[256];
    at_cmd_config_t cfg;

    /* MQTT 身份是 client_id + username + password 三元组，不接受部分提供 */
    if (!host || !client_id || !username || !password)
        return ERR_PARAM;
    if (host[0] == '\0' || client_id[0] == '\0' ||
        username[0] == '\0' || password[0] == '\0')
        return ERR_PARAM;

    /* 1. 清理残留会话：模组可能还挂着上一次会话，失败不致命 */
    AT_STR_CMD_DEF(cfg, "AT+MQTTCLEAN=0", "OK", 1, 20, 1000);
    at_cmd_exec(channel, &cfg, NULL);

    /* 2. 用户配置：scheme=1（MQTT over TCP），身份字段留空，由后续指令下发 */
    AT_STR_CMD_DEF(cfg, "AT+MQTTUSERCFG=0,1,\"\",\"\",\"\",0,0,\"\"", "OK", 2, 20, 1000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("user config failed");
        return ERR_HW;
    }

    /* 3. 客户端 ID */
    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTCLIENTID=0,\"%s\"", client_id);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 1000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("client id failed");
        return ERR_HW;
    }

    /* 4. 登录用户名 */
    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTUSERNAME=0,\"%s\"", username);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 1000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("username failed");
        return ERR_HW;
    }

    /* 5. 登录密码 */
    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTPASSWORD=0,\"%s\"", password);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 1000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("password failed");
        return ERR_HW;
    }

    /* 6. 连接参数：固件字段为"禁用 clean session"，与本层 clean_session 语义相反；
     * 遗嘱本期未接入，lwt 相关字段传空 */
    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTCONNCFG=0,%u,%u,\"\",\"\",0,0",
             (unsigned)keepalive_s, (unsigned)(clean_session ? 0u : 1u));
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 1000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("conn config failed");
        return ERR_HW;
    }

    /* 7. 建链：固件说明该命令受重传影响可能远超其它命令，超时放宽到 15 s */
    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTCONN=0,\"%s\",%u,0", host,
             (unsigned)port);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 1, 20, 15000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        /* 已连接（模组回 0x6004）等情形不算失败，以状态查询为准 */
        if (_mqtt_get_state(base) == NET_DEV_MQTT_STATE_CONNECTED) {
            LOG_W("already connected");
            return ERR_OK;
        }
        LOG_E("connect failed: %s:%u", host, (unsigned)port);
        return ERR_NET_DOWN;
    }

    if (_mqtt_get_state(base) != NET_DEV_MQTT_STATE_CONNECTED) {
        LOG_E("connect reported OK but state is not connected");
        return ERR_NET_DOWN;
    }

    LOG_I("connected: %s:%u keepalive=%us", host, (unsigned)port,
          (unsigned)keepalive_s);
    return ERR_OK;
}

/* 断开并释放会话（未连接时模组回错误码，同样按成功处理） */
static int _mqtt_disconnect(net_dev_base_t *base)
{
    uint8_t channel = container_of(base, esp8266_t, base)->at_ch;
    at_cmd_config_t cfg;

    AT_STR_CMD_DEF(cfg, "AT+MQTTCLEAN=0", "OK", 1, 20, 1000);
    at_cmd_exec(channel, &cfg, NULL);
    LOG_I("session closed");
    return ERR_OK;
}

/* 订阅主题：重复订阅时模组先回 "ALREADY SUBSCRIBE" 再回 OK，语义等同成功 */
static int _mqtt_subscribe(net_dev_base_t *base, const char *topic_filter,
                           uint8_t qos)
{
    uint8_t channel = container_of(base, esp8266_t, base)->at_ch;
    char    cmd_buf[192];
    at_cmd_config_t cfg;

    if (strlen(topic_filter) > 128u)
        return ERR_RANGE;

    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTSUB=0,\"%s\",%u", topic_filter,
             (unsigned)qos);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 3000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("subscribe failed: %s", topic_filter);
        return ERR_NET_DOWN;
    }

    LOG_I("subscribed: %s", topic_filter);
    return ERR_OK;
}

/* 取消订阅：未订阅过时模组先回 "NO UNSUBSCRIBE" 再回 OK，同样按成功处理 */
static int _mqtt_unsubscribe(net_dev_base_t *base, const char *topic_filter)
{
    uint8_t channel = container_of(base, esp8266_t, base)->at_ch;
    char    cmd_buf[192];
    at_cmd_config_t cfg;

    if (strlen(topic_filter) > 128u)
        return ERR_RANGE;

    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTUNSUB=0,\"%s\"", topic_filter);
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 2, 20, 3000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("unsubscribe failed: %s", topic_filter);
        return ERR_NET_DOWN;
    }

    LOG_I("unsubscribed: %s", topic_filter);
    return ERR_OK;
}

/* 发布消息：定长裸发（PUBRAW），结果行由 +MQTTPUB:OK 给出 */
static int _mqtt_publish(net_dev_base_t *base, const char *topic,
                         const uint8_t *payload, uint16_t len,
                         uint8_t qos, uint8_t retain, uint32_t timeout_ms)
{
    uint8_t channel = container_of(base, esp8266_t, base)->at_ch;
    char    cmd_buf[192];

    if (len > 0u && payload == NULL)
        return ERR_PARAM;

    /* 固件单帧上限：载荷 + 报文头 + topic ≤ MQTT_BUFFER_SIZE_BYTE（512），
     * 报文头余量取 8 B（定长头 + 主题长度字段 + 报文标识符） */
    if ((uint32_t)len + (uint32_t)strlen(topic) + 8u > 512u) {
        LOG_E("publish too large: payload=%u topic=%u", (unsigned)len,
              (unsigned)strlen(topic));
        return ERR_RANGE;
    }

    snprintf(cmd_buf, sizeof(cmd_buf), "AT+MQTTPUBRAW=0,\"%s\",%u,%u,%u", topic,
             (unsigned)len, (unsigned)qos, (unsigned)(retain ? 1u : 0u));

    /* 第 1 步等 '>' 提示符（done_end 填 ">" 即为该语义），第 2 步发负载并等结果行，
     * 两步由 seq 保证不被打断 */
    const at_cmd_config_t seq[] = {
        { cmd_buf,  (uint16_t)strlen(cmd_buf), "\r\n", "OK",          ">",    2, 20, 800        },
        { payload,  len,                       "",     "+MQTTPUB:OK", "\r\n", 1, 20, timeout_ms },
    };
    if (at_cmd_seq_exec(channel, seq, ARRAY_SIZE(seq), 1, NULL) != AT_OK) {
        LOG_E("publish failed: %s", topic);
        return ERR_TIMEOUT;
    }

    return ERR_OK;
}

/* 取一条下行消息：有消息立即返回，没有则按 timeout_ms 轮询等待
 * （0 = 只查一次；NET_DEV_MQTT_WAIT_FOREVER = 等到为止）
 *
 * 记录体格式（记录头 +MQTTSUBRECV: 与记录尾已由驱动剥离）：
 *   <LinkID>,"<topic>",<data_len>,<data>
 */
static int _mqtt_recv_msg(net_dev_base_t *base, const char **topic,
                          const uint8_t **payload, uint16_t *len,
                          uint32_t timeout_ms)
{
    uint8_t     channel = container_of(base, esp8266_t, base)->at_ch;
    uint32_t    start = os_svc_get_tick_ms();
    uint16_t    n;
    at_status_t st;

    for (;;) {
        char    *body;
        char    *end;
        char    *topic_at;
        char    *close;
        char    *pay;
        uint16_t topic_len;
        uint16_t data_len;
        uint8_t  ndigit;

        n  = sizeof(mqtt_recv_msg_buf);
        st = at_urc_get(channel, ESP8266_URC_MQTT_RECV,
                        (uint8_t *)mqtt_recv_msg_buf, &n);

        if (st != AT_OK) {
            if (st == AT_ERR_BUF_FULL) {         
                LOG_E("downlink too large (>%u)", (unsigned)sizeof(mqtt_recv_msg_buf));
                return ERR_RANGE;
            }

            /* AT_ERR_NOT_FOUND：还没有完整记录 */
            if (timeout_ms == 0u)
                return ERR_TIMEOUT;
            if (timeout_ms != NET_DEV_MQTT_WAIT_FOREVER &&
                (os_svc_get_tick_ms() - start) >= timeout_ms)
                return ERR_TIMEOUT;

            os_svc_task_delay(100u);            /* 轮询粒度：100 ms */
            continue;
        }

        body = mqtt_recv_msg_buf;
        end  = body + n;

        /* "<topic>"：引号内即主题 */
        topic_at = memchr(body, '"', (size_t)(end - body));
        if (topic_at == NULL)
            goto drop;
        topic_at++;

        close = memchr(topic_at, '"', (size_t)(end - topic_at));
        if (close == NULL)
            goto drop;
        topic_len = (uint16_t)(close - topic_at);
        if (topic_len == 0u)
            goto drop;

        /* <data_len>：闭引号后必须是逗号，跟着最多 5 位十进制长度 */
        pay = close + 1;
        if (pay >= end || *pay != ',')
            goto drop;
        pay++;

        ndigit   = 0u;
        data_len = 0u;
        while (pay < end && *pay >= '0' && *pay <= '9' && ndigit < 5u) {
            data_len = (uint16_t)(data_len * 10u + (uint16_t)(*pay - '0'));
            pay++;
            ndigit++;
        }
        if (ndigit == 0u || pay >= end || *pay != ',')
            goto drop;
        pay++;

        /* 长度自校验：载荷必须正好是声明的字节数 */
        if ((uint16_t)(end - pay) != data_len)
            goto drop;

        topic_at[topic_len] = '\0';             /* 就地断开主题串（覆盖闭引号） */
        *topic   = topic_at;
        *payload = (const uint8_t *)pay;
        *len     = data_len;
        return ERR_OK;

    drop:
        LOG_W("drop malformed downlink");
        continue;
    }
}

/* ================================================================
 *  虚表实例导出
 * ================================================================ */

const net_dev_mqtt_ops_t g_esp8266_mqtt_ops = {
    .connect     = _mqtt_connect,
    .disconnect  = _mqtt_disconnect,
    .subscribe   = _mqtt_subscribe,
    .unsubscribe = _mqtt_unsubscribe,
    .publish     = _mqtt_publish,
    .recv_msg    = _mqtt_recv_msg,
    .get_state   = _mqtt_get_state,
};
