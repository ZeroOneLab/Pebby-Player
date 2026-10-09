/**
 * @file    esp8266.c
 * @brief   ESP8266 WiFi 网络驱动 —— 模组就绪与入网（AT 基础功能）
 *
 * 职责：net_dev_init 完成模组就绪与 AP 关联（入网），并暴露原生 MQTT 能力指针
 *      （base.mqtt_ops，实现在 esp8266_mqtt.c）。
 *      MQTT 的协议栈、TCP 连接与心跳都在模组固件内完成，主控不经手 socket，
 *      故本文件只保留 AT 通道与链路管理。
 */

#include "esp8266.h"
#include "esp8266_mqtt.h"

#define LOG_TAG "esp8266"

#include "log_svc.h"
#include "error_code.h"
#include "at_driver.h"
#include "os_svc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================================================
 *  URC 记录表
 * ================================================================ */

static const at_urc_key_t s_urc_keys[] = {
    [ESP8266_URC_MQTT_RECV] = { "+MQTTSUBRECV:", "\r\n" },
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int esp8266_create(esp8266_t *dev, const char *name, uint8_t uart_ch,
                   uint8_t at_ch, const char *ssid, const char *password,
                   uint8_t *recv_buf, uint16_t recv_buf_size,
                   uint8_t *urc_buf, uint16_t urc_buf_size)
{
    if (!dev || !name) return ERR_PARAM;

    memset(dev, 0, sizeof(*dev));
    dev->base.name         = name;
    dev->base.info         = (net_dev_info_t){
        .vendor = "Espressif",
        .model  = "ESP8266",
        .type   = "WiFi",
        .iface  = "UART",
    };
    dev->base.ops          = &g_esp8266_net_dev_ops;
    dev->base.mqtt_ops     = &g_esp8266_mqtt_ops;  /* 原生 MQTT 能力（AT+MQTT*） */
    dev->uart_ch           = uart_ch;
    dev->at_ch             = at_ch;

    /* 初始化 AT 通道（注册 MQTT 下行 URC 记录表） */
    {
        at_channel_t at_cfg = {
            .recv_buf  = recv_buf,
            .recv_size = recv_buf_size,
            .urc_buf   = urc_buf,
            .urc_size  = urc_buf_size,
            .urc_keys  = s_urc_keys,
            .urc_count = (uint8_t)(sizeof(s_urc_keys) / sizeof(s_urc_keys[0])),
        };
        if (at_channel_init(at_ch, &at_cfg) != AT_OK) {
            LOG_E("[esp8266] at channel %u init failed", (unsigned)at_ch);
            return ERR_PARAM;
        }
    }

    int ret = net_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("[esp8266] registry add '%s' failed: %d", name, ret);
        return ret;
    }

    if (ssid != NULL)
        snprintf(dev->ssid, sizeof(dev->ssid), "%s", ssid);
    if (password != NULL)
        snprintf(dev->password, sizeof(dev->password), "%s", password);

    LOG_I("[%s] created on uart_ch=%u at_ch=%u ssid=%s", name, (unsigned)dev->uart_ch, (unsigned)dev->at_ch, dev->ssid);
    return ERR_OK;
}

/* ================================================================
 *  内部实现
 * ================================================================ */

/* 读取本机 IP：AT+CIFSR 的 "+CIFSR:STAIP,"192.168.1.100"" → 去掉引号写入调用方缓冲。
 * 只认带引号的地址：空地址或解析不出都按没拿到处理 */
static int _net_get_ip(net_dev_base_t *base, char *buf, uint16_t size)
{
    esp8266_t *dev = container_of(base, esp8266_t, base);
    uint8_t    resp_buf[128];         
    at_resp_t  resp = { resp_buf, sizeof(resp_buf), 0 };
    int16_t    ip_len;
    at_cmd_config_t cfg;

    if (buf == NULL || size == 0u)
        return ERR_PARAM;

    buf[0] = '\0';

    AT_STR_CMD_DEF(cfg, "AT+CIFSR", "+CIFSR:STAIP", 5, 20, 5000);
    if (at_cmd_exec(dev->at_ch, &cfg, &resp) != AT_OK)
        return ERR_TIMEOUT;
    if (resp.len == 0u)
        return ERR_IO;

    /* 响应可能夹带 URC 记录：按行首关键字定位后再切字段 */
    ip_len = at_resp_param_get(&resp, "+CIFSR:STAIP", 1, buf, size);
    if (ip_len <= 2 || buf[0] != '"')
        return ERR_IO;

    ip_len -= 2;                        /* 去掉首尾引号 */
    memmove(buf, buf + 1, (uint16_t)ip_len);
    buf[ip_len] = '\0';

    return ERR_OK;
}

