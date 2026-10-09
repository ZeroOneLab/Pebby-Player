/**
 * @file    app_shell_mqtt_cmd.c
 * @brief   云接入 Shell 命令 —— MQTT 连接身份查看与设置（保存后重启生效）
 */

#include "shell.h"

#include <string.h>

#include "app_config.h"
#include "error_code.h"

#if APP_MQTT_EN

#include "app_settings_mqtt.h"
#include "bsp_system.h"


/* mqtt —— 查看/设置云接入连接身份（保存后重启生效） */
static int cmd_mqtt(int argc, char *argv[])
{
    if (argc == 2 && strcmp(argv[1], "show") == 0) {
        shellPrint(shellGetCurrent(),
                   "mqtt: client=\"%s\", username=\"%s\", secret=\"%s\"\r\n",
                   app_settings_mqtt_client(), app_settings_mqtt_username(),
                   app_settings_mqtt_secret());
        return 0;
    }

    if (argc == 2 && strcmp(argv[1], "uid") == 0) {
        const char *uid = bsp_system_get_chip_id();   /* 24 位 hex 字符串 */

        /* 建议设备名取芯片 UID 末尾若干位（仅建议，名称以平台登记为准） */
        shellPrint(shellGetCurrent(), "chip uid: %s\r\n", uid);
        return 0;
    }

    if (argc == 5 && strcmp(argv[1], "set") == 0) {
        int ret = app_settings_mqtt_set(argv[2], argv[3], argv[4]);
        shellPrint(shellGetCurrent(), "mqtt: %s (err %d), reboot to apply\r\n",
                   (ret == ERR_OK) ? "saved" : "failed", ret);
        return (ret == ERR_OK) ? 0 : -1;
    }

    shellWriteString(shellGetCurrent(),
                     "usage: mqtt <set <client> <username> <secret> | show | uid>\r\n");
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 mqtt, cmd_mqtt, mqtt: set <client> <username> <secret> | show | uid);

#endif /* APP_MQTT_EN */
