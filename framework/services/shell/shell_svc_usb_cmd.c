/**
 * @file    shell_svc_usb_cmd.c
 * @brief   USB 域 Shell 命令（按功能宏裁剪）
 *
 * 命令：usb status（设备 + 各功能状态）；usb start / usb stop（MSC 自动接管，仅 MSC 启用时）
 */

#include "shell.h"

#include <string.h>

#include "app_config.h"
#include "error_code.h"

#if APP_USB_EN

#include "usb_svc.h"

#if APP_USB_MSC_EN
#include "usb_msc_svc.h"
#endif

#if APP_USB_VCP_EN
#include "usb_cdc_if.h"
#endif

/* usb —— 状态查询 / MSC 自动接管控制 */
static int cmd_usb(int argc, char *argv[])
{
    static const char *const state_str[] = {
        "unconnected", "attached", "powered", "suspended",
        "addressed", "configured"
    };
    uint8_t st = 0u;

    if (argc < 2) {
#if APP_USB_MSC_EN
        shellWriteString(shellGetCurrent(), "usage: usb <start|stop|status>\r\n");
#else
        shellWriteString(shellGetCurrent(), "usage: usb status\r\n");
#endif
        return -1;
    }

#if APP_USB_MSC_EN
    if (strcmp(argv[1], "start") == 0) {
        int ret = usb_msc_svc_start();
        shellPrint(shellGetCurrent(), "usb: msc auto %s (err %d)\r\n",
                   (ret == ERR_OK) ? "on" : "failed", ret);
        return (ret == ERR_OK) ? 0 : -1;
    }

    if (strcmp(argv[1], "stop") == 0) {
        int ret = usb_msc_svc_stop();
        shellPrint(shellGetCurrent(), "usb: msc auto %s (err %d)\r\n",
                   (ret == ERR_OK) ? "off" : "failed", ret);
        return (ret == ERR_OK) ? 0 : -1;
    }
#endif

    if (strcmp(argv[1], "status") == 0) {
        (void)usb_svc_get_device_state(&st);
        shellPrint(shellGetCurrent(), "usb: device %s",
                   (st <= 5u) ? state_str[st] : "unknown");

#if APP_USB_MSC_EN
        {
            uint8_t enabled = 0u, active = 0u;
            (void)usb_msc_svc_get_enabled(&enabled);
            (void)usb_msc_svc_get_active(&active);
            shellPrint(shellGetCurrent(), ", msc auto %s/%s",
                       enabled ? "on" : "off",
                       active ? "active" : "inactive");
        }
#endif

#if APP_USB_VCP_EN
        shellPrint(shellGetCurrent(), ", cdc %s",
                   usb_cdc_if_is_ready() ? "ready" : "notready");
#endif

        shellWriteString(shellGetCurrent(), "\r\n");
        return 0;
    }

    shellWriteString(shellGetCurrent(), "usage: usb <start|stop|status>\r\n");
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 usb, cmd_usb, usb: msc start|stop / status);

#endif /* APP_USB_EN */