/* 主动读取信号强度（AT+CWJAP?）：应答里 <rssi> 是第 4 个字段
 * （+CWJAP:<"ssid">,<"bssid">,<channel>,<rssi>,...），未关联时模组回错误码 */
static int _net_get_rssi(net_dev_base_t *base, int16_t *rssi_dbm)
{
    esp8266_t  *dev = container_of(base, esp8266_t, base);
    uint8_t     resp_buf[128];      
    at_resp_t   resp = { resp_buf, sizeof(resp_buf), 0 };
    char        rssi_str[8];      
    int16_t     got;
    at_cmd_config_t cfg;

    if (rssi_dbm == NULL)
        return ERR_PARAM;

    *rssi_dbm = 0;

    AT_STR_CMD_DEF(cfg, "AT+CWJAP?", "+CWJAP:", 1, 20, 1000);
    if (at_cmd_exec(dev->at_ch, &cfg, &resp) != AT_OK) {
        LOG_W("[esp8266] rssi: no CWJAP response");
        return ERR_NET_DOWN;
    }

    /* 响应可能夹带 URC 记录：按行首关键字定位后再切字段 */
    got = at_resp_param_get(&resp, "+CWJAP:", 3, rssi_str, sizeof(rssi_str));
    if (got <= 0) {
        LOG_W("[esp8266] rssi: field not found");
        return ERR_IO;
    }

    *rssi_dbm = (int16_t)atoi(rssi_str);
    return ERR_OK;
}

/* 读取网络时间：本次调用先下发一次 NTP 配置（幂等），随后只查询。
 *
 * 模组回 asctime 风格的一行：
 *   +CIPSNTPTIME:Tue Oct 19 17:47:56 2021
 */
static int _net_get_time(net_dev_base_t *base, const char *server,
                         int8_t tz_hours, uint32_t *out_epoch)
{

#define SNTP_TIME_KEY       "+CIPSNTPTIME:"
#define SNTP_TIME_KEY_LEN   (sizeof(SNTP_TIME_KEY) - 1u)

    static const char *const MON[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec",
    };
    static const uint8_t     DIM[] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31,
    };
    static uint8_t configured;      /* 本次上电是否已下发过 NTP 配置 */
    esp8266_t  *dev = container_of(base, esp8266_t, base);
    uint8_t     resp_buf[96];      
    at_resp_t   resp = { resp_buf, sizeof(resp_buf), 0 };
    const char *p;
    char        cmd_buf[96];
    const char *cmd = NULL;
    at_cmd_config_t cfg;
    char        tz[8];
    char        mon[4];
    unsigned    day, hours, minutes, seconds, year;
    uint8_t     month, m;
    uint32_t    days;

    if (!configured) {
        /* 时区手工拼字符串：模组固件的格式化实现不保证支持整型格式符 */
        if (tz_hours < 0)
            snprintf(tz, sizeof(tz), "-%u", (unsigned)(-tz_hours));
        else
            snprintf(tz, sizeof(tz), "%u", (unsigned)tz_hours);

        snprintf(cmd_buf, sizeof(cmd_buf), "AT+CIPSNTPCFG=1,%s,\"%s\"", tz, server);
        cmd = cmd_buf;
        AT_STR_CMD_DEF(cfg, cmd, "OK", 2, 20, 1000);
        if (at_cmd_exec(dev->at_ch, &cfg, NULL) != AT_OK) {
            LOG_W("[esp8266] sntp config failed");
            return ERR_NET_DOWN;
        }
        configured = 1u;
    }

    AT_STR_CMD_DEF(cfg, "AT+CIPSNTPTIME?", SNTP_TIME_KEY, 1, 20, 1000);
    if (at_cmd_exec(dev->at_ch, &cfg, &resp) != AT_OK) {
        LOG_W("[esp8266] sntp query no response");
        return ERR_NET_DOWN;
    }

    p = at_buf_strstr(resp.buf, resp.len, SNTP_TIME_KEY);
    if (p == NULL) {
        LOG_W("[esp8266] sntp key missing, resp_len=%u", (unsigned)resp.len);
        return ERR_IO;
    }

    /* "Tue Oct 19 17:47:56 2021"（星期段丢弃）。
     * 解析不出按"未同步"处理：模组刚配完 SNTP 时会回 epoch 0 */
    if (sscanf(p + SNTP_TIME_KEY_LEN, "%*3s %3s %u %u:%u:%u %u",
               mon, &day, &hours, &minutes, &seconds, &year) != 6)
        return ERR_AGAIN;

    month = 0u;
    for (uint8_t i = 0u; i < ARRAY_SIZE(MON); i++) {
        if (strncmp(mon, MON[i], 3) == 0) {
            month = (uint8_t)(i + 1u);
            break;
        }
    }

    /* 年份不合理视为还没同步上（未同步时模组会回 1970 之类） */
    if (month == 0u || year < 2020u || year > 2099u)
        return ERR_AGAIN;

    /* 年月日 → 自 1970 起的整天数，再折成 UTC 秒 */
    days = 0u;
    for (uint16_t y = 1970u; y < year; y++)
        days += ((y % 4u == 0u && y % 100u != 0u) || (y % 400u == 0u)) ? 366u : 365u;

    for (m = 1u; m < month; m++) {
        days += DIM[m - 1u];
        if (m == 2u && ((year % 4u == 0u && year % 100u != 0u) ||
                        (year % 400u == 0u)))
            days++;
    }
    days += day - 1u;

    *out_epoch = days * 86400ul + hours * 3600ul + minutes * 60ul + seconds;
    return ERR_OK;
}

