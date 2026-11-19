/**
 * @file    es8388.c
 * @brief   ES8388 音频编解码器驱动实现
 */

#include "es8388.h"

#define LOG_TAG "es8388"

#include "log_svc.h"
#include "os_svc.h"
#include "swi2c.h"
#include "bsp_i2s.h"
#include "error_code.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define ES8388_I2C_TIMEOUT_MS       100u   /**< I2C 总线互斥锁等待上限（ms） */
#define ES8388_I2C_SPEED_KHZ        100u   /**< I2C 速率（kHz）          */
#define ES8388_RESET_DELAY_MS       100u   /**< 复位后等待时间（ms）     */
#define ES8388_SETTLE_MS            50u    /**< 参考电压建立后使能输出的等待（ms） */
#define ES8388_IDLE_RATE_HZ         44100u /**< 空闲保持的 I2S 采样率，播放时按实际重配 */
#define ES8388_DRAIN_MS             400u   /**< 含 8kHz 的两块 PCM 排队时间（ms） */
#define ES8388_STEREO_REG           0x1Du
#define ES8388_STEREO_MASK          0x1Cu
#define ES8388_STEREO_SHIFT         2u
#define ES8388_STEREO_I2C_TIMEOUT_MS 0u    /**< 音效更新不等待其他总线使用者 */

/* ================================================================
 *  私有辅助 —— I2C 寄存器访问
 * ================================================================ */

static int es8388_reg_write_timeout(es8388_t *dev, uint8_t reg, uint8_t val,
                                    uint32_t timeout_ms)
{
    if (!dev) return ERR_PARAM;

    swi2c_status_t ret;

    swi2c_set_speed(dev->i2c_ch, ES8388_I2C_SPEED_KHZ);
    ret = swi2c_write_data(dev->i2c_ch, dev->addr, reg, &val, 1u, timeout_ms);
    switch (ret) {
    case SWI2C_OK:            return ERR_OK;
    case SWI2C_ERR_NACK:      return ERR_ACK;
    case SWI2C_ERR_PARAM:     return ERR_PARAM;
    case SWI2C_ERR_BUSY:      return ERR_BUSY;
    case SWI2C_ERR_NOT_READY: return ERR_NOT_READY;
    default:                 return ERR_IO;
    }
}

static int es8388_reg_write(es8388_t *dev, uint8_t reg, uint8_t val)
{
    return es8388_reg_write_timeout(dev, reg, val, ES8388_I2C_TIMEOUT_MS);
}

static int es8388_stereo_reg_read(es8388_t *dev, uint8_t *value)
{
    swi2c_status_t ret;

    swi2c_set_speed(dev->i2c_ch, ES8388_I2C_SPEED_KHZ);
    ret = swi2c_read_data(dev->i2c_ch, dev->addr, ES8388_STEREO_REG, value, 1u,
                          ES8388_STEREO_I2C_TIMEOUT_MS);
    switch (ret) {
    case SWI2C_OK:            return ERR_OK;
    case SWI2C_ERR_NACK:      return ERR_ACK;
    case SWI2C_ERR_PARAM:     return ERR_PARAM;
    case SWI2C_ERR_BUSY:      return ERR_BUSY;
    case SWI2C_ERR_NOT_READY: return ERR_NOT_READY;
    default:                 return ERR_IO;
    }
}

