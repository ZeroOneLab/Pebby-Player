/**
 * @file    app_net.c
 * @brief   应用层网络装配 —— 按注册名解析设备句柄，交给网络服务托管
 *
 * 装配点职责：把"设备实例"与"服务配置"接起来；应用其余部分只读 net_svc 快照。
 */

#include "app_net.h"

#include "app_config.h"

#define LOG_TAG "app_net"
#include "log_svc.h"

#include "common.h"
#include "error_code.h"
#include "net_dev.h"
#include "net_svc.h"
#include "os_svc.h"
#include "time_svc.h"

#if APP_NET_EN

static net_dev_base_t *s_dev;

/* 校时一次并写入 RTC：拿到时间戳就交给时间服务换算与保存 */
static void net_time_sync(void)
{
    uint32_t epoch;

    for (uint8_t i = 0u; i < 10; i++) {
        int ret = net_dev_get_time(s_dev, APP_NTP_SERVER, APP_NTP_TZ_HOURS,
                                   &epoch);

        if (ret == ERR_OK) {
            if (time_svc_set_epoch(epoch) != ERR_OK)
                LOG_E("rtc write failed");
            return;
        }
        if (ret != ERR_AGAIN) {
            LOG_W("time get failed: %s", err_code_name(ret));
            return;
        }
        os_svc_task_delay(100);
    }

    LOG_W("time sync gave up, rtc keeps its own pace");
}

/* 链路变化：只做日志，恢复动作由需要的一方按需调用 net_svc_request_recover() */
static void on_net_event(net_svc_ev_t ev, void *user)
{
    net_svc_info_t info;

    UNUSED(user);

    net_svc_get_info(&info);

    if (ev == NET_SVC_EV_LINK_UP) {
        LOG_I("net up: ip=%s rssi=%ddBm", info.ip, (int)info.rssi_dbm);

#if APP_NTP_EN
        net_time_sync();        /* 链路重建时会再校一次，RTC 可能已经飘了 */
#endif
        return;
    }

    switch (info.link) {
    case NET_SVC_LINK_MODEM_ERR: LOG_E("net down: modem no response");      break;
    case NET_SVC_LINK_NO_IP:     LOG_W("net down: joined but no IP");       break;
    default:                     LOG_W("net down: not joined");    break;
    }
}

int app_net_init(void)
{
    /* 按注册名解析句柄：APP_NET0_DEV_NAME 是唯一真相源，
       应用侧不出现 &s_net0.base 这类实例直引 */
    net_dev_base_t *dev = net_dev_registry_find(APP_NET0_DEV_NAME);
    s_dev = dev;

    if (dev == NULL) {
        LOG_E("net device \"%s\" not registered", APP_NET0_DEV_NAME);
        return ERR_NOT_FOUND;
    }

    net_svc_cfg_t cfg = {
        .dev       = dev,               /* 传句柄，不传名字 */
        .period_ms = APP_NET_POLL_MS,
        .on_event  = on_net_event,
    };

    if (net_svc_init(&cfg) != ERR_OK) {
        LOG_E("net_svc init failed");
        return ERR_FAIL;
    }

    if (net_svc_start() != ERR_OK) {
        LOG_E("net_svc start failed");
        return ERR_FAIL;
    }

    return ERR_OK;
}

#endif /* APP_NET_EN */
