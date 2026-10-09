/**
 * @file    aht30.c
 * @brief   AHT30 温湿度传感器驱动实现
 */

#include "aht30.h"

#define LOG_TAG "aht30"

#include "log_svc.h"
#include "os_svc.h"
#include "swi2c.h"
#include "error_code.h"

/* AHT30 命令 / 寄存器 */
#define AHT30_CMD_INIT           0xBE     /**< 初始化命令（含校准使能）          */
#define AHT30_CMD_MEAS           0xAC     /**< 触发测量命令                     */
#define AHT30_CMD_STATUS         0x71     /**< 状态寄存器                       */

/* AHT30 位定义 */
#define AHT30_STATUS_BUSY        0x80     /**< 忙标志位                         */
#define AHT30_STATUS_CALIB       0x08     /**< 校准完成位                       */
#define AHT30_CONFIG_CALIB_EN    0x08     /**< 初始化：校准使能                 */
#define AHT30_CONFIG_MODE_NORMAL 0x00     /**< 初始化：正常模式                 */

/* AHT30 时序常量 */
#define AHT30_INIT_WAIT_MS       40u      /**< 初始化等待（ms）                 */
#define AHT30_MEAS_POLL_MS       10u      /**< 测量轮询间隔（ms）               */
#define AHT30_MEAS_TIMEOUT_MS    100u     /**< 测量超时（ms）                   */
#define AHT30_I2C_TIMEOUT_MS     100u     /**< I2C 操作超时（ms）               */
#define AHT30_I2C_SPEED_KHZ      100u     /**< I2C 速率（kHz）                 */

/* AHT30 温度公式常量 */
#define AHT30_TEMP_OFFSET        (-50.0f) /**< 温度偏移 (°C)                    */
#define AHT30_TEMP_SCALE         (200.0f) /**< 温度比例因子                     */
#define AHT30_HUM_SCALE          (100.0f) /**< 湿度比例因子 (%)                 */
#define AHT30_DATA_RESOLUTION    (1048576.0f) /**< 20-bit 分辨率 (2^20)         */

/* ================================================================
 *  私有辅助 — I2C 访问（封装速率设置）
 * ================================================================ */

static int aht30_i2c_send(aht30_t *dev, const uint8_t *data, uint16_t len)
{
    swi2c_set_speed(dev->i2c_ch, AHT30_I2C_SPEED_KHZ);
    return swi2c_write_seq(dev->i2c_ch, dev->addr, data, len, AHT30_I2C_TIMEOUT_MS);
}

static int aht30_i2c_recv(aht30_t *dev, uint8_t *data, uint16_t len)
{
    swi2c_set_speed(dev->i2c_ch, AHT30_I2C_SPEED_KHZ);
    return swi2c_read_seq(dev->i2c_ch, dev->addr, data, len, AHT30_I2C_TIMEOUT_MS);
}

static int aht30_init(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    aht30_t *dev = container_of(base, aht30_t, base);
    uint8_t  cmd[3];
    uint8_t  status;

    /* 初始化命令: 0xBE + 校准使能 + 正常模式 */
    cmd[0] = AHT30_CMD_INIT;
    cmd[1] = AHT30_CONFIG_CALIB_EN | AHT30_CONFIG_MODE_NORMAL;
    cmd[2] = 0x00;

    if (aht30_i2c_send(dev, cmd, 3))
        return ERR_IO;

    os_svc_task_delay(AHT30_INIT_WAIT_MS);

    /* 读状态寄存器验证校准完成 */
    if (aht30_i2c_recv(dev, &status, 1))
        return ERR_IO;

    if ((status & AHT30_STATUS_CALIB) == 0) {
        LOG_W("aht30 calib not ready, status=0x%02X", status);
        return ERR_NOT_READY;
    }

    return ERR_OK;
}

static int aht30_deinit(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    return ERR_OK;
}

