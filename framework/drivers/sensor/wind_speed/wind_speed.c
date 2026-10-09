/**
 * @file    wind_speed.c
 * @brief   RS-485 MODBUS-RTU 风速传感器驱动实现
 *
 * 设计说明：
 *   - 实现 sensor_dev_base_t 虚表，通过 modbus 服务层读取 MODBUS 寄存器；
 *   - 驱动不持有总线句柄，不关心 RS-485 总线管理 —— 由 modbus 服务层负责。
 */

#define LOG_TAG "wind_speed"
#include "log_svc.h"

#include "wind_speed.h"

#include "common.h"
#include "error_code.h"
#include "modbus_svc.h"

#include <string.h>

/* ================================================================
 *  寄存器地址（按传感器型号调整）
 * ================================================================ */

#define WIND_SPEED_REG_ADDR      0x0000u   /**< 风速寄存器起始地址              */
#define WIND_DIRECTION_REG_ADDR  0x0001u   /**< 风向寄存器地址                  */
#define WIND_FORCE_REG_ADDR      0x0002u   /**< 风力等级寄存器地址              */
#define WIND_SPEED_SCALE         0.1f      /**< 风速寄存器值 → m/s 的换算系数  */
#define WIND_SPEED_REG_COUNT     3u        /**< 一次读取的寄存器数量（风速+风向+风力）*/

/* ================================================================
 *  虚表实现
 * ================================================================ */

static int wind_speed_deinit(sensor_dev_base_t *dev)
{
    UNUSED(dev);
    return ERR_OK;
}

/**
 * @brief   触发 MODBUS 读取并解析传感器数据
 *
 * 通过 modbus_svc 读取输入寄存器，按比例换算为物理量并缓存。
 * 风力等级由传感器内部换算（Beaufort scale），无需应用层处理。
 */
static int wind_speed_read(sensor_dev_base_t *dev)
{
    wind_speed_t *ws = (wind_speed_t *)dev;

    uint16_t regs[WIND_SPEED_REG_COUNT];
    int ret = modbus_svc_read_input_registers(ws->slave_id,
                                               WIND_SPEED_REG_ADDR,
                                               WIND_SPEED_REG_COUNT,
                                               regs);
    if (ret != ERR_OK) 
        return ret;

    /* 风速：寄存器值 × 0.1 → m/s */
    ws->wind_speed = (float)regs[0] * WIND_SPEED_SCALE;

    /* 风向：寄存器值直接为度 */
    ws->wind_dir = (float)regs[1];

    /* 风力等级：传感器内部 Beaufort 换算（0-12），寄存器值直接使用 */
    ws->wind_force = (float)regs[2];

    if (dev->dbg_log)
        LOG_D("[%s] read ok: speed=%.1f m/s, dir=%.0f deg, force=%.0f",
              dev->name, ws->wind_speed, ws->wind_dir, ws->wind_force);

    return ERR_OK;
}

/* 初始化即探测：读一次寄存器确认从机在线，无应答则 init 失败（交服务层退避重试） */
static int wind_speed_init(sensor_dev_base_t *dev)
{
    wind_speed_t *ws = (wind_speed_t *)dev;
    UNUSED(ws);

    int ret = wind_speed_read(dev);
    if (ret != ERR_OK)
        return ret;

    LOG_D("[%s] init, slave_id=0x%02X", dev->name, ws->slave_id);
    return ERR_OK;
}

static int wind_speed_channel_get(sensor_dev_base_t *dev,
                                   sensor_dev_channel_t ch, void *val)
{
    wind_speed_t *ws = (wind_speed_t *)dev;

    switch (ch) {
    case SENSOR_DEV_CHAN_WIND_SPEED:
        *(float *)val = ws->wind_speed;
        return ERR_OK;
    case SENSOR_DEV_CHAN_WIND_DIRECTION:
        *(float *)val = ws->wind_dir;
        return ERR_OK;
    case SENSOR_DEV_CHAN_WIND_FORCE:
        *(float *)val = ws->wind_force;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

/* ================================================================
 *  虚表
 * ================================================================ */

static const sensor_dev_ops_t s_wind_speed_ops = {
    .init        = wind_speed_init,
    .deinit      = wind_speed_deinit,
    .read        = wind_speed_read,
    .channel_get = wind_speed_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 风速传感器支持通道：风速 / 风向 / 风力等级 */
static const sensor_chan_desc_t s_wind_speed_chan[] = {
    { SENSOR_DEV_CHAN_WIND_SPEED,     "wind_speed", "m/s", SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_WIND_DIRECTION, "wind_dir",   "°",   SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_WIND_FORCE,     "wind_force", "",    SENSOR_DEV_VAL_FLOAT },
};

int wind_speed_create(wind_speed_t *dev, const char *name, uint8_t slave_id)
{
    if (!dev || !name || slave_id == 0 || slave_id > 247) {
        return ERR_PARAM;
    }

    memset(dev, 0, sizeof(*dev));

    /* 基类 */
    dev->base.name = name;
    dev->base.ops  = &s_wind_speed_ops;
    dev->base.info.vendor = "Generic";
    dev->base.info.model  = "RS485-WindSpeed";
    dev->base.info.type   = "wind";
    dev->base.info.iface  = "UART";

    /* MODBUS 从机地址 */
    dev->slave_id = slave_id;

    dev->base.chan_desc  = s_wind_speed_chan;
    dev->base.chan_count = ARRAY_SIZE(s_wind_speed_chan);

    /* 注册到传感器设备表 */
    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("[%s] registry add failed: %d", name, ret);
        return ret;
    }

    LOG_I("[%s] created, slave_id=0x%02X, iface=RS485/MODBUS", name, slave_id);
    return ERR_OK;
}
