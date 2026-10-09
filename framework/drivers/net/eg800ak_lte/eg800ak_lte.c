/**
 * @file    eg800ak_lte.c
 * @brief   EG800AK LTE 网络驱动实现
 */

#include "eg800ak_lte.h"

#define LOG_TAG "eg800ak_lte"

#include "../net_dev.h"
#include "log_svc.h"
#include "error_code.h"
#include "at_driver.h"
#include "board_config.h"
#include "bsp_gpio.h"
#include "bsp_delay.h"
#include "os_svc.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ================================================================
 *  URC 关键字表 —— AT 通道初始化后，驱动自动扫描匹配
 * ================================================================ */
enum {
    EG800AK_URC_MQTT_RECV = 0, /**< +QMTRECV: MQTT 消息到达         */
    EG800AK_URC_MQTT_STAT,     /**< +QMTSTAT:  MQTT 连接状态变化      */
    EG800AK_URC_LAST,
};

static const char *eg800ak_urc_keys[EG800AK_URC_LAST] = {
    [EG800AK_URC_MQTT_RECV] = "+QMTRECV:",
    [EG800AK_URC_MQTT_STAT] = "+QMTSTAT:",
};

/* 从 net_dev_base_t 取 UART 通道号 */
static inline uint8_t _ch(net_dev_base_t *base)
{
    return container_of(base, eg800ak_lte_t, base)->uart_ch;
}

/* ================================================================
 *  构造函数
 * ================================================================ */

int eg800ak_lte_create(eg800ak_lte_t *dev, const char *name, uint8_t uart_ch,
                       uint32_t idle_timeout_ms,
                       uint8_t *recv_buf, uint16_t recv_buf_size)
{
    if (!dev || !name) return ERR_PARAM;
    if (!recv_buf || recv_buf_size == 0) return ERR_PARAM;

    memset(dev, 0, sizeof(*dev));
    dev->base.name = name;
    dev->base.info = (net_dev_info_t){
        .vendor = "Quectel",
        .model  = "EG800AK",
        .type   = "Cellular",
        .iface  = "UART",
    };
    dev->base.ops = &g_eg800ak_lte_net_dev_ops;
    dev->base.state = NET_DEV_LINK_DOWN;
    dev->base.rssi = 0;
    dev->base.mqtt_ops = &g_eg800ak_lte_mqtt_ops;
    dev->base.http_ops = &g_eg800ak_lte_http_ops;
    dev->base.cellular_ops = &g_eg800ak_lte_cellular_ops;
    dev->uart_ch = uart_ch;

    /* 低功耗 PM：默认唤醒态（sleeping=0），空闲超时由应用层传入 */
    dev->pm.idle_timeout = idle_timeout_ms;

    /* 初始化 AT 通道（buf + URC 注册） */
    {
        at_channel_t at_cfg = {
            .recv_buf  = recv_buf,
            .recv_size = recv_buf_size,
            .urc_keys  = eg800ak_urc_keys,
            .urc_count = ARRAY_SIZE(eg800ak_urc_keys),
        };
        at_channel_init(uart_ch, &at_cfg);
    }

    int ret = net_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("[%s] created on uart_ch=%u", name, uart_ch);
    return ERR_OK;
}

/* ================================================================
 *  低功耗 PM —— 使用计数 + 空闲超时（DTR 控制休眠）
 *  驱动内部机制：调用方无需关心休眠状态，_pm_use 自动唤醒、
 *  _net_pm_idle_check 在"无人使用且空闲超时"后统一休眠。
 *  无锁设计：单核下 32 位整数读写原子，busy 计数无复合状态；
 *  极端并发窗口由 AT 指令超时重试兜底。
 * ================================================================ */

/* 使用开始：第一个使用者负责唤醒模组（幂等，已醒则跳过） */
static void _pm_use(eg800ak_lte_t *dev)
{
    uint8_t need_wake = 0;

    if (dev->pm.busy_count++ == 0 && dev->pm.sleeping)
        need_wake = 1;
    dev->pm.last_active = os_svc_get_tick_ms();

    if (need_wake) {
        /* 唤醒动作：DTR 拉高 + 等待 20ms 稳定 */
        bsp_gpio_write(BOARD_EG800AK_SLEEP_GPIO_IDX, 1);
        bsp_delay_ms(50);
        dev->pm.sleeping = 0;
        LOG_I("modem wake up, exit low power");
    }
}

/* 使用结束：仅减计数并刷新活跃时间，不立即休眠 */
static void _pm_unuse(eg800ak_lte_t *dev)
{
    if (dev->pm.busy_count > 0)
        dev->pm.busy_count--;
    dev->pm.last_active = os_svc_get_tick_ms();
}

