/**
 * @file    shell_svc_drv_cmd.c
 * @brief   设备自省 Shell 命令（按功能宏自动裁剪）
 *
 * 基于各设备注册表提供查询与操作命令：
 *   dout_set / dout_list / rgb_led_list / rgb_led_color / rgb_led_br
 *   ir_list / din_get / din_list / sensor_list / sensor_get / net_list
 */

#include "shell.h"

#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "error_code.h"

#if APP_DOUT_EN

#include "dout_dev.h"

/* ================================================================
 *  dout_set —— 控制数字量输出（GPIO 0|1 / PWM 0~1000）
 * ================================================================ */

static int cmd_dout_set(int argc, char *argv[])
{
    if (argc < 3) {
        shellWriteString(shellGetCurrent(), "usage: dout_set <name> <0|1|0-1000>\r\n");
        return -1;
    }

    dout_dev_t *dev = dout_dev_registry_find(argv[1]);
    if (!dev) {
        shellPrint(shellGetCurrent(), "dout_set: '%s' not found\r\n", argv[1]);
        return -1;
    }

    /* 解析数字参数（0~1000） */
    int val = 0;
    char *p = argv[2];
    while (*p) {
        if (*p < '0' || *p > '9') {
            shellWriteString(shellGetCurrent(), "dout_set: invalid number\r\n");
            return -1;
        }
        val = val * 10 + (*p - '0');
        p++;
    }

    /* 按设备类型解释参数：PWM=千分比 0~1000，GPIO=开关 0|1 */
    int ret;
    if (dev->type == DOUT_TYPE_PWM) {
        if (val > 1000) {
            shellWriteString(shellGetCurrent(), "dout_set: PWM range 0~1000\r\n");
            return -1;
        }
        ret = dout_dev_set_duty(dev, (uint16_t)val);
    } else {
        if (val > 1) {
            shellWriteString(shellGetCurrent(), "dout_set: GPIO range 0|1\r\n");
            return -1;
        }
        ret = val ? dout_dev_on(dev) : dout_dev_off(dev);
    }

    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "dout_set: '%s' set failed (err %d)\r\n", argv[1], ret);
        return -1;
    }

    shellPrint(shellGetCurrent(), "%s -> %d\r\n", argv[1], val);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 dout_set, cmd_dout_set, set DO: <name> <val>);

/* ================================================================
 *  dout_list —— 列出所有已注册 DO 设备
 * ================================================================ */

static int cmd_dout_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = dout_dev_registry_get_count();
    shellPrint(shellGetCurrent(), "DO devices: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        dout_dev_t *dev = dout_dev_registry_get_by_index(i);
        if (!dev) continue;

        /* PWM 型 state=占空比千分比，GPIO 型 state=0/1 */
        char state_buf[8];
        const char *state_str;
        if (dev->type == DOUT_TYPE_PWM) {
            snprintf(state_buf, sizeof(state_buf), "%u", dev->state);
            state_str = state_buf;
        } else {
            state_str = dev->state ? "ON" : "OFF";
        }

        shellPrint(shellGetCurrent(),
                   "  [%u] %-14s  %-4s  %-6s  active: %s\r\n",
                   i,
                   dev->name ? dev->name : "?",
                   (dev->type == DOUT_TYPE_PWM) ? "PWM" : "GPIO",
                   state_str,
                   dev->on_level ? "HIGH" : "LOW");
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 dout_list, cmd_dout_list, list DO devices);

#endif /* APP_DOUT_EN */

#if APP_RGB_LED_EN

#include "rgb_led_dev.h"

/* ================================================================
 *  rgb_led_list —— 列出已注册 RGB 彩灯设备
 * ================================================================ */

static int cmd_rgb_led_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = rgb_led_registry_get_count();
    shellPrint(shellGetCurrent(), "RGB LED devices: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        rgb_led_t *led = rgb_led_registry_get_by_index(i);
        if (!led) continue;

        shellPrint(shellGetCurrent(),
                   "  [%u] %-14s  leds: %u\r\n",
                   i, led->name ? led->name : "?", led->led_num);
    }
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 rgb_led_list, cmd_rgb_led_list, list RGB LED devices);

/* ================================================================
 *  rgb_led_color —— 设置某颗灯颜色（0xRRGGBB）
 * ================================================================ */

