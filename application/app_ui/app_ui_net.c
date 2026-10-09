/**
 * @file    app_ui_net.c
 * @brief   网络页面 —— 连接状态 / 账号信息 只读显示
 *
 * 数据来源：net_svc 的只读快照（链路状态 / 异常分层 / IP）。
 * 本页不与模组做任何交互，也不再直接读驱动结构体——链路状态的唯一真相源是 net_svc。
 */

#include "app_ui_net.h"

#include "app_config.h"
#include "common.h"

#include "net_svc.h"
#include "app_settings_net.h"

#include "os_svc.h"

#include <stdio.h>
#include <string.h>

/* ================================================================
 *  显示缓冲
 * ================================================================ */

char g_app_net_mod_stat[16]  = "未就绪";
char g_app_net_wifi_stat[16] = "未就绪";
char g_app_net_ip[16]        = "--";
char g_app_net_ssid[33]      = "--";
char g_app_net_pwd[65]       = "--";

static uint32_t s_tick_ms;   /**< 上次刷新时刻 */

/* ================================================================
 *  页面回调
 * ================================================================ */

/* 节流刷新连接状态与账号信息 */
void app_net_loop(void)
{
    uint32_t       now = os_svc_get_tick_ms();
    net_svc_info_t info;
    const char    *mod;
    const char    *wifi;

    /* 1s 节流：快照由 net_svc 按自身周期刷新，此处只影响显示滞后 */
    if ((now - s_tick_ms) < 1000u) return;
    s_tick_ms = now;

    net_svc_get_info(&info);

    /* 链路语义直接给结论，显示层不再解读驱动状态 */
    switch (info.link) {
    case NET_SVC_LINK_READY:     mod = "正常";   wifi = "已连接";   break;
    case NET_SVC_LINK_MODEM_ERR: mod = "异常";   wifi = "未就绪";   break;
    case NET_SVC_LINK_NO_IP:     mod = "正常";   wifi = "未获取IP"; break;
    case NET_SVC_LINK_DOWN:      mod = "正常";   wifi = "未连接";   break;
    default:                     mod = "未就绪"; wifi = "未就绪";   break;
    }

    snprintf(g_app_net_mod_stat, sizeof(g_app_net_mod_stat), "%s", mod);
    snprintf(g_app_net_wifi_stat, sizeof(g_app_net_wifi_stat), "%s", wifi);

    /* 本机 IP：仅链路就绪时显示，否则 "--" */
    if (info.link == NET_SVC_LINK_READY && info.ip[0] != '\0')
        snprintf(g_app_net_ip, sizeof(g_app_net_ip), "%s", info.ip);
    else
        snprintf(g_app_net_ip, sizeof(g_app_net_ip), "--");

    /* 账号信息（配置值，只读） */
    snprintf(g_app_net_ssid, sizeof(g_app_net_ssid), "%s", app_settings_net_ssid());
    snprintf(g_app_net_pwd, sizeof(g_app_net_pwd), "%s", app_settings_net_pwd());
}