/* 空闲裁决：计数为 0 且超时未活动才真正休眠。@retval 1=已休眠，0=未休眠 */
static int _net_pm_idle_check(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    int slept = 0;

    if (dev->pm.idle_timeout != 0 && !dev->pm.sleeping &&
        dev->pm.busy_count == 0 &&
        (os_svc_get_tick_ms() - dev->pm.last_active) >= dev->pm.idle_timeout) {
        bsp_gpio_write(BOARD_EG800AK_SLEEP_GPIO_IDX, 0);
        dev->pm.sleeping = 1;
        slept = 1;
    }

    if (slept) LOG_I("modem idle timeout, enter low power");
    return slept;
}

/* ================================================================
 *  net_dev_ops_t 核心操作——静态包装函数（net_dev_base_t* → eg800ak_lte_t*）
 * ================================================================ */

/* 硬件初始化：DTR 引脚 + AT 探测 + 低功耗使能 */
static int _net_init(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    int ret = ERR_OK;

    /* DTR 引脚初始化：推挽输出，默认拉高保持模组唤醒 */
    bsp_gpio_init(BOARD_EG800AK_SLEEP_GPIO_IDX);
    bsp_gpio_write(BOARD_EG800AK_SLEEP_GPIO_IDX, 1);

    _pm_use(dev);

    /* AT 探测 —— 确认模组退出透传并正常响应 */
    if (at_cmd_exec(channel, &(at_cmd_config_t){"AT", "OK", 200, 50, 50}) != 0) {
        LOG_E("AT no response");
        ret = ERR_HW;
        goto done;
    }

    /* 关闭回显 —— 避免命令回显干扰响应解析 */
    if (at_cmd_exec(channel, &(at_cmd_config_t){"ATE0", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* 低功耗 —— DTR 引脚控制休眠（高电平唤醒-低电平休眠） */
    if (at_cmd_exec(channel, &(at_cmd_config_t){"AT+QSCLKEX=1,1,10", "OK", 3, 50, 200}) != 0) {
        LOG_W("QSCLK failed, sleep disabled");
    }

    dev->base.state = NET_DEV_LINK_CONNECTING;
    LOG_I("init ok");

done:
    _pm_unuse(dev);
    return ret;
}

static int _net_deinit(net_dev_base_t *base)
{
    base->state = NET_DEV_LINK_DOWN;
    return ERR_OK;
}

/* 蜂窝联网流程：SIM→注册→附着→PDP 激活，链路打通后 state→LINK_UP */
static int _net_connect(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    int ret = ERR_OK;

    _pm_use(dev);

    /* 1. SIM 状态 —— 确认 SIM 卡在位且 PIN 已解锁 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+CPIN?", "+CPIN: READY", 5, 50, 1000}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    /* 2. ICCID —— 确认 SIM 卡可读，并缓存卡号（供 MQTT 上报 / 云端查流量） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QCCID", "OK", 3, 50, 200}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }
    {
        /* +QCCID: 89860000000000000000 → 冒号后第 1 个参数即卡号 */
        uint8_t *recv = NULL;
        uint16_t recv_len = 0;
        at_recv_get(channel, &recv, &recv_len);

        if (recv != NULL && recv_len > 0) {
            at_resp_param_get((const char *)recv, recv_len, 0,
                              dev->iccid, sizeof(dev->iccid));
            LOG_I("ICCID: %s", dev->iccid);
        }
    }

    /* 3. 网络注册状态 —— 等待模组注册到运营商网络 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+CREG?", "+CREG: ", 1, 50, 2000}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    /* 4. GPRS 附着 —— 必须附着成功才能进行 IP 业务 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+CGATT=1", "OK", 5, 50, 1000}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    /* 验证附着状态 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+CGATT?", "+CGATT: 1", 5, 50, 1000}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    /* 5. 配置 PDP 上下文: cid=1, IPv4, APN=3gnet(联通), 鉴权=NONE */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QICSGP=1,1,\"3gnet\",\"\",\"\",0", "OK", 3, 50, 200}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    /* 6. 去激活再激活 PDP —— 确保拿到干净的 IP */
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QIDEACT=1", "OK", 3, 50, 200});

    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QIACT=1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_NET_DOWN;
        goto done;
    }

    dev->base.state = NET_DEV_LINK_UP;
    LOG_I("network connected");

done:
    _pm_unuse(dev);
    return ret;
}

static int _net_disconnect(net_dev_base_t *base)
{
    base->state = NET_DEV_LINK_DOWN;
    return ERR_OK;
}

/**
 * @brief  查询信号强度：AT+CSQ → "+CSQ: <rssi>,<ber>"
 *
 * <rssi> 映射（3GPP TS 27.007）：
 *   0~31      标准映射：dBm = -113 + 2*rssi（0=≤-113dBm … 31=≥-51dBm）
 *   99        未知或不可测
 *   100~191   扩展 RSCP 映射：dBm = -116 + (rssi-100)（100=≤-116 … 191=≥-25）
 *   199       未知或不可测
 * 未知(99/199) → 0（约定 0=未知）；<ber> 仅记录，不对外提供。
 *
 * @param [out] rssi_dbm  信号强度（dBm，0=未知）；可为 NULL（仅刷新缓存）
 * @retval ERR_OK  查询成功
 * @retval ERR_HW  查询/解析失败
 */