/* ES8388 Datasheet Rev 5.0 §6.3.7：只改 SE[4:2]，保留置零、Mono 和 Vpp_scale。 */
static int es8388_set_stereo_strength(audio_dev_base_t *base, uint8_t strength)
{
    es8388_t *dev;
    uint8_t previous, value, actual;
    int ret;

    if (!base) return ERR_PARAM;
    if (strength > AUDIO_DEV_STEREO_STRENGTH_MAX) return ERR_RANGE;
    dev = container_of(base, es8388_t, base);
    ret = es8388_stereo_reg_read(dev, &previous);
    if (ret != ERR_OK) return ret;
    value = (uint8_t)((previous & (uint8_t)~ES8388_STEREO_MASK) |
                      (uint8_t)(strength << ES8388_STEREO_SHIFT));
    if (value == previous) return ERR_OK;

    ret = es8388_reg_write_timeout(dev, ES8388_STEREO_REG, value,
                                   ES8388_STEREO_I2C_TIMEOUT_MS);
    /* 未获得总线时没有发生写入，不需要恢复。 */
    if (ret == ERR_BUSY || ret == ERR_NOT_READY || ret == ERR_PARAM) return ret;
    if (ret == ERR_OK) {
        ret = es8388_stereo_reg_read(dev, &actual);
        if (ret == ERR_OK && actual == value) return ERR_OK;
        if (ret == ERR_OK) ret = ERR_IO;
    }
    /* 写入或读回不确定时做一次恢复并核对，不无限重试或重启输出。 */
    if (es8388_reg_write_timeout(dev, ES8388_STEREO_REG, previous,
                                 ES8388_STEREO_I2C_TIMEOUT_MS) == ERR_OK &&
        es8388_stereo_reg_read(dev, &actual) == ERR_OK && actual == previous)
        return ret;
    return ERR_HW;
}

/* ================================================================
 *  虚表函数 —— 初始化 / 反初始化
 * ================================================================ */

static int es8388_init(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* 初始化 I2S 通道。 */
    int ret = bsp_i2s_init(dev->i2s_ch);
    if (ret != ERR_OK) {
        LOG_E("%s i2s init failed: %d", base->name, ret);
        return ret;
    }

    /* 先起时钟再配置 codec：ES8388 的数字部分和音频 DLL 在缺少 MCLK 时
     * 会失锁并产生噪声，上电顺序必须先有时钟。 */
    ret = bsp_i2s_play_begin(dev->i2s_ch, ES8388_IDLE_RATE_HZ, dev->bits);
    if (ret != ERR_OK) {
        LOG_E("%s idle clock start failed: %d", base->name, ret);
        return ret;
    }

    static const struct {
        uint8_t reg;
        uint8_t val;
    } init_seq[] = {
        {0x00, 0x80},  /**< 软复位：写入复位 */
        {0x00, 0x00},  /**< 软复位：清除 → 所有寄存器恢复默认 */
        {0x19, 0x26},  /**< DAC 静音，保留数字软渐变设置 */
        {0x01, 0x50},  /**< 参考缓冲低功耗，模拟偏置上电 */
        {0x02, 0x00},  /**< 数字模块与参考电压上电（含音频 DLL，需 MCLK） */
        {0x08, 0x00},  /**< I2S Slave 模式，MCLK 不分频 */
        {0x04, 0xC0},  /**< DAC 初始关断，初始化末尾再开启 */
        {0x00, 0x06},  /**< 使能参考电压与 500kΩ VMID 分压 */
        {0x17, 0x18},  /**< DAC 数据格式：16-bit I2S */
        {0x18, 0x02},  /**< DAC 采样率：Single Speed, MCLK/LRCK = 256fs */
        {0x26, 0x00},  /**< 模拟混音输入选择；旁路由 Mixer 禁用 */
        {0x27, 0x80},  /**< 左声道 Mixer：仅 DAC → Mixer, 0dB（模拟输入全关断） */
        {0x2A, 0x80},  /**< 右声道 Mixer：仅 DAC → Mixer, 0dB */
        {0x2B, 0x80},  /**< ADC/DAC 共用 LRCK */
        {0x2D, 0x00},  /**< VROI 清零 */
        {0x1A, 0x00},  /**< 左声道 DAC 数字音量：0dB */
        {0x1B, 0x00},  /**< 右声道 DAC 数字音量：0dB */
        {0x2E, 0x00},  /**< LOUT1 初始增益：-45dB */
        {0x2F, 0x00},  /**< ROUT1 初始增益：-45dB */
        {0x30, 0x00},  /**< LOUT2 增益：-45dB（输出保持关断） */
        {0x31, 0x00},  /**< ROUT2 增益：-45dB（输出保持关断） */
        {0x03, 0xFF},  /**< ADC 全部关断（不录音） */
    };

    /* 软复位（前 2 条） */
    ret = es8388_reg_write(dev, init_seq[0].reg, init_seq[0].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        return ret;
    }
    ret = es8388_reg_write(dev, init_seq[1].reg, init_seq[1].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        return ret;
    }
    os_svc_task_delay(ES8388_RESET_DELAY_MS);

    for (size_t i = 2; i < ARRAY_SIZE(init_seq); i++) {
        ret = es8388_reg_write(dev, init_seq[i].reg, init_seq[i].val);
        if (ret) {
            LOG_E("%s init fail @ reg 0x%02X: %d", base->name, init_seq[i].reg, ret);
            return ret;
        }
    }

    /* 保持参考电压，空闲时 DAC/OUT1 与 I2S 均保持关闭。 */
    os_svc_task_delay(ES8388_SETTLE_MS);
    ret = bsp_i2s_play_end(dev->i2s_ch);
    if (ret != ERR_OK) return ret;

    dev->enabled = 0u;
    base->status = AUDIO_DEV_STAT_READY;
    LOG_I("%s initialized", base->name);
    return ERR_OK;
}