static int aht30_read(sensor_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    aht30_t *dev  = container_of(base, aht30_t, base);
    uint8_t  cmd[3];
    uint8_t  buf[6];
    uint8_t  status;
    uint32_t raw_hum, raw_temp;

    /* 触发测量: 0xAC + 0x33 + 0x00 */
    cmd[0] = AHT30_CMD_MEAS;
    cmd[1] = 0x33;
    cmd[2] = 0x00;

    if (aht30_i2c_send(dev, cmd, 3))
        return ERR_IO;

    /* 轮询 busy 位，等待测量完成（用真实 tick 而非累积请求延迟） */
    uint32_t start_ms = os_svc_get_tick_ms();
    do {
        os_svc_task_delay(AHT30_MEAS_POLL_MS);

        if (aht30_i2c_recv(dev, &status, 1))
            return ERR_IO;

        if (!(status & AHT30_STATUS_BUSY))
            break;

    } while ((int32_t)(os_svc_get_tick_ms() - start_ms) < (int32_t)AHT30_MEAS_TIMEOUT_MS);

    if (status & AHT30_STATUS_BUSY) {
        LOG_W("aht30 measure timeout");
        return ERR_TIMEOUT;
    }

    /* 读取 6 字节: [status, humi[19:12], humi[11:4], humi[3:0]+temp[19:16], temp[15:8], temp[7:0]] */
    if (aht30_i2c_recv(dev, buf, 6))
        return ERR_IO;

    raw_hum  = ((uint32_t)buf[1] << 12)
             | ((uint32_t)buf[2] << 4)
             | ((uint32_t)buf[3] >> 4);

    raw_temp = (((uint32_t)buf[3] & 0x0F) << 16)
             | ((uint32_t)buf[4] << 8)
             |  (uint32_t)buf[5];

    dev->temp = (float)raw_temp * AHT30_TEMP_SCALE / AHT30_DATA_RESOLUTION + AHT30_TEMP_OFFSET;
    dev->humi  = (float)raw_hum  * AHT30_HUM_SCALE  / AHT30_DATA_RESOLUTION;

    if (dev->base.dbg_log)
        LOG_D("[%s] read: temp=%.2f°C, humi=%.2f%%RH", dev->base.name, dev->temp, dev->humi);

    return ERR_OK;
}

static int aht30_channel_get(sensor_dev_base_t *base, sensor_dev_channel_t ch, void *val)
{
    aht30_t *dev = container_of(base, aht30_t, base);

    switch (ch) {
    case SENSOR_DEV_CHAN_TEMP:
        *(float *)val = dev->temp;
        return ERR_OK;
    case SENSOR_DEV_CHAN_HUM:
        *(float *)val = dev->humi;
        return ERR_OK;
    default:
        return ERR_NOT_SUPPORT;
    }
}

static const sensor_dev_ops_t aht30_ops = {
    .init        = aht30_init,
    .deinit      = aht30_deinit,
    .read        = aht30_read,
    .channel_get = aht30_channel_get,
};

/* AHT30 支持通道：温度 + 湿度（芯片决定，create 时绑定到基类） */
static const sensor_chan_desc_t s_aht30_chan[] = {
    { SENSOR_DEV_CHAN_TEMP, "temp", "°C",  SENSOR_DEV_VAL_FLOAT },
    { SENSOR_DEV_CHAN_HUM,  "humi",  "%RH", SENSOR_DEV_VAL_FLOAT },
};

int aht30_create(aht30_t *dev, const char *name,
                 uint8_t i2c_ch, uint8_t addr)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name   = name;
    dev->base.ops    = &aht30_ops;
    dev->base.info   = (sensor_dev_info_t){
        .vendor = "ASAIR",
        .model  = "AHT30",
        .type   = "temperature/humidity",
        .iface  = "I2C",
    };
    dev->i2c_ch = i2c_ch;
    dev->addr = addr;
    dev->temp = 0.0f;
    dev->humi  = 0.0f;

    dev->base.chan_desc  = s_aht30_chan;
    dev->base.chan_count = ARRAY_SIZE(s_aht30_chan);

    int ret = sensor_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("aht30 '%s' created, addr=0x%02X", name, addr);
    return ERR_OK;
}