static int _net_get_rssi(net_dev_base_t *base, int *rssi_dbm)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    uint8_t *recv = NULL;
    uint16_t recv_len = 0;
    char rssi_str[8];
    int rssi;
    int ret = ERR_OK;

    _pm_use(dev);

    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+CSQ", "+CSQ: ", 3, 50, 1000}) != 0) {
        LOG_W("CSQ query failed");
        ret = ERR_HW;
        goto done;
    }

    /* 解析 param[0]=<rssi>（"+CSQ: 28,99" → "28"） */
    at_recv_get(channel, &recv, &recv_len);
    if (recv == NULL || recv_len == 0 ||
        at_resp_param_get((const char *)recv, recv_len, 0,
                          rssi_str, sizeof(rssi_str)) <= 0) {
        LOG_W("CSQ parse failed");
        ret = ERR_HW;
        goto done;
    }

    rssi = atoi(rssi_str);

    if (rssi >= 0 && rssi <= 31) {
        dev->base.rssi = -113 + 2 * rssi;            /* 标准映射 */
    } else if (rssi >= 100 && rssi <= 191) {
        dev->base.rssi = -116 + (rssi - 100);        /* 扩展 RSCP 映射 */
    } else {
        dev->base.rssi = 0;                          /* 99/199 未知或不可测 */
    }

    LOG_I("RSSI: %d dBm", dev->base.rssi);
    if (rssi_dbm)
        *rssi_dbm = dev->base.rssi;

done:
    _pm_unuse(dev);
    return ret;
}

static int _net_power_off(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);

    _pm_use(dev);

    /* 模组下电 —— 内部关机并断开网络，POWERED DOWN 后 VDD_EXT 拉低 */
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QPOWD=1", "POWERED DOWN", 1, 50, 3000});
    dev->base.state = NET_DEV_LINK_DOWN;

    _pm_unuse(dev);
    return ERR_OK;
}

/* ================================================================
 *  net_dev_mqtt_ops_t MQTT 操作——静态包装函数
 * ================================================================ */

static int _mqtt_init(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    int ret = ERR_OK;

    _pm_use(dev);

    /* 先断开可能残留的 MQTT 会话（重连前清理） */
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QMTCLOSE=0", "OK", 1, 50, 100});

    /* QMTCFG "session": 关闭持久会话（clean session=1） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QMTCFG=\"session\",0,1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* QMTCFG "recv/mode": 接收模式=被动（0=AT 命令模式时被动收，非 URC 直推） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QMTCFG=\"recv/mode\",0,0,1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* QMTCFG "version": MQTT 版本 4 = MQTT v3.1.1 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QMTCFG=\"version\",0,4", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    LOG_I("mqtt session configured");

done:
    _pm_unuse(dev);
    return ret;
}

static int _mqtt_connect(net_dev_base_t *base, const mqtt_info_t *info)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    char cmd[256];
    int ret = ERR_OK;

    _pm_use(dev);

    snprintf(cmd, sizeof(cmd), "AT+QMTOPEN=0,%s,%d",
             info->broker_host, info->broker_port);

    /* 先断开可能残留的 MQTT 会话（重连前清理） */
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QMTCLOSE=0", "OK", 1, 50, 100});

    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){cmd, "+QMTOPEN: 0,0", 3, 50, 1000}) != 0) {
        LOG_E("mqtt open conn failed");
        ret = ERR_HW;
        goto done;
    }

    snprintf(cmd, sizeof(cmd), "AT+QMTCONN=0,%s,%s,%s",
             info->client_id, info->username, info->password);
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){cmd, "+QMTCONN: 0,0,0", 3, 50, 1000}) != 0) {
        LOG_E("mqtt connect failed");
        at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QMTCLOSE=0", "OK", 1, 50, 100});
        ret = ERR_HW;
        goto done;
    }

    LOG_I("mqtt connected to %s:%d",
          info->broker_host, info->broker_port);

done:
    _pm_unuse(dev);
    return ret;
}

static int _mqtt_subscribe(net_dev_base_t *base, uint8_t qos, const char *topic)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    char cmd[128];
    int ret = ERR_OK;

    _pm_use(dev);

    snprintf(cmd, sizeof(cmd), "AT+QMTSUB=0,1,%s,%d", topic, qos);
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){cmd, "+QMTSUB: 0,1,0,0", 3, 50, 500}) != 0) {
        LOG_E("mqtt subscribe failed: %s", topic);
        ret = ERR_HW;
        goto done;
    }

    LOG_I("subscribed: %s", topic);

done:
    _pm_unuse(dev);
    return ret;
}

