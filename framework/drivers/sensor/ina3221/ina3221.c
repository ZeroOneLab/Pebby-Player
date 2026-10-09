/**
 * @file    ina3221.c
 * @brief   INA3221 电压/电流监测驱动实现
 */

#include "ina3221.h"

#define LOG_TAG "ina3221"

#include "log_svc.h"
#include "os_svc.h"
#include "bsp_i2c.h"
#include "error_code.h"

/* ================================================================
 *  INA3221 寄存器地址（私有）
 * ================================================================ */

#define INA3221_REG_CONFIG          0x00    /**< 配置寄存器（R/W）               */
#define INA3221_REG_SHUNT_CH1       0x01    /**< CH1 分流电压                    */
#define INA3221_REG_BUS_CH1         0x02    /**< CH1 总线电压                    */

/* ================================================================
 *  转换常量 & 时序常量（私有）
 * ================================================================ */

#define INA3221_SHUNT_LSB_UV        40.0f   /**< 分流电压 LSB: 40 μV             */
#define INA3221_BUS_V_MAX_V         32.7f   /**< 总线电压量程上限（V），超量程判无效 */
#define INA3221_SHUNT_FS_MV         163.8f  /**< 分流电压满量程（mV），超量程判无效 */
#define INA3221_I2C_TIMEOUT_MS      100u    /**< I2C 操作超时（ms）              */
#define INA3221_I2C_SPEED_KHZ       400u    /**< I2C 速率（kHz）                 */
#define INA3221_INIT_DELAY_MS       2u      /**< 配置后稳定延时（ms）             */

/* ================================================================
 *  私有辅助 — I2C 访问
 * ================================================================ */

static int ina3221_write_reg(ina3221_ch_t *dev, uint8_t reg, uint16_t val)
{
    uint8_t buf[2];
    buf[0] = (uint8_t)(val >> 8);
    buf[1] = (uint8_t)(val & 0xFF);

    bsp_i2c_set_speed(dev->i2c_ch, INA3221_I2C_SPEED_KHZ);
    return bsp_i2c_write(dev->i2c_ch, dev->addr, reg, buf, 2, INA3221_I2C_TIMEOUT_MS);
}

static int ina3221_read_reg(ina3221_ch_t *dev, uint8_t reg,
                            uint8_t *buf, uint16_t len)
{
    bsp_i2c_set_speed(dev->i2c_ch, INA3221_I2C_SPEED_KHZ);
    return bsp_i2c_read(dev->i2c_ch, dev->addr, reg, buf, len,
                        INA3221_I2C_TIMEOUT_MS);
}

/* ================================================================
 *  传感器操作实现
 * ================================================================ */

static int ina3221_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    ina3221_ch_t *dev = container_of(base, ina3221_ch_t, base);

    /* 软件复位，恢复寄存器默认值 */
    if (ina3221_write_reg(dev, INA3221_REG_CONFIG, INA3221_CONFIG_RST))
        return ERR_IO;
    os_svc_task_delay(INA3221_INIT_DELAY_MS);

    /* 写配置寄存器，启动连续转换。
     * 同芯片多个通道实例写同一配置（幂等）；CH_ALL 使能全部通道，
     * 任何一个实例 init 即可把整颗芯片拉起。 */
    if (ina3221_write_reg(dev, INA3221_REG_CONFIG, dev->config))
        return ERR_IO;
    os_svc_task_delay(INA3221_INIT_DELAY_MS);

    return ERR_OK;
}

static int ina3221_deinit(sensor_dev_base_t *base)
{
    /* 不整芯片掉电：同芯片其他通道实例仍在运行（最小单元各自独立），
     * 若此处写 POWERDOWN 会连带杀掉同芯片的兄弟通道。保持连续转换。 */
    (void)base;
    return ERR_OK;
}