static int es8388_deinit(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* 静音、停止传输后复位。 */
    dev->enabled = 0u;
    es8388_reg_write(dev, 0x19, 0x26);
    bsp_i2s_play_end(dev->i2s_ch);
    es8388_reg_write(dev, 0x04, 0xC0);

    int ret = es8388_reg_write(dev, 0x00, 0x80);
    if (ret) return ret;

    base->status = AUDIO_DEV_STAT_UNINITED;
    LOG_I("%s deinitialized", base->name);
    return ERR_OK;
}

/* ================================================================
 *  虚表函数 —— 音量控制
 * ================================================================ */

static int es8388_set_volume(audio_dev_base_t *base, uint8_t vol)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    if (vol > AUDIO_DEV_VOLUME_MAX) return ERR_RANGE;

    int ret;
    ret = es8388_reg_write(dev, 0x2E, vol);
    if (ret) return ret;
    ret = es8388_reg_write(dev, 0x2F, vol);
    if (ret) return ret;
    ret = es8388_reg_write(dev, 0x19, !dev->enabled || vol == 0u ? 0x26u : 0x22u);
    if (ret) return ret;
    dev->volume = vol;

    return ERR_OK;
}

/* ================================================================
 *  虚表函数 —— 播放控制
 * ================================================================ */

static int es8388_config(audio_dev_base_t *base, const audio_dev_config_t *cfg)
{
    if (!base || !cfg) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* I2S DMA 仅接收 16 位双声道；单声道由解码器展开。 */
    if (cfg->bits != 16u || cfg->channels != 2u) return ERR_NOT_SUPPORT;
    switch (cfg->sample_rate) {
    case 8000u: case 11025u: case 16000u: case 22050u:
    case 32000u: case 44100u: case 48000u: case 88200u: case 96000u:
        break;
    default:
        return ERR_NOT_SUPPORT;
    }

    int ret = es8388_reg_write(dev, 0x17, 0x18);
    if (ret) return ret;
    ret = es8388_reg_write(dev, 0x18, cfg->sample_rate > 48000u ? 0x22u : 0x02u);
    if (ret) return ret;
    dev->sample_rate = cfg->sample_rate;
    dev->bits = cfg->bits;
    return ERR_OK;
}