static int _mqtt_publish(net_dev_base_t *base, uint8_t qos, const char *topic,
                         const char *payload, uint16_t len)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    char cmd[128];
    int ret = ERR_OK;

    _pm_use(dev);

    /* 进透传 → 发 payload：原子事务（锁由 at_cmd_seq_exec 内部管理）。
     * 不自动整段重试——发布非幂等，重发可能造成重复上报，
     * 重试决策由应用层（app_mqtt）负责。 */
    snprintf(cmd, sizeof(cmd), "AT+QMTPUBEX=0,0,%d,0,%s,%d", qos, topic, len);
    const at_cmd_config_t seq[] = {
        { cmd,     NULL,         1, 50, 200 },
        { payload, "+QMTPUBEX:", 1, 50, 500 },
    };
    if (at_cmd_seq_exec(channel, seq, ARRAY_SIZE(seq), 1, NULL) != AT_OK) {
        LOG_E("mqtt publish failed");
        ret = ERR_HW;
    }

    _pm_unuse(dev);
    return ret;
}

static int _mqtt_disconnect(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);

    _pm_use(dev);
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QMTCLOSE=0", "OK", 1, 50, 100});
    _pm_unuse(dev);
    LOG_I("mqtt disconnected");
    return ERR_OK;
}

/* ================================================================
 *  MQTT URC 解析 —— at_recv_remove 定点移除，不消费缓冲区头部
 * ================================================================ */

/**
 * @brief  从 AT 缓冲区提取一条 +QMTRECV: 消息
 *
 * AT 响应格式: +QMTRECV: <client_idx>,<msgid>,"<topic>",<payload_len>,<payload>
 * param[0]=client_idx, param[1]=msgid, param[2]=topic, param[3]=payload_len, param[4]=payload
 *
 * 使用 at_recv_remove(offset, len) 定点移除当前行，而非从头部消费，
 * 避免连带删除 +QMTRECV: 前后可能夹带的 +QMTSTAT: 等 URC。
 */
static int _mqtt_recv_msg(net_dev_base_t *base, net_dev_mqtt_msg_t *msg,
                           uint8_t *work_buf, uint16_t work_buf_size)
{
    uint8_t  channel = _ch(base);
    uint8_t *raw;
    char    *line, *eol;
    uint16_t total, offset, line_len;
    int16_t  t_len, j_len;

    at_recv_get(channel, &raw, &total);

    if (at_urc_check(channel, EG800AK_URC_MQTT_RECV) != AT_OK)
        return 0;

    /* 定位 +QMTRECV: 行 */
    line = strstr((const char *)raw, "+QMTRECV:");
    if (!line)
        return 0;

    eol = strstr(line, "\r\n");
    if (eol) {
        *eol = '\0';
        line_len = (uint16_t)(eol - line);
    } else {
        line_len = (uint16_t)strlen(line);
    }

    /* 提取 param[2]=topic → work_buf 头部 */
    t_len = at_resp_param_get(line, line_len, 2,
                              (char *)work_buf, work_buf_size);
    if (t_len > 2 && work_buf[0] == '"') {
        t_len -= 2;
        memmove(work_buf, work_buf + 1, (uint16_t)t_len);
    }
    if (t_len > 0) {
        work_buf[t_len] = '\0';  /* NUL 结尾，供 strcmp/日志使用 */
    }
    msg->topic     = work_buf;
    msg->topic_len = (uint16_t)(t_len > 0 ? t_len : 0);

    /* 提取 param[4]=payload → work_buf 紧随 topic 之后 */
    uint16_t topic_used = (uint16_t)(t_len > 0 ? t_len + 1 : 1);  /* +1 for '\0' */
    j_len = 0;
    if (topic_used < work_buf_size) {
        j_len = at_resp_param_get(line, line_len, 4,
                                  (char *)(work_buf + topic_used),
                                  work_buf_size - topic_used);
        if (j_len > 2 && work_buf[topic_used] == '"') {
            j_len -= 2;
            memmove(work_buf + topic_used,
                    work_buf + topic_used + 1, (uint16_t)j_len);
        }
    }
    msg->payload     = (j_len > 0) ? (work_buf + topic_used) : NULL;
    msg->payload_len = (uint16_t)(j_len > 0 ? j_len : 0);

    /* 从缓冲区移除该行 */
    offset = (uint16_t)(line - (const char *)raw);
    if (eol) {
        *eol = '\r';  /* 恢复 */
        line_len = (uint16_t)(eol + 2 - line);
    } else {
        line_len = (uint16_t)((const char *)raw + total - line);
    }

    at_recv_remove(channel, offset, line_len);
    return 1;
}

/**
 * @brief  检测 +QMTSTAT: URC（MQTT 断连通知）
 *
 * 使用 at_recv_remove(offset, len) 定点移除 URC 行，而非从头部消费。
 * 无论 +QMTSTAT: 在缓冲区中的位置如何（前后可能夹有 +QMTRECV: 消息），
 * 只移除自身一行，其他数据保持不动。
 */
