/**
 * @file    mpu6500.c
 * @brief   MPU6500 六轴惯性测量单元驱动实现
 */

#include "mpu6500.h"

#define LOG_TAG "mpu6500"

#include "log_svc.h"
#include "os_svc.h"
#include "bsp_i2c.h"
#include "error_code.h"

/* ================================================================
 *  MPU6500 寄存器地址（私有）
 * ================================================================ */

#define MPU6500_REG_SMPLRT_DIV     0x19    /**< 采样率分频器                 */
#define MPU6500_REG_CONFIG         0x1A    /**< DLPF 配置                    */
#define MPU6500_REG_GYRO_CONFIG    0x1B    /**< 陀螺仪量程配置               */
#define MPU6500_REG_ACCEL_CONFIG   0x1C    /**< 加速度计量程配置             */
#define MPU6500_REG_ACCEL_XOUT_H   0x3B    /**< 加速度 X 高字节（14 字节起始）*/
#define MPU6500_REG_PWR_MGMT_1     0x6B    /**< 电源管理 1                   */
#define MPU6500_REG_WHO_AM_I       0x75    /**< 芯片 ID（MPU6500 = 0x70）    */

/* 电源管理寄存器位定义 */
#define MPU6500_PWR1_DEVICE_RESET  0x80    /**< bit7  设备复位               */
#define MPU6500_PWR1_SLEEP         0x40    /**< bit6  睡眠模式               */
#define MPU6500_PWR1_CLKSEL_AUTO   0x01    /**< bit[2:0] 自动选择时钟源       */

/* ================================================================
 *  可调参数
 * ================================================================ */

#define MPU6500_I2C_TIMEOUT_MS     100u     /**< I2C 操作超时（ms）           */
#define MPU6500_I2C_SPEED_KHZ      400u     /**< I2C 速率（kHz）             */
#define MPU6500_INIT_DELAY_MS      10u      /**< 唤醒后稳定延时（ms）          */

/* ================================================================
 *  加速度灵敏度表（LSB/g），按 accel_fs 索引
 * ================================================================ */

static const float s_accel_sens_table[] = {
    16384.0f,   /**< ±2g  */
    8192.0f,    /**< ±4g  */
    4096.0f,    /**< ±8g  */
    2048.0f,    /**< ±16g */
};

/* ================================================================
 *  陀螺仪灵敏度表（LSB/°/s），按 gyro_fs 索引
 * ================================================================ */

static const float s_gyro_sens_table[] = {
    131.0f,     /**< ±250°/s  */
    65.5f,      /**< ±500°/s  */
    32.8f,      /**< ±1000°/s */
    16.4f,      /**< ±2000°/s */
};

/* ================================================================
 *  私有辅助 — I2C 访问
 * ================================================================ */

/* 写单字节寄存器 */
static int mpu6500_write_reg(mpu6500_t *dev, uint8_t reg, uint8_t val)
{
    bsp_i2c_set_speed(dev->i2c_ch, MPU6500_I2C_SPEED_KHZ);
    return bsp_i2c_write(dev->i2c_ch, dev->addr, reg, &val, 1,
                         MPU6500_I2C_TIMEOUT_MS);
}

/* 连续读多字节寄存器 */
static int mpu6500_read_regs(mpu6500_t *dev, uint8_t reg,
                              uint8_t *buf, uint16_t len)
{
    bsp_i2c_set_speed(dev->i2c_ch, MPU6500_I2C_SPEED_KHZ);
    return bsp_i2c_read(dev->i2c_ch, dev->addr, reg, buf, len,
                        MPU6500_I2C_TIMEOUT_MS);
}

/* ================================================================
 *  传感器操作实现
 * ================================================================ */