static int cmd_rgb_led_color(int argc, char *argv[])
{
    if (argc < 4) {
        shellWriteString(shellGetCurrent(), "usage: rgb_led_color <name> <index> <rrggbb>\r\n");
        return -1;
    }

    rgb_led_t *led = rgb_led_registry_find(argv[1]);
    if (!led) {
        shellPrint(shellGetCurrent(), "rgb_led: '%s' not found\r\n", argv[1]);
        return -1;
    }

    /* 解析灯珠索引（十进制） */
    int idx = 0;
    char *p = argv[2];
    while (*p) {
        if (*p < '0' || *p > '9') {
            shellWriteString(shellGetCurrent(), "rgb_led: invalid index\r\n");
            return -1;
        }
        idx = idx * 10 + (*p - '0');
        p++;
    }
    if (idx >= led->led_num) {
        shellPrint(shellGetCurrent(), "rgb_led: index out of range (0~%u)\r\n",
                   led->led_num - 1);
        return -1;
    }

    /* 解析颜色（十进制或 0x 十六进制） */
    p = argv[3];
    int base = 10;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        base = 16;
        p += 2;
    }

    uint32_t rgb = 0;
    while (*p) {
        int digit = -1;
        if (*p >= '0' && *p <= '9')       digit = *p - '0';
        else if (*p >= 'a' && *p <= 'f')  digit = *p - 'a' + 10;
        else if (*p >= 'A' && *p <= 'F')  digit = *p - 'A' + 10;
        else {
            shellWriteString(shellGetCurrent(), "rgb_led: invalid color\r\n");
            return -1;
        }
        rgb = rgb * base + (uint32_t)digit;
        p++;
    }
    if (rgb > 0xFFFFFFu) {
        shellWriteString(shellGetCurrent(), "rgb_led: color range 0x000000~0xFFFFFF\r\n");
        return -1;
    }

    int ret = rgb_led_set_pixel(led, (uint16_t)idx, rgb);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "rgb_led: set color failed (err %d)\r\n", ret);
        return -1;
    }
    rgb_led_update(led);   /* 立即生效 */

    shellPrint(shellGetCurrent(), "%s[%d] -> 0x%06lX\r\n",
               argv[1], idx, (unsigned long)rgb);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 rgb_led_color, cmd_rgb_led_color, set LED color: <name> <idx> <rrggbb>);

/* ================================================================
 *  rgb_led_br —— 设置某颗灯亮度（千分比 0~1000）
 * ================================================================ */

static int cmd_rgb_led_br(int argc, char *argv[])
{
    if (argc < 4) {
        shellWriteString(shellGetCurrent(), "usage: rgb_led_br <name> <index> <per_mille>\r\n");
        return -1;
    }

    rgb_led_t *led = rgb_led_registry_find(argv[1]);
    if (!led) {
        shellPrint(shellGetCurrent(), "rgb_led: '%s' not found\r\n", argv[1]);
        return -1;
    }

    /* 解析灯珠索引（十进制） */
    int idx = 0;
    char *p = argv[2];
    while (*p) {
        if (*p < '0' || *p > '9') {
            shellWriteString(shellGetCurrent(), "rgb_led: invalid index\r\n");
            return -1;
        }
        idx = idx * 10 + (*p - '0');
        p++;
    }
    if (idx >= led->led_num) {
        shellPrint(shellGetCurrent(), "rgb_led: index out of range (0~%u)\r\n",
                   led->led_num - 1);
        return -1;
    }

    /* 解析亮度（十进制 0~1000） */
    int br = 0;
    p = argv[3];
    while (*p) {
        if (*p < '0' || *p > '9') {
            shellWriteString(shellGetCurrent(), "rgb_led: invalid brightness\r\n");
            return -1;
        }
        br = br * 10 + (*p - '0');
        p++;
    }
    if (br > 1000) {
        shellWriteString(shellGetCurrent(), "rgb_led: brightness range 0~1000\r\n");
        return -1;
    }

    int ret = rgb_led_set_brightness(led, (uint16_t)idx, (uint16_t)br);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "rgb_led: set brightness failed (err %d)\r\n", ret);
        return -1;
    }
    rgb_led_update(led);   /* 立即生效 */

    shellPrint(shellGetCurrent(), "%s[%d] brightness -> %d\r\n", argv[1], idx, br);
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 rgb_led_br, cmd_rgb_led_br, set LED brightness: <name> <idx> <per_mille>);

#endif /* APP_RGB_LED_EN */

#if APP_IR_EN

#include "ir_remote.h"

/* ================================================================
 *  ir_list —— 列出红外遥控接收设备（帧统计 + 最近帧）
 * ================================================================ */