static int _mqtt_check_status(net_dev_base_t *base)
{
    uint8_t channel = _ch(base);
    uint8_t *raw;
    uint16_t total;

    at_recv_get(channel, &raw, &total);

    if (at_urc_check(channel, EG800AK_URC_MQTT_STAT) != AT_OK)
        return NET_DEV_MQTT_STAT_IDLE;

    /* 定位 +QMTSTAT: 行并移除 */
    char *line = strstr((const char *)raw, "+QMTSTAT:");
    if (!line)
        return NET_DEV_MQTT_STAT_IDLE;

    char *eol = strstr(line, "\r\n");
    uint16_t offset = (uint16_t)(line - (const char *)raw);
    uint16_t line_len = eol ? (uint16_t)(eol + 2 - line) : (uint16_t)((const char *)raw + total - line);

    LOG_W("MQTT status URC: %.*s",
          eol ? (int)(eol - line) : (int)strlen(line), line);

    at_recv_remove(channel, offset, line_len);
    return NET_DEV_MQTT_STAT_DOWN;
}

/* ================================================================
 *  net_dev_cellular_ops_t 蜂窝身份——静态包装函数
 * ================================================================ */

static int _cellular_check_sim(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    uint8_t *recv = NULL;
    uint16_t recv_len = 0;
    int ret = ERR_OK;

    _pm_use(dev);

    if (at_cmd_exec(channel, &(at_cmd_config_t){"AT+CPIN?", "+CPIN: READY", 5, 50, 1000}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    if (at_cmd_exec(channel, &(at_cmd_config_t){"AT+QCCID", "OK", 3, 50, 200}) == 0) {
        at_recv_get(channel, &recv, &recv_len);
        if (recv != NULL && recv_len > 0) {
            /* +QCCID: 89860000000000000000 → param[0] */
            at_resp_param_get((const char *)recv, recv_len, 0,
                              dev->iccid, sizeof(dev->iccid));
        }
    }

    LOG_I("SIM ready");

done:
    _pm_unuse(dev);
    return ret;
}

static int _cellular_get_iccid(net_dev_base_t *base, char *buf, uint16_t size)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    if (dev == NULL || buf == NULL || size == 0)
        return ERR_PARAM;

    snprintf(buf, size, "%s", dev->iccid);
    return ERR_OK;
}

static int _cellular_get_operator(net_dev_base_t *base, char *buf, uint16_t size)
{
    (void)base;
    if (buf == NULL || size == 0)
        return ERR_PARAM;
    buf[0] = '\0';
    return ERR_NOT_SUPPORT;
}

/* ================================================================
 *  net_dev_http_ops_t HTTP(S) 操作——静态包装函数
 * ================================================================ */

static int _http_init(net_dev_base_t *base)
{
    eg800ak_lte_t *dev = container_of(base, eg800ak_lte_t, base);
    uint8_t channel = _ch(base);
    int ret = ERR_OK;

    _pm_use(dev);

    /* 先关闭可能残留的 HTTP 服务 */
    at_cmd_exec(channel,
                &(at_cmd_config_t){"AT+QHTTPSTOP", "OK", 3, 50, 5000});

    /* 1. 绑定 HTTP 上下文到已激活的 PDP（PDP 在 _net_connect 中激活） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QHTTPCFG=\"contextid\",1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* 2. 开启 HTTP 响应头 —— 用于 _http_read_resp 解析 status_code */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QHTTPCFG=\"responseheader\",1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* 3. 绑定 SSL 上下文（TLS 场景使用 sslctxid=1） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QHTTPCFG=\"sslctxid\",1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* 4. SSL 参数配置 —— 开发阶段使用宽松策略 */
    /* sslversion=4: TLS 1.2 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QSSLCFG=\"sslversion\",1,4", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }
    /* ciphersuite=0xFFFF: 允许全部加密套件 */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QSSLCFG=\"ciphersuite\",1,0xFFFF", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }
    /* seclevel=0: 不验证服务器证书（正式部署后应改为 2） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QSSLCFG=\"seclevel\",1,0", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    /* 5. 开启自定义请求头（最后开启，确保上述配置先生效） */
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QHTTPCFG=\"requestheader\",1", "OK", 3, 50, 200}) != 0) {
        ret = ERR_HW;
        goto done;
    }

    LOG_I("http(s) init ok");

done:
    _pm_unuse(dev);
    return ret;
}

static int _http_deinit(net_dev_base_t *base)
{
    (void)base;
    return ERR_OK;
}

/**
 * @brief  从完整 URL 中提取 path 部分
 *         例: "https://iot-api.heclouds.com/check?ver=1" → "/check?ver=1"
 * @return 指向 path 的指针（URL 内部，不需要 free）
 */
static const char *_url_get_path(const char *url)
{
    const char *p = strstr(url, "://");
    if (p) p += 3; else p = url;
    p = strchr(p, '/');
    return p ? p : "/";
}

/**
 * @brief  构造 HTTP 请求文本（GET/POST 复用，写入调用者提供的 buf）
 * @param  buf      输出缓冲区
 * @param  buf_size 缓冲区容量（字节）
 * @param  url      完整 URL（用于提取 path 和 Host 头）
 * @param  method   "GET" / "POST"
 * @param  headers  自定义请求头，NULL 收尾
 * @param  body     POST body（GET 时为 NULL）
 * @param  body_len body 字节数（GET 时为 0）
 * @retval >=0  有效字节数
 * @retval <0   ERR_RANGE 缓冲区不足
 */