/* 初始化 MPU6500：唤醒 → 配置 DLPF → 量程 → 采样率 */
static int mpu6500_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    mpu6500_t *dev = container_of(base, mpu6500_t, base);
    uint8_t    who_am_i;

    /* 读取 WHO_AM_I 校验芯片 */
    if (mpu6500_read_regs(dev, MPU6500_REG_WHO_AM_I, &who_am_i, 1))
        return ERR_IO;

    if (who_am_i != 0x70) {
        LOG_W("mpu6500 '%s' WHO_AM_I mismatch: 0x%02X (expected 0x70)",
              base->name, who_am_i);
        return ERR_NODEV;
    }

    /* 唤醒设备：清除 SLEEP 位，选择自动时钟源 */
    if (mpu6500_write_reg(dev, MPU6500_REG_PWR_MGMT_1,
                          MPU6500_PWR1_CLKSEL_AUTO))
        return ERR_IO;
    os_svc_task_delay(MPU6500_INIT_DELAY_MS);

    /* 配置 DLPF */
    if (mpu6500_write_reg(dev, MPU6500_REG_CONFIG, dev->dlpf_cfg))
        return ERR_IO;

    /* 配置陀螺仪量程 */
    if (mpu6500_write_reg(dev, MPU6500_REG_GYRO_CONFIG,
                          (uint8_t)(dev->gyro_fs << 3)))
        return ERR_IO;

    /* 配置加速度计量程 */
    if (mpu6500_write_reg(dev, MPU6500_REG_ACCEL_CONFIG,
                          (uint8_t)(dev->accel_fs << 3)))
        return ERR_IO;

    /* 配置采样率 */
    if (mpu6500_write_reg(dev, MPU6500_REG_SMPLRT_DIV, dev->smplrt_div))
        return ERR_IO;

    return ERR_OK;
}

/* 反初始化：进入睡眠模式 */
static int mpu6500_deinit(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    mpu6500_t *dev = container_of(base, mpu6500_t, base);

    mpu6500_write_reg(dev, MPU6500_REG_PWR_MGMT_1, MPU6500_PWR1_SLEEP);

    return ERR_OK;
}

/* 突发读取 14 字节传感器数据并解析为物理量 */
static int mpu6500_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    mpu6500_t *dev = container_of(base, mpu6500_t, base);
    uint8_t    buf[14];
    int16_t    raw;

    /* 从 ACCEL_XOUT_H 突发读取 14 字节：
     *   [0:1]  ACCEL_X   [2:3]  ACCEL_Y   [4:5]  ACCEL_Z
     *   [6:7]  TEMP      [8:9]  GYRO_X   [10:11] GYRO_Y  [12:13] GYRO_Z
     */
    if (mpu6500_read_regs(dev, MPU6500_REG_ACCEL_XOUT_H, buf, 14))
        return ERR_IO;

    /* 加速度 X：raw / 灵敏度 → g → ×9.80665 → m/s² */
    raw = (int16_t)(((uint16_t)buf[0] << 8) | buf[1]);
    dev->accel[0] = (float)raw / dev->accel_sens * 9.80665f;

    /* 加速度 Y */
    raw = (int16_t)(((uint16_t)buf[2] << 8) | buf[3]);
    dev->accel[1] = (float)raw / dev->accel_sens * 9.80665f;

    /* 加速度 Z */
    raw = (int16_t)(((uint16_t)buf[4] << 8) | buf[5]);
    dev->accel[2] = (float)raw / dev->accel_sens * 9.80665f;

    /* 跳过 buf[6:7] 温度数据 */

    /* 陀螺仪 X：raw / 灵敏度 → °/s */
    raw = (int16_t)(((uint16_t)buf[8] << 8) | buf[9]);
    dev->gyro[0] = (float)raw / dev->gyro_sens;

    /* 陀螺仪 Y */
    raw = (int16_t)(((uint16_t)buf[10] << 8) | buf[11]);
    dev->gyro[1] = (float)raw / dev->gyro_sens;

    /* 陀螺仪 Z */
    raw = (int16_t)(((uint16_t)buf[12] << 8) | buf[13]);
    dev->gyro[2] = (float)raw / dev->gyro_sens;

    // LOG_D("[%s] a=%.2f,%.2f,%.2f g=%.1f,%.1f,%.1f",
    //       base->name,
    //       dev->accel[0], dev->accel[1], dev->accel[2],
    //       dev->gyro[0], dev->gyro[1], dev->gyro[2]);
    // LOG_RAW("\r\n");

    return ERR_OK;
}