static int cmd_ir_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = ir_remote_registry_get_count();
    shellPrint(shellGetCurrent(), "IR devices: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        ir_remote_dev_t *dev = ir_remote_registry_get_by_index(i);
        if (!dev) continue;

        shellPrint(shellGetCurrent(),
                   "  [%u] %-10s  frames: %lu  errors: %lu\r\n",
                   i, dev->name ? dev->name : "?",
                   (unsigned long)dev->dec.frames, (unsigned long)dev->dec.errors);

        if (dev->dec.frames > 0u) {
            shellPrint(shellGetCurrent(),
                       "       last: addr=0x%02X cmd=0x%02X %s\r\n",
                       dev->last.addr, dev->last.cmd,
                       dev->last.repeat ? "REPEAT" : "PRESS");
        }
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 ir_list, cmd_ir_list, list IR remote devices);

#endif /* APP_IR_EN */

#if APP_DIN_EN

#include "din_dev.h"

/* ================================================================
 *  din_get —— 读取指定 DI 设备当前状态
 * ================================================================ */

static int cmd_din_get(int argc, char *argv[])
{
    if (argc < 2) {
        shellWriteString(shellGetCurrent(), "usage: din_get <name>\r\n");
        return -1;
    }

    din_dev_t *dev = din_dev_registry_find(argv[1]);
    if (!dev) {
        shellPrint(shellGetCurrent(), "din_get: '%s' not found\r\n", argv[1]);
        return -1;
    }

    /* 先采样一次再读取逻辑状态 */
    if (din_dev_read(dev) != ERR_OK) {
        shellPrint(shellGetCurrent(), "din_get: read '%s' failed\r\n", argv[1]);
        return -1;
    }

    int state = din_dev_get_state(dev);
    shellPrint(shellGetCurrent(), "%s -> %s\r\n", argv[1], state ? "CLOSED" : "OPEN");
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 din_get, cmd_din_get, read DI: <name>);

/* ================================================================
 *  din_list —— 列出所有已注册 DI 设备
 * ================================================================ */

static int cmd_din_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = din_dev_registry_get_count();
    shellPrint(shellGetCurrent(), "DI devices: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        din_dev_t *dev = din_dev_registry_get_by_index(i);
        if (!dev) continue;

        int state = din_dev_get_state(dev);
        shellPrint(shellGetCurrent(),
                   "  [%u] %-16s  state: %-6s  active: %s\r\n",
                   i,
                   dev->name ? dev->name : "?",
                   state ? "CLOSED" : "OPEN",
                   dev->closed_level ? "HIGH" : "LOW");
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 din_list, cmd_din_list, list DI devices);

#endif /* APP_DIN_EN */

#if APP_SENSOR_EN

#include "sensor_dev.h"
#include "sensor_svc.h"

/* 传感器状态码 → 名称映射 */
static const char *const s_status_str[] = { "UNINIT", "READY", "ERROR" };

/* ================================================================
 *  sensor_list —— 列出已注册传感器（含接口/状态/通道名）
 * ================================================================ */

static int cmd_sensor_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = sensor_dev_registry_get_count();
    shellPrint(shellGetCurrent(), "sensors: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        sensor_dev_base_t *dev = sensor_dev_registry_get_by_index(i);
        if (!dev) continue;

        const sensor_dev_info_t *info = sensor_dev_get_info(dev);
        const char *model = (info && info->model) ? info->model : "?";
        const char *iface = (info && info->iface) ? info->iface : "?";

        sensor_dev_status_t st;
        const char *st_str = "?";
        if (sensor_svc_get_status(dev, &st) == ERR_OK &&
            st <= SENSOR_DEV_STAT_ERROR) {
            st_str = s_status_str[st];
        }

        /* 拼接该传感器全部通道名（驱动 chan_desc 自声明） */
        char chan_buf[48] = "";
        uint8_t n = 0;
        for (uint8_t k = 0; k < dev->chan_count && n < sizeof(chan_buf); k++) {
            if (dev->chan_desc[k].name) {
                n += (uint8_t)snprintf(chan_buf + n, sizeof(chan_buf) - n,
                                       "%s%s", k ? ", " : "", dev->chan_desc[k].name);
                if (n >= sizeof(chan_buf)) break;
            }
        }

        shellPrint(shellGetCurrent(),
                   "  [%u] %-15s  %-15s  %-5s  %-6s  %s\r\n",
                   i,
                   dev->name ? dev->name : "?",
                   model,
                   iface,
                   st_str,
                   chan_buf);
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 sensor_list, cmd_sensor_list, list sensors);

#endif /* APP_SENSOR_EN */

/* 数据读取依赖传感器统一服务（sensor_svc），随服务使能 */
#if APP_SENSOR_SERVICE_EN

#include "sensor_dev.h"
#include "sensor_svc.h"

/* ================================================================
 *  sensor_get —— 读取传感器数据（无通道参数时输出该传感器全部通道）
 *  通道表由驱动 create 时自声明（chan_desc），本命令不维护通道知识
 * ================================================================ */