static int _http_build_text(uint8_t *buf, uint16_t buf_size,
                            const char *url, const char *method,
                            const char *const headers[],
                            const char *body, uint16_t body_len)
{
    int   size = (int)buf_size;
    int   pos = 0, ret;

    char path_buf[128];
    const char *path = _url_get_path(url);
    int path_len = snprintf(path_buf, sizeof(path_buf), "%s", path);
    if (path_len < 0 || path_len >= (int)sizeof(path_buf))
        return ERR_RANGE;

    char host_buf[128];
    const char *h_start = strstr(url, "://");
    h_start = h_start ? h_start + 3 : url;
    const char *h_end = strchr(h_start, '/');
    size_t h_len = h_end ? (size_t)(h_end - h_start) : strlen(h_start);
    if (h_len >= sizeof(host_buf))
        return ERR_RANGE;
    memcpy(host_buf, h_start, h_len);
    host_buf[h_len] = '\0';

    ret = snprintf((char *)buf + pos, size - pos,
                   "%s %s HTTP/1.1\r\nHost: %s\r\n",
                   method, path_buf, host_buf);
    if (ret < 0 || ret >= size - pos) return ERR_RANGE;
    pos += ret;

    if (headers) {
        for (int i = 0; headers[i]; i++) {
            ret = snprintf((char *)buf + pos, size - pos, "%s\r\n", headers[i]);
            if (ret < 0 || ret >= size - pos) return ERR_RANGE;
            pos += ret;
        }
    }

    ret = snprintf((char *)buf + pos, size - pos, "Connection: close\r\n");
    if (ret < 0 || ret >= size - pos) return ERR_RANGE;
    pos += ret;

    if (body && body_len > 0) {
        ret = snprintf((char *)buf + pos, size - pos,
                       "Content-Length: %u\r\n\r\n%s",
                       (unsigned int)body_len, body);
        if (ret < 0 || ret >= size - pos) return ERR_RANGE;
        pos += ret;
    } else {
        ret = snprintf((char *)buf + pos, size - pos, "\r\n");
        if (ret < 0 || ret >= size - pos) return ERR_RANGE;
        pos += ret;
    }

    return pos;
}

/**
 * @brief  读取 HTTP 响应 → 解析状态码 + 头部 → 截取数据体 → 填入 http_response_t
 *
 * swap 已生效：AT 接收缓冲区指向 resp->body，数据直接写入调用者缓冲区。
 *
 * 模组响应时序（QHTTPREAD 回调阶段，responseheader=1 时）：
 *   +QHTTPREAD: NNN\r\n      ← AT 状态行
 *   CONNECT\r\n
 *   HTTP/1.1 200 OK\r\n
 *   Content-Length: NNN\r\n
 *   \r\n
 *   <数据体>\r\n
 *   OK\r\n
 *
 * \r\nOK\r\n 位于数据体尾部。固件二进制可能含同序列，不能正向
 * 搜索（首个匹配可能在数据中间）。改为反向搜索——最后一个
 * \r\nOK\r\n 必是真正的响应尾部。
 */
static int _http_read_resp(uint8_t channel, http_response_t *resp, uint32_t timeout_ms)
{
    if (at_cmd_exec(channel,
                    &(at_cmd_config_t){"AT+QHTTPREAD=5", "+QHTTPREAD: ", 3, 50, (uint16_t)timeout_ms}) != 0) {
        LOG_E("http read failed");
        return ERR_HW;
    }

    uint8_t *raw;
    uint16_t total;
    at_recv_get(channel, &raw, &total);
    uint8_t *data = raw;
    uint16_t dlen = total;

    /* 剥离 CONNECT\r\n 首行 */
    if (raw != NULL && total > 0) {
        char *hdr = strstr((const char *)raw, "CONNECT");
        if (hdr != NULL) {
            char *eol = strstr(hdr, "\r\n");
            if (eol != NULL) {
                data = (uint8_t *)(eol + 2);
                dlen = (uint16_t)(total - (uint16_t)(data - raw));
            }
        }
    }

    /* 解析 HTTP 状态行: "HTTP/1.1 200 OK\r\n" → 提取 200 */
    resp->status_code = 0;
    if (dlen > 0) {
        char *line_end = strstr((const char *)data, "\r\n");
        if (line_end) {
            char *code_start = strchr((const char *)data, ' ');
            if (code_start)
                resp->status_code = atoi(code_start + 1);

            /* 跳过所有响应头，定位 body 起始（\r\n\r\n） */
            char *body_start = strstr(line_end + 2, "\r\n\r\n");
            if (body_start) {
                body_start += 4;
                dlen = (uint16_t)(dlen - (uint16_t)((uint8_t *)body_start - data));
                data = (uint8_t *)body_start;
            }
        }
    }

    /* 反向搜索最后一个 \r\nOK\r\n 并截断 */
    {
        const char ok[] = "\r\nOK\r\n";
        const int  ok_len = 6;
        int i;
        for (i = (int)dlen - ok_len; i >= 0; i--) {
            if (memcmp(data + i, ok, ok_len) == 0) {
                dlen = (uint16_t)i;
                break;
            }
        }
    }

    /* 将 body 写入 resp 缓冲区（swap 场景下 data == resp->body，无需拷贝） */
    if (resp->body != data)
        memmove(resp->body, data, dlen);

    if (dlen < resp->body_buf_size)
        resp->body[dlen] = '\0';

    resp->body_len = dlen;

    LOG_I("http resp: HTTP %d, body %d bytes (rx total %d)",
          resp->status_code, (int)dlen, (int)total);
    return ERR_OK;
}

