/**
 * @file    app_shell_net_cmd.c
 * @brief   网络 Shell 命令 —— WiFi 凭据查看/设置（保存后重启生效）
 */

#include "shell.h"

#include <string.h>

#include "app_config.h"
#include "error_code.h"

#if APP_NET_EN

#include "app_settings_net.h"

/* wifi —— 查看/设置 WiFi 凭据 */
static int cmd_wifi(int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "show") == 0) {
        shellPrint(shellGetCurrent(), "wifi: ssid=\"%s\", pwd=\"%s\"\r\n",
                   app_settings_net_ssid(), app_settings_net_pwd());
        return 0;
    }

    if (argc == 4 && strcmp(argv[1], "set") == 0) {
        int ret = app_settings_net_set_wifi(argv[2], argv[3]);
        shellPrint(shellGetCurrent(), "wifi: %s (err %d), reboot to apply\r\n",
                   (ret == ERR_OK) ? "saved" : "failed", ret);
        return (ret == ERR_OK) ? 0 : -1;
    }

    shellWriteString(shellGetCurrent(), "usage: wifi <set <ssid> <pwd> | show>\r\n");
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 wifi, cmd_wifi, wifi: set <ssid> <pwd> | show);

#endif /* APP_NET_EN */