static int ina3221_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    ina3221_ch_t *dev = container_of(base, ina3221_ch_t, base);
    uint8_t  buf[2];
    uint16_t raw;
    int16_t  shunt_signed;
    float    voltage;
    float    current;
    uint8_t  reg_shunt = INA3221_REG_SHUNT_CH1 + ((uint8_t)(dev->phys_ch - 1u)) * 2u;
    uint8_t  reg_bus   = reg_shunt + 1u;

    /* 总线电压：13 位无符号数（bit[15:3]），LSB = 8 mV */
    if (ina3221_read_reg(dev, reg_bus, buf, 2))
        return ERR_IO;
    raw     = ((uint16_t)buf[0] << 8) | buf[1];
    voltage = (float)(raw >> 3) * 0.008f;

    /* 分流电压 → 电流：13 位有符号数（bit[15:3]），LSB = 40 μV。
     * 符号扩展必须"先左移 3 位再算术右移 3 位"；
     * 直接 (int16_t)(raw >> 3) 会把负值（bit15 置位）误判成正数。 */
    if (ina3221_read_reg(dev, reg_shunt, buf, 2))
        return ERR_IO;
    raw          = ((uint16_t)buf[0] << 8) | buf[1];
    shunt_signed = (int16_t)(raw << 3) >> 3;

    if (dev->shunt_mohm > 0.0f) {
        current = (float)shunt_signed * INA3221_SHUNT_LSB_UV / dev->shunt_mohm;
    } else {
        current = 0.0f;
    }

    /* 合法性校验：超量程视为无效读数。器件悬空/未接、I2C 数据被干扰、
     * 转换未完成等异常下，寄存器可能读到 0x8000 之类超量程值（如 32.768V）。
     * 校验失败保留上一次有效缓存并返回错误，由 sensor_svc 按失败计数走
     * 错误/恢复流程，避免脏值进入能量积分与上报。 */
    if (voltage > INA3221_BUS_V_MAX_V ||
        (dev->shunt_mohm > 0.0f &&
         (current >  INA3221_SHUNT_FS_MV * 1000.0f / dev->shunt_mohm ||
          current < -INA3221_SHUNT_FS_MV * 1000.0f / dev->shunt_mohm))) {
        LOG_W("[%s] CH%u out-of-range: %.3fV, %.3fmA (ignored)",
              base->name, dev->phys_ch, voltage, current);
        return ERR_IO;
    }

    dev->voltage = voltage;
    dev->current = current;

    if (base->dbg_log)
        LOG_D("[%s] read CH%u: %.3fV, %.3fmA",
              base->name, dev->phys_ch, dev->voltage, dev->current);
    return ERR_OK;
}

static int ina3221_channel_get(sensor_dev_base_t *base, sensor_dev_channel_t ch, void *val)
{
    ina3221_ch_t *dev = container_of(base, ina3221_ch_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_VOLTAGE:
        *(float *)val = dev->voltage; return ERR_OK;
    case SENSOR_DEV_CHAN_CURRENT:
        *(float *)val = dev->current; return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t ina3221_ops = {
    .init        = ina3221_init,
    .deinit      = ina3221_deinit,
    .read        = ina3221_read,
    .channel_get = ina3221_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* INA3221 单通道实例支持：电压 + 电流 */
static const sensor_chan_desc_t s_ina3221_chan[] = {
    { SENSOR_DEV_CHAN_VOLTAGE, "voltage", "V",  SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_CURRENT, "current", "mA", SENSOR_DEV_VAL_FLOAT },
};

int ina3221_ch_create(ina3221_ch_t *dev, const char *name,
                      uint8_t i2c_ch, uint8_t addr,
                      const ina3221_ch_cfg_t *cfg)
{
    uint8_t phys_ch;

    if (!dev || !name)
        return ERR_PARAM;
    if (!cfg)
        return ERR_PARAM;

    phys_ch = cfg->phys_ch;
    if (phys_ch < 1u || phys_ch > 3u)
        return ERR_PARAM;

    dev->base.name   = name;
    dev->base.ops    = &ina3221_ops;
    dev->base.info   = (sensor_dev_info_t){
        .vendor = "TI",
        .model  = "INA3221",
        .type   = "voltage/current",
        .iface  = "I2C",
    };
    dev->i2c_ch     = i2c_ch;
    dev->addr       = addr;
    dev->phys_ch    = phys_ch;
    dev->config     = cfg->config;
    dev->shunt_mohm = cfg->shunt_mohm;
    dev->voltage    = 0.0f;
    dev->current    = 0.0f;

    dev->base.chan_desc  = s_ina3221_chan;
    dev->base.chan_count = ARRAY_SIZE(s_ina3221_chan);

    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("ina3221 '%s' created, addr=0x%02X ch%u shunt=%.0fmΩ",
          name, addr, phys_ch, cfg->shunt_mohm);
    return ERR_OK;
}