/**
 * @brief  HTTP(S) GET 请求
 *
 * 1. req->url → AT+QHTTPURL + send
 * 2. 构造 HTTP 请求文本 → AT+QHTTPGET + send
 * 3. at_recv_buf_swap → AT+QHTTPREAD → 响应零拷贝写入 resp->body
 */
static int _http_get(net_dev_base_t *base, const http_request_t *req, http_response_t *resp)
{
    eg800ak_lte_t *dev     = container_of(base, eg800ak_lte_t, base);
    uint8_t        channel = _ch(base);
    uint8_t *swap_buf  = resp->body;
    uint16_t swap_size = (uint16_t)resp->body_buf_size;
    uint16_t swap_len  = 0;
    uint16_t timeout_s = (uint16_t)(req->timeout_ms / 1000);
    uint16_t to_ms     = (uint16_t)req->timeout_ms;
    uint8_t  swapped   = 0;
    char     cmd[64];
    int      url_len, ret;

    /* 透传对指令序列：进透传 → 发数据（原子事务，失败整段重试）。
     * cmd 内容在使用前由 snprintf 填充，此处仅保存指针。
     * URL 与请求文本为定长透传数据：置 cmd_len 逐字节原样，不补行尾。 */
    const at_cmd_config_t url_seq[] = {
        { cmd,      "CONNECT", 3, 50, to_ms },
        { req->url, "OK",      1, 50, to_ms, (uint16_t)strlen(req->url) },
    };
    at_cmd_config_t get_seq[] = {
        { cmd,                        "CONNECT",    3, 50, to_ms },
        { (const char *)req->work_buf, "+QHTTPGET", 1, 50, to_ms },
    };

    if (!req->work_buf || req->work_buf_size == 0)
        return ERR_PARAM;

    _pm_use(dev);
    at_session_lock(channel);

    /* Step 1: URL（直接发送，不拷贝——URL 由上层保证生命周期至 HTTP 请求完成） */
    url_len = (int)strlen(req->url);

    /* Step 2: 设置 URL —— 进透传 → 发 URL，原子事务，失败整段重试（重新进透传）。
     * 外层会话锁保留：保护整个 HTTP 事务（URL→请求→读响应）不被其他任务打断，
     * at_cmd_seq_exec 内部锁为递归锁，可安全嵌套。 */
    snprintf(cmd, sizeof(cmd), "AT+QHTTPURL=%d,%d", url_len, timeout_s);
    if (at_cmd_seq_exec(channel, url_seq, ARRAY_SIZE(url_seq), 2, NULL) != AT_OK) {
        LOG_E("http set url failed");
        ret = ERR_HW;
        goto cleanup;
    }

    /* Step 3: 构造 GET 请求文本 → req->work_buf */
    ret = _http_build_text(req->work_buf, req->work_buf_size,
                           req->url, "GET", req->headers, NULL, 0);
    if (ret < 0)
        goto cleanup;

    /* 发送 GET 请求文本 —— 进透传 → 发文本，原子事务，失败整段重试（GET 幂等） */
    snprintf(cmd, sizeof(cmd), "AT+QHTTPGET=%d,%d", timeout_s, (uint16_t)ret);
    get_seq[1].cmd_len = (uint16_t)ret;
    if (at_cmd_seq_exec(channel, get_seq, ARRAY_SIZE(get_seq), 2, NULL) != AT_OK) {
        LOG_E("http GET request failed");
        ret = ERR_HW;
        goto cleanup;
    }

    /* Step 4: swap AT 接收缓冲到 resp->body，零拷贝读取响应 */
    at_recv_buf_swap(channel, &swap_buf, &swap_size, &swap_len);
    swapped = 1;

    ret = _http_read_resp(channel, resp, req->timeout_ms);

cleanup:
    if (swapped)
        at_recv_buf_swap(channel, &swap_buf, &swap_size, &swap_len);
    at_session_unlock(channel);
    _pm_unuse(dev);
    return ret;
}

/**
 * @brief  HTTP(S) POST 请求
 */