static int cmd_sensor_get(int argc, char *argv[])
{
    if (argc < 2) {
        shellWriteString(shellGetCurrent(), "usage: sensor_get <name> [channel]\r\n");
        return -1;
    }

    sensor_dev_base_t *dev = sensor_dev_registry_find(argv[1]);
    if (!dev) {
        shellPrint(shellGetCurrent(), "sensor_get: '%s' not found\r\n", argv[1]);
        return -1;
    }

    /* 无通道参数：遍历驱动声明的通道表，输出全部数据 */
    if (argc < 3) {
        if (!dev->chan_desc || dev->chan_count == 0) {
            shellWriteString(shellGetCurrent(), "sensor_get: no channel desc\r\n");
            return -1;
        }
        for (uint8_t i = 0; i < dev->chan_count; i++) {
            const sensor_chan_desc_t *c = &dev->chan_desc[i];
            if (c->type == SENSOR_DEV_VAL_FLOAT) {
                float v = 0.0f;
                if (sensor_svc_get_channel(dev, c->ch, &v) == ERR_OK)
                    shellPrint(shellGetCurrent(), "  %s.%-12s = %.3f %s\r\n",
                               dev->name, c->name, (double)v, c->unit ? c->unit : "");
                else
                    shellPrint(shellGetCurrent(), "  %s.%-12s = <err>\r\n", dev->name, c->name);
            } else {
                const char *s = NULL;
                if (sensor_svc_get_channel(dev, c->ch, &s) == ERR_OK)
                    shellPrint(shellGetCurrent(), "  %s.%-12s = %s\r\n",
                               dev->name, c->name, s ? s : "?");
                else
                    shellPrint(shellGetCurrent(), "  %s.%-12s = <err>\r\n", dev->name, c->name);
            }
        }
        return 0;
    }

    /* 带通道参数：在驱动声明的通道表里按名查找 */
    const sensor_chan_desc_t *c = NULL;
    for (uint8_t i = 0; i < dev->chan_count; i++) {
        if (dev->chan_desc[i].name && strcmp(argv[2], dev->chan_desc[i].name) == 0) {
            c = &dev->chan_desc[i];
            break;
        }
    }
    if (!c) {
        shellPrint(shellGetCurrent(), "sensor_get: unknown channel '%s'\r\n", argv[2]);
        return -1;
    }

    if (c->type == SENSOR_DEV_VAL_FLOAT) {
        float v = 0.0f;
        int ret = sensor_svc_get_channel(dev, c->ch, &v);
        if (ret != ERR_OK) {
            shellPrint(shellGetCurrent(), "sensor_get: %s.%s err %d\r\n",
                       dev->name, c->name, ret);
            return -1;
        }
        shellPrint(shellGetCurrent(), "%s.%-12s = %.3f %s\r\n",
                   dev->name, c->name, (double)v, c->unit ? c->unit : "");
        return 0;
    }

    const char *s = NULL;
    int ret = sensor_svc_get_channel(dev, c->ch, &s);
    if (ret != ERR_OK) {
        shellPrint(shellGetCurrent(), "sensor_get: %s.%s err %d\r\n",
                   dev->name, c->name, ret);
        return -1;
    }
    shellPrint(shellGetCurrent(), "%s.%-12s = %s\r\n", dev->name, c->name, s ? s : "?");
    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 sensor_get, cmd_sensor_get, get sensor data);

#endif /* APP_SENSOR_SERVICE_EN */

#if APP_NET_EN

#include "net_dev.h"

/* ================================================================
 *  net_list —— 列出所有已注册网络设备
 * ================================================================ */

static int cmd_net_list(int argc, char *argv[])
{
    (void)argc;
    (void)argv;

    uint8_t cnt = net_dev_registry_get_count();
    shellPrint(shellGetCurrent(), "net devices: %u registered\r\n", cnt);

    if (cnt == 0) {
        shellWriteString(shellGetCurrent(), "  (none)\r\n");
        return 0;
    }

    for (uint8_t i = 0; i < cnt; i++) {
        net_dev_base_t *dev = net_dev_registry_get_by_index(i);
        if (!dev) continue;

        shellPrint(shellGetCurrent(),
                   "  [%u] %-10s  %-10s  %-8s  mqtt:%c\r\n",
                   i,
                   dev->name ? dev->name : "?",
                   dev->info.model ? dev->info.model : "?",
                   dev->info.type  ? dev->info.type  : "?",
                   dev->mqtt_ops ? 'Y' : 'N');
    }

    return 0;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 net_list, cmd_net_list, list net devices);

#endif /* APP_NET_EN */