/* 按通道返回传感器值 */
static int mpu6500_channel_get(sensor_dev_base_t *base, sensor_dev_channel_t ch,
                                void *val)
{
    mpu6500_t *dev = container_of(base, mpu6500_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_ACCEL_X:
        *(float *)val = dev->accel[0]; return ERR_OK;
    case SENSOR_DEV_CHAN_ACCEL_Y:
        *(float *)val = dev->accel[1]; return ERR_OK;
    case SENSOR_DEV_CHAN_ACCEL_Z:
        *(float *)val = dev->accel[2]; return ERR_OK;
    case SENSOR_DEV_CHAN_GYRO_X:
        *(float *)val = dev->gyro[0]; return ERR_OK;
    case SENSOR_DEV_CHAN_GYRO_Y:
        *(float *)val = dev->gyro[1]; return ERR_OK;
    case SENSOR_DEV_CHAN_GYRO_Z:
        *(float *)val = dev->gyro[2]; return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t mpu6500_ops = {
    .init        = mpu6500_init,
    .deinit      = mpu6500_deinit,
    .read        = mpu6500_read,
    .channel_get = mpu6500_channel_get,
};

/* ================================================================
 *  公开 API
 * ================================================================ */

/* MPU6500 支持通道：3 轴加速度 + 3 轴陀螺仪 */
static const sensor_chan_desc_t s_mpu6500_chan[] = {
    { SENSOR_DEV_CHAN_ACCEL_X, "accel_x", "m/s²", SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_ACCEL_Y, "accel_y", "m/s²", SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_ACCEL_Z, "accel_z", "m/s²", SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_GYRO_X,  "gyro_x",  "°/s",  SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_GYRO_Y,  "gyro_y",  "°/s",  SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_GYRO_Z,  "gyro_z",  "°/s",  SENSOR_DEV_VAL_FLOAT },
};

int mpu6500_create(mpu6500_t *dev, const char *name,
                   uint8_t i2c_ch, uint8_t addr,
                   const mpu6500_config_t *cfg)
{
    if (!dev || !name) return ERR_PARAM;

    static const mpu6500_config_t default_cfg = MPU6500_CONFIG_DEFAULT;
    if (!cfg) cfg = &default_cfg;

    /* 校验量程参数 */
    if (cfg->accel_fs > MPU6500_ACCEL_FS_16G)  return ERR_PARAM;
    if (cfg->gyro_fs  > MPU6500_GYRO_FS_2000) return ERR_PARAM;

    dev->base.name   = name;
    dev->base.ops    = &mpu6500_ops;
    dev->base.info   = (sensor_dev_info_t){
        .vendor = "TDK/InvenSense",
        .model  = "MPU6500",
        .type   = "accel/gyro",
        .iface  = "I2C",
    };
    dev->i2c_ch      = i2c_ch;
    dev->addr        = addr;
    dev->accel_fs    = cfg->accel_fs;
    dev->gyro_fs     = cfg->gyro_fs;
    dev->dlpf_cfg    = cfg->dlpf_cfg;
    dev->smplrt_div  = cfg->smplrt_div;
    dev->accel[0]    = 0.0f;
    dev->accel[1]    = 0.0f;
    dev->accel[2]    = 0.0f;
    dev->gyro[0]     = 0.0f;
    dev->gyro[1]     = 0.0f;
    dev->gyro[2]     = 0.0f;
    dev->accel_sens  = s_accel_sens_table[cfg->accel_fs];
    dev->gyro_sens   = s_gyro_sens_table[cfg->gyro_fs];

    dev->base.chan_desc  = s_mpu6500_chan;
    dev->base.chan_count = ARRAY_SIZE(s_mpu6500_chan);

    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("mpu6500 '%s' created, addr=0x%02X, accel_fs=%u, gyro_fs=%u, dlpf=%u",
          name, addr, cfg->accel_fs, cfg->gyro_fs, cfg->dlpf_cfg);
    return ERR_OK;
}
