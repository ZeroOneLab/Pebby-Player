/**
 * @file    eg800ak_gnss.c
 * @brief   EG800AK 模组内置 GNSS 定位传感器驱动实现
 *
 * 设计说明：
 *   - init/deinit 为空实现（生命周期由传感器服务层管理，但不真正开关 GNSS）
 *   - read() 内完成完整事务：唤醒模组 → 打开 GNSS + AGPS → 轮询等待定位
 *     （fix>=2）→ 解析经纬度 → 关闭 GNSS（无论成败，避免常开耗电）
 *   - 复用网络驱动的 AT 通道，全程锁保证通道原子性
 *   - 解析使用逗号分隔参数提取
 *   - 低功耗：read 前幂等拉高 DTR 唤醒模组，不主动拉低，
 *     休眠时机由网络驱动的空闲裁决统一管理
 */

#define LOG_TAG "eg800ak_gnss"

#include "eg800ak_gnss.h"

#include "log_svc.h"
#include "error_code.h"
#include "common.h"
#include "at_driver.h"
#include "board_config.h"
#include "bsp_gpio.h"
#include "bsp_delay.h"
#include "os_svc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ================================================================
 *  参数宏
 * ================================================================ */

#define EG800AK_GNSS_FIX_TIMEOUT_MS  40000u  /**< 等待定位最大时长（ms），冷启动通常 30s+ */
#define EG800AK_GNSS_POLL_MS         3000u   /**< 定位轮询间隔（ms）                     */

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int eg800ak_gnss_init(sensor_dev_base_t *dev)
{
    UNUSED(dev);
    /* GNSS 的打开/关闭全部收敛在 read() 内，此处不做任何事 */
    return ERR_OK;
}

static int eg800ak_gnss_deinit(sensor_dev_base_t *dev)
{
    UNUSED(dev);
    return ERR_OK;
}

/**
 * @brief   读取定位：打开 GNSS+AGPS → 轮询等待定位 → 关闭 GNSS
 *
 * 全部操作集合在本函数内，避免 GNSS 常开耗电：
 *   - 打开失败 / 等待超时 / 解析失败都会走到"关闭 GNSS"，保证不留开
 *   - 最长阻塞 FIX_TIMEOUT_MS（40s），期间占用 AT 会话锁，
 *     会阻塞 sensor_svc 内其他传感器读取（GNSS 2 小时一次，可接受）
 *   - 定位失败保留上次成功值（位置低频，短时间不变）；从未定位则字段为空串
 *
 * AT 响应（mode=2，十进制度）：
 *   +QGPSLOC: <UTC>,<latitude>,<longitude>,<HDOP>,<altitude>,<fix>,<cog>,<speed_km>,<speed_knot>,<date>,<num_sat>
 *   param:     0       1          2           3      4          5     6       7           8            9      10
 *   fix: 1=未定位 2=2D 3=3D；fix>=2 时经纬度才可信。
 */
