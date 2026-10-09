/**
 * @file    net_svc.c
 * @brief   网络链路服务实现 —— 周期巡检 + 链路归一 + 变化通知 + 恢复
 */

#include "net_svc.h"

#include <stdio.h>

#include "os_svc.h"
#include "error_code.h"

#define LOG_TAG "net_svc"
#include "log_svc.h"

/* RSSI 与巡检不必同频：每两轮取一次，省一次 AT 往返 */
#define NET_SVC_RSSI_EVERY          2u

static struct {
    uint8_t          used;          /**< 已初始化                    */
    uint8_t          running;       /**< 任务运行中                  */
    volatile uint8_t stop_req;      /**< 请求停止（跨任务写）         */
    volatile uint8_t recover_req;   /**< 请求重新入网（跨任务写）     */

    os_task_handle_t task;          /**< 服务任务句柄                */
    net_dev_base_t  *dev;           /**< 设备实例（静态生命周期）     */
    uint32_t         period_ms;     /**< 巡检周期                    */

    net_svc_event_fn on_event;      /**< 链路变化回调                */
    void            *user;          /**< 回调透传                    */

    net_svc_info_t   info;          /**< 对外快照                    */
    uint8_t          rssi_tick;     /**< RSSI 抽取计数                */
} s_svc;

/* 驱动原始态 + 是否拿到 IP → 链路语义（驱动枚举到此为止，不再往外传） */
static net_svc_link_t to_link(net_dev_state_t st, uint8_t has_ip)
{
    if (st == NET_DEV_STATE_ERR)
        return NET_SVC_LINK_MODEM_ERR;
    if (st != NET_DEV_STATE_UP)
        return NET_SVC_LINK_DOWN;

    return has_ip ? NET_SVC_LINK_READY : NET_SVC_LINK_NO_IP;
}

/* 巡检一次：查状态 → 按需取 IP / RSSI → 归一 → 变化则通知 */
static void net_svc_poll(void)
{
    net_svc_info_t  info;
    net_svc_link_t  link;
    net_dev_state_t dev_state;
    uint8_t         changed;

    info.ip[0]    = '\0';
    info.rssi_dbm = s_svc.info.rssi_dbm;    /* 无新值就沿用上次 */

    (void)net_dev_get_status(s_svc.dev);
    dev_state = s_svc.dev->state;

    /* 只有模组自称在网才值得再花一次 AT 往返去取 IP */
    if (dev_state == NET_DEV_STATE_UP) {
        uint8_t has_ip = (net_dev_get_ip(s_svc.dev, info.ip,
                                         sizeof(info.ip)) == ERR_OK) ? 1u : 0u;

        link = to_link(dev_state, has_ip);
    } else {
        link = to_link(dev_state, 0u);
    }

    if (link == NET_SVC_LINK_READY) {
        if (++s_svc.rssi_tick >= NET_SVC_RSSI_EVERY) {
            s_svc.rssi_tick = 0u;
            (void)net_dev_get_rssi(s_svc.dev, &info.rssi_dbm);
        }
    } else {
        info.rssi_dbm   = 0;
        s_svc.rssi_tick = 0u;
    }

    info.link = link;

    /* 先落快照再回调：回调里查 net_svc_get_info 应看到新值 */
    changed = (s_svc.info.link != link) ? 1u : 0u;
    s_svc.info = info;

    if (!changed || s_svc.on_event == NULL)
        return;

    if (link == NET_SVC_LINK_READY) {
        LOG_I("link up: ip=%s", s_svc.info.ip);
        s_svc.on_event(NET_SVC_EV_LINK_UP, s_svc.user);
    } else {
        LOG_W("link down: link=%d", (int)link);
        s_svc.on_event(NET_SVC_EV_LINK_DOWN, s_svc.user);
    }
}

/* 执行一次重入网（由恢复请求触发，幂等） */
static void net_svc_do_recover(void)
{
    int ret;

    LOG_I("recover: re-join %s", s_svc.dev->name);

    ret = net_dev_init(s_svc.dev);          /* 幂等：已入网时直接成功 */
    if (ret != ERR_OK)
        LOG_E("re-join failed: %s", err_code_name(ret));

    os_svc_task_delay(NET_SVC_RECOVER_SETTLE_MS);
    net_svc_poll();
}

/* 服务任务：周期巡检 + 响应恢复请求 */
static void net_svc_task(void *arg)
{
    UNUSED(arg);

    net_svc_poll();                         /* 首拍先取真实状态 */

    while (!s_svc.stop_req) {
        os_svc_task_delay(s_svc.period_ms);

        if (s_svc.stop_req)
            break;

        if (s_svc.recover_req) {
            s_svc.recover_req = 0u;
            net_svc_do_recover();
            continue;
        }

        net_svc_poll();
    }

    s_svc.running = 0u;
    s_svc.task    = NULL;
    os_svc_task_delete(NULL);
}

int net_svc_init(const net_svc_cfg_t *cfg)
{
    if (cfg == NULL || cfg->dev == NULL)
        return ERR_PARAM;
    if (s_svc.used)
        return ERR_EXIST;

    s_svc.dev       = cfg->dev;
    s_svc.period_ms = cfg->period_ms;
    s_svc.on_event  = cfg->on_event;
    s_svc.user      = cfg->user;
    s_svc.info.link = NET_SVC_LINK_DOWN;    /* 以"未就绪"为初态，首拍刷新 */
    s_svc.used      = 1u;

    LOG_I("ready: dev=%s period=%ums", s_svc.dev->name, (unsigned)s_svc.period_ms);
    return ERR_OK;
}

int net_svc_start(void)
{
    if (!s_svc.used)
        return ERR_NOT_READY;
    if (s_svc.running)
        return ERR_OK;

    s_svc.stop_req    = 0u;
    s_svc.recover_req = 0u;
    s_svc.running     = 1u;

    s_svc.task = os_svc_task_create("net_svc", net_svc_task, NULL,
                                    NET_SVC_TASK_STACK_WORDS, OS_PRIO_NORMAL);
    if (s_svc.task == NULL) {
        s_svc.running = 0u;
        return ERR_NO_MEM;
    }

    return ERR_OK;
}

int net_svc_stop(void)
{
    uint32_t waited = 0u;

    if (!s_svc.used)
        return ERR_NOT_READY;
    if (!s_svc.running)
        return ERR_OK;

    s_svc.stop_req = 1u;

    while (s_svc.running && waited < NET_SVC_STOP_WAIT_MS) {
        os_svc_task_delay(10u);
        waited += 10u;
    }

    if (s_svc.running)
        return ERR_TIMEOUT;

    s_svc.task = NULL;
    return ERR_OK;
}

uint8_t net_svc_is_linked(void)
{
    return (s_svc.info.link == NET_SVC_LINK_READY) ? 1u : 0u;
}

void net_svc_get_info(net_svc_info_t *out)
{
    if (out == NULL)
        return;

    *out = s_svc.info;
}

int net_svc_request_recover(void)
{
    if (!s_svc.used || !s_svc.running)
        return ERR_NOT_READY;
    if (s_svc.info.link == NET_SVC_LINK_READY)
        return ERR_OK;                      /* 已就绪：不重复动作 */

    s_svc.recover_req = 1u;                 /* 单字节标志，任务下一拍取走 */
    return ERR_OK;
}