static int _http_post(net_dev_base_t *base, const http_request_t *req, http_response_t *resp)
{
    eg800ak_lte_t *dev     = container_of(base, eg800ak_lte_t, base);
    uint8_t        channel = _ch(base);
    uint8_t *swap_buf  = resp->body;
    uint16_t swap_size = (uint16_t)resp->body_buf_size;
    uint16_t swap_len  = 0;
    uint16_t timeout_s = (uint16_t)(req->timeout_ms / 1000);
    uint16_t to_ms     = (uint16_t)req->timeout_ms;
    uint8_t  swapped   = 0;
    char     cmd[64];
    int      url_len, ret;

    /* 透传对指令序列：进透传 → 发数据（原子事务，失败整段重试）。
     * cmd 内容在使用前由 snprintf 填充，此处仅保存指针。
     * URL 与请求文本为定长透传数据：置 cmd_len 逐字节原样，不补行尾。 */
    const at_cmd_config_t url_seq[] = {
        { cmd,      "CONNECT", 3, 50, to_ms },
        { req->url, "OK",      1, 50, to_ms, (uint16_t)strlen(req->url) },
    };
    at_cmd_config_t post_seq[] = {
        { cmd,                        "CONNECT",    3, 50, to_ms },
        { (const char *)req->work_buf, "+QHTTPPOST", 1, 50, to_ms },
    };

    if (!req->work_buf || req->work_buf_size == 0)
        return ERR_PARAM;

    _pm_use(dev);
    at_session_lock(channel);

    /* Step 1: URL（直接发送，不拷贝） */
    url_len = (int)strlen(req->url);

    /* Step 2: 设置 URL —— 进透传 → 发 URL，原子事务，失败整段重试（重新进透传）。
     * 外层会话锁保留：保护整个 HTTP 事务，at_cmd_seq_exec 内部锁为递归锁。 */
    snprintf(cmd, sizeof(cmd), "AT+QHTTPURL=%d,%d", url_len, timeout_s);
    if (at_cmd_seq_exec(channel, url_seq, ARRAY_SIZE(url_seq), 2, NULL) != AT_OK) {
        LOG_E("http set url failed");
        ret = ERR_HW;
        goto cleanup;
    }

    /* Step 3: 构造 POST 请求文本 → req->work_buf */
    ret = _http_build_text(req->work_buf, req->work_buf_size,
                           req->url, "POST", req->headers,
                           (const char *)req->body, (uint16_t)req->body_len);
    if (ret < 0)
        goto cleanup;

    /* 发送 POST 请求文本 —— 进透传 → 发文本，原子事务。
     * 不自动整段重试：POST 非幂等，重发可能造成服务端重复处理，
     * 重试决策由上层负责。 */
    snprintf(cmd, sizeof(cmd), "AT+QHTTPPOST=%d,%d,%d", (uint16_t)ret, timeout_s, timeout_s);
    post_seq[1].cmd_len = (uint16_t)ret;
    if (at_cmd_seq_exec(channel, post_seq, ARRAY_SIZE(post_seq), 1, NULL) != AT_OK) {
        LOG_E("http POST request failed");
        ret = ERR_HW;
        goto cleanup;
    }

    /* Step 4: swap AT 接收缓冲到 resp->body，零拷贝读取响应 */
    at_recv_buf_swap(channel, &swap_buf, &swap_size, &swap_len);
    swapped = 1;

    ret = _http_read_resp(channel, resp, req->timeout_ms);

cleanup:
    if (swapped)
        at_recv_buf_swap(channel, &swap_buf, &swap_size, &swap_len);
    at_session_unlock(channel);
    _pm_unuse(dev);
    return ret;
}

/* ================================================================
 *  虚表实例定义
 * ================================================================ */

const net_dev_ops_t g_eg800ak_lte_net_dev_ops = {
    .init = _net_init,
    .deinit = _net_deinit,
    .connect = _net_connect,
    .disconnect = _net_disconnect,
    .get_rssi = _net_get_rssi,
    .pm_idle_check = _net_pm_idle_check,
    .power_off = _net_power_off,
};

const net_dev_http_ops_t g_eg800ak_lte_http_ops = {
    .init   = _http_init,
    .deinit = _http_deinit,
    .get    = _http_get,
    .post   = _http_post,
};

const net_dev_mqtt_ops_t g_eg800ak_lte_mqtt_ops = {
    .init         = _mqtt_init,
    .deinit       = NULL,                /**< 未实现                             */
    .connect      = _mqtt_connect,
    .disconnect   = _mqtt_disconnect,
    .subscribe    = _mqtt_subscribe,
    .unsubscribe  = NULL,                /**< 未实现                             */
    .publish      = _mqtt_publish,
    .keepalive    = NULL,                /**< 未实现                             */
    .recv_msg     = _mqtt_recv_msg,
    .check_status = _mqtt_check_status,
};

const net_dev_cellular_ops_t g_eg800ak_lte_cellular_ops = {
    .check_sim = _cellular_check_sim,
    .get_iccid = _cellular_get_iccid,
    .get_operator = _cellular_get_operator,
};