static int eg800ak_gnss_read(sensor_dev_base_t *dev)
{
    eg800ak_gnss_t *gnss = (eg800ak_gnss_t *)dev;
    uint8_t channel = gnss->uart_ch;
    unsigned int t_start = 0;
    int ret = ERR_TIMEOUT;

    /* 唤醒模组：DTR 拉高 + 稳定时间（幂等，模组可能处于低功耗休眠） */
    bsp_gpio_write(BOARD_EG800AK_SLEEP_GPIO_IDX, 1);
    bsp_delay_ms(20);

    /* 1. 打开 GNSS + AGPS（网络辅助定位，加速收敛） */
    at_cmd_exec(channel, &(at_cmd_config_t){"AT+QAGPS=1", "OK", 3, 20, 200});
    at_cmd_exec(channel, &(at_cmd_config_t){"AT+QGPS=1",  "OK", 3, 20, 200});

    /* 2. 轮询等待定位（未定位时 QGPSLOC 返回 +CME ERROR 或 fix=1，均视为继续等） */
    t_start = os_svc_get_tick_ms();
    while ((os_svc_get_tick_ms() - t_start) < EG800AK_GNSS_FIX_TIMEOUT_MS) {
        uint8_t *raw = NULL;
        uint16_t total = 0;
        char lat_buf[16], lng_buf[16], fix_buf[4];
        char *line, *eol;
        uint16_t line_len;

        if (at_cmd_exec(channel,
                        &(at_cmd_config_t){"AT+QGPSLOC=2", "+QGPSLOC:", 1, 100, 500}) != AT_OK) {
            os_svc_task_delay(EG800AK_GNSS_POLL_MS);
            continue;
        }

        /* 定位本行（缓冲区可能夹带 +QMTRECV: 等 URC，at_resp_param_get 取的是首个冒号） */
        at_recv_get(channel, &raw, &total);
        line = (raw != NULL && total > 0)
                   ? strstr((const char *)raw, "+QGPSLOC:")
                   : NULL;
        if (line == NULL) {
            os_svc_task_delay(EG800AK_GNSS_POLL_MS);
            continue;
        }

        eol = strstr(line, "\r\n");
        line_len = eol ? (uint16_t)(eol - line) : (uint16_t)strlen(line);

        /* latitude=param[1]，longitude=param[2]，fix=param[5]（1=未定位，2/3 才接受） */
        if (at_resp_param_get(line, line_len, 1, lat_buf, sizeof(lat_buf)) <= 0 ||
            at_resp_param_get(line, line_len, 2, lng_buf, sizeof(lng_buf)) <= 0) {
            LOG_W("[%s] lat/lon parse failed: %.*s", dev->name,
                  (int)line_len, line);
            os_svc_task_delay(EG800AK_GNSS_POLL_MS);
            continue;
        }

        if (at_resp_param_get(line, line_len, 5, fix_buf, sizeof(fix_buf)) <= 0 ||
            atoi(fix_buf) < 2) {
            LOG_D("[%s] fix not ready: fix=%s", dev->name, fix_buf);
            os_svc_task_delay(EG800AK_GNSS_POLL_MS);
            continue;
        }

        snprintf(gnss->latitude,  sizeof(gnss->latitude),  "%s", lat_buf);
        snprintf(gnss->longitude, sizeof(gnss->longitude), "%s", lng_buf);
        if (dev->dbg_log) {
            LOG_I("[%s] fix: lat=%s lon=%s fix=%s", dev->name,
                  gnss->latitude, gnss->longitude, fix_buf);
        }
        ret = ERR_OK;
        break;
    }

    /* 3. 关闭 GNSS（无论成败）—— 避免常开耗电 */
    at_cmd_exec(channel, &(at_cmd_config_t){"AT+QGPS=0", "OK", 1, 20, 200});

    if (ret != ERR_OK) {
        LOG_W("[%s] no fix within %ums (keep last position)", dev->name,
              (unsigned int)EG800AK_GNSS_FIX_TIMEOUT_MS);
    }
    return ret;
}

static int eg800ak_gnss_channel_get(sensor_dev_base_t *dev,
                                    sensor_dev_channel_t ch, void *val)
{
    eg800ak_gnss_t *gnss = (eg800ak_gnss_t *)dev;

    switch (ch) {
    case SENSOR_DEV_CHAN_LATITUDE:
        /* 字符串通道：返回常驻字符串指针；未定位成功返回 NOT_READY */
        if (gnss->latitude[0] == '\0')
            return ERR_NOT_READY;
        *(const char **)val = gnss->latitude;
        return ERR_OK;
    case SENSOR_DEV_CHAN_LONGITUDE:
        if (gnss->longitude[0] == '\0')
            return ERR_NOT_READY;
        *(const char **)val = gnss->longitude;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const sensor_dev_ops_t s_eg800ak_gnss_ops = {
    .init        = eg800ak_gnss_init,
    .deinit      = eg800ak_gnss_deinit,
    .read        = eg800ak_gnss_read,
    .channel_get = eg800ak_gnss_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* GNSS 定位支持通道：纬度 / 经度（字符串） */
static const sensor_chan_desc_t s_eg800ak_gnss_chan[] = {
    { SENSOR_DEV_CHAN_LATITUDE,  "lat", "", SENSOR_DEV_VAL_STRING },
    { SENSOR_DEV_CHAN_LONGITUDE, "lon", "", SENSOR_DEV_VAL_STRING },
};

int eg800ak_gnss_create(eg800ak_gnss_t *dev, const char *name, uint8_t uart_ch)
{
    if (!dev || !name) {
        return ERR_PARAM;
    }

    memset(dev, 0, sizeof(*dev));

    /* 基类 */
    dev->base.name = name;
    dev->base.ops  = &s_eg800ak_gnss_ops;
    dev->base.info.vendor = "Quectel";
    dev->base.info.model  = "EG800AK-GNSS";
    dev->base.info.type   = "gnss";
    dev->base.info.iface  = "UART";

    /* 复用 LTE 的 AT 通道，不注册新通道 */
    dev->uart_ch = uart_ch;

    dev->base.chan_desc  = s_eg800ak_gnss_chan;
    dev->base.chan_count = ARRAY_SIZE(s_eg800ak_gnss_chan);

    /* 注册到传感器设备表 */
    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("[%s] registry add failed: %d", name, ret);
        return ret;
    }

    LOG_I("[%s] created, uart_ch=%u (shared with LTE)", name, uart_ch);
    return ERR_OK;
}
