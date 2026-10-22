/**
 * @file    usb_svc.c
 * @brief   USB 设备服务（设备级）—— 上电待命 / 枚举状态查询
 *
 * 职责：
 *  - USB 设备常驻上电：断开残留连接后接入总线，主机随时可枚举
 *  - 主机枚举状态查询与等待（供开机等待、诊断使用）
 *
 * 分层约定：
 *  - 本文件不引用任何 USB 功能模块（MSC / CDC）与产品绑定
 *  - 功能模块由应用层按功能宏组装：usb_msc_svc（MSC 策略）、usb_cdc_if（CDC 数据面）
 *  - 整体由 APP_USB_EN 裁剪（=0 时编译为空单元）
 */

#include "usb_svc.h"
#include "app_config.h"

#if APP_USB_EN

#define LOG_TAG "usb_svc"

#include "error_code.h"
#include "log_svc.h"
#include "os_svc.h"

#include "bsp_usb.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define USB_SVC_READY_POLL_MS   10u             /**< 就绪等待轮询周期（ms） */
#define USB_SVC_ATTACH_WAIT_MS  500u            /**< 无总线活动的提前结束窗口（ms） */

/* ================================================================
 *  静态变量（单实例）
 * ================================================================ */

static uint8_t s_initialized;

/* ================================================================
 *  生命周期
 * ================================================================ */

/* 初始化：USB 设备上电常驻（断开残留连接后接入，主机随时可枚举） */
int usb_svc_init(void)
{
    int rc;

    if (s_initialized) return ERR_BUSY;

    /* ERR_BUSY：外设此前已初始化（初始化失败后的重试路径），继续后续步骤 */
    rc = bsp_usb_init();
    if (rc != ERR_OK && rc != ERR_BUSY) {
        LOG_E("USB peripheral init failed: %d", rc);
        return ERR_HW;
    }

    bsp_usb_power_on();
    s_initialized = 1u;

    LOG_I("USB device powered");
    return ERR_OK;
}

/* 等待主机完成枚举配置：就绪立即返回；短窗口内无任何总线活动（未接线）
   则提前结束，避免固定长阻塞 */
int usb_svc_wait_ready(uint32_t timeout_ms)
{
    uint32_t waited = 0u;
    uint8_t  host_seen = 0u;
    bsp_usb_state_t st;

    if (!s_initialized) return ERR_NOT_READY;

    while (waited < timeout_ms) {
        if (bsp_usb_get_device_state(&st) == ERR_OK) {
            if (st == BSP_USB_STATE_CONFIGURED) return ERR_OK;
            if (st != BSP_USB_STATE_DISCONNECTED) host_seen = 1u;
        }

        /* 未接线：连接事件迟迟不来，提前结束等待 */
        if (!host_seen && waited >= USB_SVC_ATTACH_WAIT_MS) break;

        os_svc_task_delay(USB_SVC_READY_POLL_MS);
        waited += USB_SVC_READY_POLL_MS;
    }
    return ERR_TIMEOUT;
}

/* 查询：USB 设备协议状态（bsp 语义状态） */
int usb_svc_get_device_state(uint8_t *out_state)
{
    bsp_usb_state_t st;

    if (!out_state) return ERR_PARAM;
    if (bsp_usb_get_device_state(&st) != ERR_OK) return ERR_FAIL;

    *out_state = (uint8_t)st;
    return ERR_OK;
}

#endif /* APP_USB_EN */