/* ================================================================
 *  net_dev_ops_t 虚表实现
 *
 * init = 模组就绪 + 入网（成功后即可连 MQTT），必须幂等：
 * ================================================================ */
static int _net_init(net_dev_base_t *base)
{
    esp8266_t *dev = container_of(base, esp8266_t, base);
    uint8_t    channel = dev->at_ch;
    char       cmd_buf[160];    
    at_cmd_config_t cfg;

    AT_STR_CMD_DEF(cfg, "AT", "OK", 100, 20, 100);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("[esp8266] AT no response");
        base->state = NET_DEV_STATE_ERR;
        return ERR_HW;
    }

    AT_STR_CMD_DEF(cfg, "ATE0", "OK", 3, 20, 200);
    at_cmd_exec(channel, &cfg, NULL);

    AT_STR_CMD_DEF(cfg, "AT+CWMODE=1", "OK", 3, 20, 200);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("[esp8266] set station mode failed");
        base->state = NET_DEV_STATE_DOWN;
        return ERR_HW;
    }

    /* 上电不自动关联 AP：由本驱动显式下发 CWJAP，模组不再自行连旧 AP */
    AT_STR_CMD_DEF(cfg, "AT+CWAUTOCONN=0", "OK", 3, 20, 200);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_W("[esp8266] disable auto connect failed");
    }

    /* 掉线后每 30 s 重连一次、不限次数：既能自愈，又避免 1 s 级频繁重连耗电 */
    AT_STR_CMD_DEF(cfg, "AT+CWRECONNCFG=30,0", "OK", 2, 20, 500);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_W("[esp8266] set reconnect config failed");
    }

    /* 关联 AP（入网）：先断开可能残留的旧关联，再按当前 SSID / 密码重新加入
     * （模组若已连着同一 AP，重发 CWJAP 即为重新关联，不需要先查状态） */
    AT_STR_CMD_DEF(cfg, "AT+CWQAP", "OK", 1, 20, 500);
    at_cmd_exec(channel, &cfg, NULL);

    snprintf(cmd_buf, sizeof(cmd_buf), "AT+CWJAP=\"%s\",\"%s\"",
             dev->ssid, dev->password);
    /* 关联 AP 是慢操作（扫描 + 认证 + 拿 IP），超时与固件缺省一致取 15 s */
    AT_STR_CMD_DEF(cfg, cmd_buf, "OK", 1, 20, 15000);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_E("[esp8266] join AP failed");
        base->state = NET_DEV_STATE_DOWN;
        return ERR_NET_DOWN;
    }

    /* 拿不到 IP 就按未入网记录，避免上层误报已连接 */
    {
        char ip[16];

        base->state = (_net_get_ip(base, ip, sizeof(ip)) == ERR_OK)
                          ? NET_DEV_STATE_UP : NET_DEV_STATE_DOWN;
        LOG_I("[esp8266] joined AP %s, IP=%s", dev->ssid, ip);
    }

    return ERR_OK;
}