/* 关闭时先静音并排空输出；等待失败则停 DMA 后交还 PCM。 */
static int es8388_enable(audio_dev_base_t *base, uint8_t on)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);
    int ret;

    dev->enabled = 0u;
    ret = es8388_reg_write(dev, 0x19, 0x26);
    if (ret != ERR_OK) {
        if (!on) (void)bsp_i2s_play_end(dev->i2s_ch);
        return ret;
    }
    if (!on) {
        /* 先交还 DMA 缓冲、关闭模拟输出，再停止 MCLK。 */
        (void)bsp_i2s_play_wait(dev->i2s_ch, ES8388_DRAIN_MS);
        int power_ret = es8388_reg_write(dev, 0x04, 0xC0);
        int stop_ret = bsp_i2s_play_end(dev->i2s_ch);

        return power_ret != ERR_OK ? power_ret : stop_ret;
    }

    if (!dev->sample_rate) return ERR_NOT_READY;
    ret = bsp_i2s_play_begin(dev->i2s_ch, dev->sample_rate, dev->bits);
    if (ret != ERR_OK) return ret;
    ret = es8388_reg_write(dev, 0x04, 0x30);
    if (ret == ERR_OK) {
        os_svc_task_delay(ES8388_SETTLE_MS);
        ret = es8388_reg_write(dev, 0x19, dev->volume == 0u ? 0x26u : 0x22u);
    }
    if (ret != ERR_OK) {
        (void)es8388_reg_write(dev, 0x04, 0xC0);
        (void)bsp_i2s_play_end(dev->i2s_ch);
        return ret;
    }
    dev->enabled = 1u;
    return ERR_OK;
}

static int es8388_write(audio_dev_base_t *base, const uint8_t *data, uint32_t len)
{
    es8388_t *dev = container_of(base, es8388_t, base);
    return bsp_i2s_play_write(dev->i2s_ch, data, len);
}

static int es8388_read(audio_dev_base_t *base, uint8_t *data, uint32_t len)
{
    (void)base; (void)data; (void)len;
    return ERR_NOT_SUPPORT;
}

static int es8388_wait_writable(audio_dev_base_t *base, uint8_t buffer_count,
                                uint32_t timeout_ms)
{
    es8388_t *dev = container_of(base, es8388_t, base);
    return bsp_i2s_play_wait_writable(dev->i2s_ch, buffer_count, timeout_ms);
}

/* 等待 I2S 输出完成 */
static int es8388_drain(audio_dev_base_t *base, uint32_t timeout_ms)
{
    es8388_t *dev = container_of(base, es8388_t, base);
    return bsp_i2s_play_wait(dev->i2s_ch, timeout_ms);
}

static const audio_dev_ops_t s_es8388_ops = {
    .init                = es8388_init,
    .deinit              = es8388_deinit,
    .config              = es8388_config,
    .enable              = es8388_enable,
    .set_volume          = es8388_set_volume,
    .write               = es8388_write,
    .read                = es8388_read,
    .drain               = es8388_drain,
    .set_stereo_strength = es8388_set_stereo_strength,
    .wait_writable       = es8388_wait_writable,
};

/* ================================================================
 *  构造函数
 * ================================================================ */

int es8388_create(es8388_t *dev, const char *name,
                  uint8_t i2c_ch, uint8_t i2s_ch, uint8_t addr)
{
    if (!dev || !name) return ERR_PARAM;

    dev->base.name   = name;
    dev->base.ops    = &s_es8388_ops;
    dev->base.status = AUDIO_DEV_STAT_UNINITED;
    dev->base.info   = (audio_dev_info_t){
        .vendor = "Everest Semi",
        .model  = "ES8388",
        .type   = "codec",
    };
    dev->i2c_ch      = i2c_ch;
    dev->i2s_ch      = i2s_ch;
    dev->addr        = addr;
    dev->sample_rate = 0;
    dev->bits        = 16u;
    dev->enabled     = 0u;
    dev->volume      = 0u;

    int ret = audio_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("%s created, i2s_ch=%u, addr=0x%02X", name, i2s_ch, addr);
    return ERR_OK;
}