static int _net_deinit(net_dev_base_t *base)
{
    esp8266_t *dev = container_of(base, esp8266_t, base);
    uint8_t    channel = dev->at_ch;
    at_cmd_config_t cfg;

    /* 复位模组：退网同时清掉模组侧的 MQTT 会话与配置 */
    AT_STR_CMD_DEF(cfg, "AT+CWQAP", "OK", 3, 20, 500);
    at_cmd_exec(channel, &cfg, NULL);

    AT_STR_CMD_DEF(cfg, "AT+RST", "OK", 1, 20, 5000);
    at_cmd_exec(channel, &cfg, NULL);

    /* 复位后模组要重启，留 500 ms 空档再交给下一次 init */
    os_svc_task_delay(500u);

    base->state = NET_DEV_STATE_DOWN;
    return ERR_OK;
}

/* 主动查询链路状态（AT+CIPSTATUS）：STATUS 2 = 已连接 AP 且已获得 IP，
 * 其余值为未入网；模组无响应判为错误。总预算约 2.5s。 */
static int _net_get_status(net_dev_base_t *base)
{
    esp8266_t *dev = container_of(base, esp8266_t, base);
    uint8_t    channel = dev->at_ch;
    uint8_t    resp_buf[160];    
    at_resp_t  resp = { resp_buf, sizeof(resp_buf), 0 };
    const char *p;
    char        code;
    at_cmd_config_t cfg;

    /* ── 1. 模组探活（短超时，掉电/死机在这里就会被判 ERR） ── */
    AT_STR_CMD_DEF(cfg, "AT", "OK", 3, 20, 500);
    if (at_cmd_exec(channel, &cfg, NULL) != AT_OK) {
        LOG_W("[esp8266] status: AT no response");
        base->state = NET_DEV_STATE_ERR;
        return ERR_HW;
    }

    /* ── 2. 查询连接状态 ── */
    AT_STR_CMD_DEF(cfg, "AT+CIPSTATUS", "STATUS:", 3, 20, 2000);
    if (at_cmd_exec(channel, &cfg, &resp) != AT_OK) {
        LOG_W("[esp8266] status: no CIPSTATUS response");
        base->state = NET_DEV_STATE_ERR;
        return ERR_HW;
    }

    p = at_buf_strstr(resp.buf, resp.len, "STATUS:");
    if (p == NULL) {
        LOG_W("[esp8266] status: STATUS field not found");
        base->state = NET_DEV_STATE_ERR;
        return ERR_HW;
    }

    code = *(p + 7);   /* "STATUS:" 之后紧跟数字 */

    if (code == '2') {
        char ip[16];

        /* 模组自称已连接：再确认真拿到 IP，避免把"关联上了但没地址"报成可用 */
        base->state = (_net_get_ip(base, ip, sizeof(ip)) == ERR_OK)
                          ? NET_DEV_STATE_UP : NET_DEV_STATE_DOWN;
    } else if (code >= '0' && code <= '9') {
        base->state = NET_DEV_STATE_DOWN;
    } else {
        base->state = NET_DEV_STATE_UNKNOWN;
        return ERR_IO;
    }

    return ERR_OK;
}

/* ================================================================
 *  虚表实例导出
 * ================================================================ */

const net_dev_ops_t g_esp8266_net_dev_ops = {
    .init       = _net_init,
    .deinit     = _net_deinit,
    .get_status = _net_get_status,
    .get_ip     = _net_get_ip,
    .get_rssi   = _net_get_rssi,
    .get_time   = _net_get_time,
};
