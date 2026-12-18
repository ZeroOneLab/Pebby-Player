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
#define ES8388_VMID_CHARGE_MS       200u   /**< 5 kΩ 分压为板上 10 µF VMID 电容充电 */
#define ES8388_SETTLE_MS            50u    /**< OUT1 接通后保持静音的时间 */
#define ES8388_IDLE_RATE_HZ         44100u /**< 空闲保持的 I2S 采样率，播放时按实际重配 */
#define ES8388_DAC_SYNC_MS          10u
#define ES8388_RECLOCK_SETTLE_MS    20u    /**< 释放 DAC 复位后，仍保持静音并送零帧 */
#define ES8388_MCLK_SETTLE_MS       30u    /**< MCLK 引脚交还 I2S 后，静音送零帧 */
#define ES8388_DRAIN_MS             400u   /**< 含 8kHz 的两块 PCM 排队时间（ms） */
#define ES8388_DAC_FORMAT_REG       0x17u
#define ES8388_DAC_FORMAT_PCM16     0x18u
#define ES8388_DAC_SWAP_MASK        0x80u
#define ES8388_DAC_RATE_REG         0x18u
#define ES8388_DAC_RATE_SINGLE      0x02u  /**< Single Speed，MCLK/LRCK = 256fs */
#define ES8388_DAC_RATE_DOUBLE      0x22u  /**< Double Speed，MCLK/LRCK = 256fs */
#define ES8388_STEREO_REG           0x1Du
#define ES8388_DAC_MONO_MASK        0x20u
#define ES8388_STEREO_MASK          0x1Cu
#define ES8388_STEREO_SHIFT         2u
#define ES8388_EFFECT_I2C_TIMEOUT_MS 0u    /**< 音效更新不等待其他总线使用者 */
#define ES8388_DAC_CONTROL3         0x19u
/* DACLeR 让左右声道同时跟随 LDACVOL。静音配置期间仍用 4 LRCK 的快速斜坡。 */
#define ES8388_DAC_LINKED           0x2Au  /**< SoftRamp | DACLeR | 默认低位 */
#define ES8388_DAC_MUTED            (ES8388_DAC_LINKED | 0x04u)
#define ES8388_DAC_RAMP_32          0x40u
#define ES8388_DAC_RAMP_64          0x80u
#define ES8388_DAC_RAMP_128         0xC0u
#define ES8388_LDAC_VOL_REG         0x1Au
#define ES8388_RDAC_VOL_REG         0x1Bu
#define ES8388_CHIP_POWER           0x02u
#define ES8388_ADC_POWER_DOWN       0xAAu  /**< 仅 ADC 数字域、状态机、DLL 和参考，DAC 各位保持 0 */
#define ES8388_DAC_DIGITAL_RESET    0x54u  /**< DAC 数字域、状态机和 DLL */
#define ES8388_DAC_POWER            0x04u
#define ES8388_DAC_ONLY_ON          0x00u  /**< DAC 已上电，输出驱动仍关闭 */
#define ES8388_LOW_POWER1           0x05u
#define ES8388_LP_DAC_MASK          0xC0u  /**< 仅 LPDACL / LPDACR，保留输出级和其他位 */
#define ES8388_DAC_OUT1_ON          0x30u
#define ES8388_DAC_OUT1_OFF         0xC0u
#define ES8388_LOUT1_GAIN_REG       0x2Eu
#define ES8388_ROUT1_GAIN_REG       0x2Fu

enum { ES8388_POWER_UNKNOWN, ES8388_POWER_AWAKE, ES8388_POWER_STANDBY, ES8388_POWER_HOLD };

/* ================================================================
 *  私有辅助 —— 寄存器访问与电源控制
 * ================================================================ */

static int es8388_i2c_result(swi2c_status_t ret)
{
    switch (ret) {
    case SWI2C_OK:            return ERR_OK;
    case SWI2C_ERR_NACK:      return ERR_ACK;
    case SWI2C_ERR_PARAM:     return ERR_PARAM;
    case SWI2C_ERR_BUSY:      return ERR_BUSY;
    case SWI2C_ERR_NOT_READY: return ERR_NOT_READY;
    default:                 return ERR_IO;
    }
}

static int es8388_reg_write_timeout(es8388_t *dev, uint8_t reg, uint8_t val,
                                    uint32_t timeout_ms)
{
    if (!dev) return ERR_PARAM;
    swi2c_set_speed(dev->i2c_ch, ES8388_I2C_SPEED_KHZ);
    return es8388_i2c_result(swi2c_write_data(dev->i2c_ch, dev->addr, reg, &val, 1u, timeout_ms));
}

static int es8388_reg_read(es8388_t *dev, uint8_t reg, uint8_t *value, uint32_t timeout_ms)
{
    swi2c_set_speed(dev->i2c_ch, ES8388_I2C_SPEED_KHZ);
    return es8388_i2c_result(swi2c_read_data(dev->i2c_ch, dev->addr, reg, value, 1u, timeout_ms));
}

static int es8388_reg_write(es8388_t *dev, uint8_t reg, uint8_t val)
{
    return es8388_reg_write_timeout(dev, reg, val, ES8388_I2C_TIMEOUT_MS);
}

/* 调用方持有 power_lock。仅在静音时改变 DAC 偏置，退出失败时禁止放音。 */
static int es8388_dac_low_power(es8388_t *dev, uint8_t enable)
{
    uint8_t value, actual;
    int ret = es8388_reg_read(dev, ES8388_LOW_POWER1, &value, ES8388_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    uint8_t target = (value & ~ES8388_LP_DAC_MASK) | (enable ? ES8388_LP_DAC_MASK : 0u);
    if (target == value) return ERR_OK;
    ret = es8388_reg_write(dev, ES8388_LOW_POWER1, target);
    if (ret != ERR_OK) return ret;
    ret = es8388_reg_read(dev, ES8388_LOW_POWER1, &actual, ES8388_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    return actual == target ? ERR_OK : ERR_HW;
}

/* 进入静音保持时，写入可能只完成一部分。恢复前检查实际值，允许一次瞬态总线错误。 */
static int es8388_restore_dac_power(es8388_t *dev)
{
    int ret = es8388_dac_low_power(dev, 0u);
    if (ret != ERR_OK) ret = es8388_dac_low_power(dev, 0u);
    return ret;
}

static uint8_t es8388_dac_rate_mode(uint32_t rate)
{
    return rate > 48000u ? ES8388_DAC_RATE_DOUBLE : ES8388_DAC_RATE_SINGLE;
}

static int es8388_set_dac_rate(es8388_t *dev, uint32_t rate)
{
    return es8388_reg_write(dev, ES8388_DAC_RATE_REG, es8388_dac_rate_mode(rate));
}

/* DAC 保持静音，换采样率后先送零帧，再释放数字复位。 */
static int es8388_sync_dac(es8388_t *dev, uint8_t reclock)
{
    uint8_t previous, actual;
    int ret = es8388_reg_read(dev, ES8388_CHIP_POWER, &previous, ES8388_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;

    ret = es8388_reg_write(dev, ES8388_CHIP_POWER, previous | ES8388_DAC_DIGITAL_RESET);
    if (ret == ERR_OK && reclock) {
        ret = es8388_set_dac_rate(dev, dev->sample_rate);
        if (ret == ERR_OK) ret = bsp_i2s_play_begin(dev->i2s_ch, dev->sample_rate, dev->bits);
    }
    if (ret == ERR_OK) os_svc_task_delay(ES8388_DAC_SYNC_MS);
    /* 写入报错时也恢复，避免部分传输把 DAC 留在复位态。 */
    int restore = es8388_reg_write(dev, ES8388_CHIP_POWER, previous);
    if (restore != ERR_OK) return restore;
    if (ret != ERR_OK) return ret;
    ret = es8388_reg_read(dev, ES8388_CHIP_POWER, &actual, ES8388_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    if (actual != previous) return ERR_HW;
    if (reclock) os_svc_task_delay(ES8388_RECLOCK_SETTLE_MS);
    return ERR_OK;
}

static int es8388_chip_power_checked(es8388_t *dev, uint8_t target)
{
    uint8_t actual;
    int ret = es8388_reg_write(dev, ES8388_CHIP_POWER, target);
    if (ret != ERR_OK) return ret;
    ret = es8388_reg_read(dev, ES8388_CHIP_POWER, &actual, ES8388_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    return actual == target ? ERR_OK : ERR_HW;
}

/* 冷启动和 STOP 唤醒时，先让 DAC 在零帧下完成同步，最后才接通 OUT1。 */
static int es8388_start_out1(es8388_t *dev)
{
    os_svc_task_delay(ES8388_VMID_CHARGE_MS);
    int ret = es8388_reg_write(dev, 0x00, 0x06);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_DAC_POWER, ES8388_DAC_ONLY_ON);
    if (ret == ERR_OK) ret = es8388_sync_dac(dev, 0u);
    if (ret != ERR_OK) return ret;

    /* 冷启动与 STOP 唤醒均先按 0x00 完成启动和 DAC 同步。
     * 此板仅播放。0x03 已关闭录音模拟输入，此时才停用 0x02 中的 ADC 电路。
     * 写入或回读失败则退回原配置，回退也失败时交给上层保持静音。 */
    ret = es8388_chip_power_checked(dev, ES8388_ADC_POWER_DOWN);
    if (ret != ERR_OK) {
        LOG_W("ADC power down failed (%d), restoring CHIPPOWER", ret);
        ret = es8388_chip_power_checked(dev, 0x00u);
    }
    if (ret == ERR_OK) {
        os_svc_task_delay(ES8388_RECLOCK_SETTLE_MS);
        ret = es8388_reg_write(dev, ES8388_DAC_POWER, ES8388_DAC_OUT1_ON);
    }
    if (ret == ERR_OK) os_svc_task_delay(ES8388_SETTLE_MS);
    return ret;
}

/* 调用方持有 power_lock。待机保留配置，重复请求同一状态可直接返回。 */
static int es8388_power(es8388_t *dev, uint8_t target)
{
    int ret;

    uint8_t held = dev->power_state == ES8388_POWER_HOLD;
    if (dev->power_state == target) return ERR_OK;
    dev->power_state = ES8388_POWER_UNKNOWN;
    if (target == ES8388_POWER_STANDBY) {
        ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_DAC_POWER, ES8388_DAC_OUT1_OFF);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_CHIP_POWER, 0xFF); /* 数字域、DLL、参考 */
        if (ret == ERR_OK) ret = es8388_reg_write(dev, 0x00, 0x00); /* VMID */
        if (ret == ERR_OK) ret = es8388_reg_write(dev, 0x01, 0x5D); /* 模拟偏置、参考缓冲 */
        if (ret == ERR_OK) ret = bsp_i2s_play_end(dev->i2s_ch);
    } else if (held) {
        /* 不重启 VMID、OUT1 或 DAC。恢复原有时钟后先在静音下送零帧。 */
        uint32_t rate = dev->sample_rate ? dev->sample_rate : ES8388_IDLE_RATE_HZ;
        ret = bsp_i2s_play_begin(dev->i2s_ch, rate, dev->bits);
        if (ret == ERR_OK) ret = es8388_restore_dac_power(dev);
        if (ret == ERR_OK) os_svc_task_delay(ES8388_MCLK_SETTLE_MS);
    } else {
        uint32_t rate = dev->sample_rate ? dev->sample_rate : ES8388_IDLE_RATE_HZ;
        ret = bsp_i2s_play_begin(dev->i2s_ch, rate, dev->bits);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
        /* 从静音保持直接进入 STOP 或发生故障，低功耗位可能仍在。 */
        if (ret == ERR_OK) ret = es8388_restore_dac_power(dev);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, 0x01, 0x50);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, 0x00, 0x07);
        if (ret == ERR_OK) ret = es8388_set_dac_rate(dev, rate);
        if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_CHIP_POWER, 0x00);
        if (ret == ERR_OK) ret = es8388_start_out1(dev);
    }
    if (ret == ERR_OK) dev->power_state = target;
    return ret;
}

int es8388_set_standby(es8388_t *dev, uint8_t standby)
{
    int ret;
    if (!dev || dev->base.status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    ret = os_svc_mutex_lock(dev->power_lock, OS_WAIT_FOREVER);
    if (ret != ERR_OK) return ret;
    ret = standby && dev->enabled ? ERR_BUSY :
          es8388_power(dev, standby ? ES8388_POWER_STANDBY : ES8388_POWER_AWAKE);
    os_svc_mutex_unlock(dev->power_lock);
    return ret;
}

static int es8388_restore_effect_reg(es8388_t *dev, uint8_t reg, uint8_t previous)
{
    uint8_t actual;

    if (es8388_reg_write_timeout(dev, reg, previous, ES8388_EFFECT_I2C_TIMEOUT_MS) == ERR_OK &&
        es8388_reg_read(dev, reg, &actual, ES8388_EFFECT_I2C_TIMEOUT_MS) == ERR_OK &&
        actual == previous) return ERR_OK;
    return ERR_HW;
}

static int es8388_update_effect_reg(es8388_t *dev, uint8_t reg, uint8_t previous, uint8_t value)
{
    uint8_t actual;

    if (value == previous) return ERR_OK;
    int ret = es8388_reg_write_timeout(dev, reg, value, ES8388_EFFECT_I2C_TIMEOUT_MS);
    /* 未获得总线时没有发生写入，不需要恢复。 */
    if (ret == ERR_BUSY || ret == ERR_NOT_READY || ret == ERR_PARAM) return ret;
    if (ret == ERR_OK) {
        ret = es8388_reg_read(dev, reg, &actual, ES8388_EFFECT_I2C_TIMEOUT_MS);
        if (ret == ERR_OK && actual == value) return ERR_OK;
        if (ret == ERR_OK) ret = ERR_IO;
    }
    /* 写入或读回不确定时做一次恢复并核对，不无限重试或重启输出。 */
    return es8388_restore_effect_reg(dev, reg, previous) == ERR_OK ? ret : ERR_HW;
}

/* 单独设置 SE 时保留同寄存器内的 Mono、置零和 Vpp_scale。 */
static int es8388_set_stereo_strength(audio_dev_base_t *base, uint8_t strength)
{
    if (!base) return ERR_PARAM;
    if (strength > AUDIO_DEV_STEREO_STRENGTH_MAX) return ERR_RANGE;
    es8388_t *dev = container_of(base, es8388_t, base);
    uint8_t previous;
    int ret = es8388_reg_read(dev, ES8388_STEREO_REG, &previous, ES8388_EFFECT_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    const uint8_t value = (uint8_t)((previous & ~ES8388_STEREO_MASK) |
                                    (strength << ES8388_STEREO_SHIFT));
    return es8388_update_effect_reg(dev, ES8388_STEREO_REG, previous, value);
}

/* DAC Control 1[7] 互换声道；DAC Control 7[5] 将 (L+R)/2 送到左右 DAC。 */
static int es8388_set_output_effects(audio_dev_base_t *base, const audio_dev_output_effects_t *effects)
{
    es8388_t *dev = container_of(base, es8388_t, base);
    uint8_t previous_stereo, previous_format;
    int ret = es8388_reg_read(dev, ES8388_STEREO_REG, &previous_stereo, ES8388_EFFECT_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;
    ret = es8388_reg_read(dev, ES8388_DAC_FORMAT_REG, &previous_format, ES8388_EFFECT_I2C_TIMEOUT_MS);
    if (ret != ERR_OK) return ret;

    const uint8_t stereo = (uint8_t)((previous_stereo & ~(ES8388_STEREO_MASK | ES8388_DAC_MONO_MASK)) |
                                    (effects->stereo_strength << ES8388_STEREO_SHIFT) |
                                    (effects->channel_mode & AUDIO_DEV_CHANNEL_MONO ? ES8388_DAC_MONO_MASK : 0u));
    const uint8_t format = (uint8_t)((previous_format & ~ES8388_DAC_SWAP_MASK) |
                                    (effects->channel_mode & AUDIO_DEV_CHANNEL_SWAP ? ES8388_DAC_SWAP_MASK : 0u));
    ret = es8388_update_effect_reg(dev, ES8388_STEREO_REG, previous_stereo, stereo);
    if (ret != ERR_OK) return ret;
    ret = es8388_update_effect_reg(dev, ES8388_DAC_FORMAT_REG, previous_format, format);
    if (ret != ERR_OK && stereo != previous_stereo &&
        es8388_restore_effect_reg(dev, ES8388_STEREO_REG, previous_stereo) != ERR_OK) return ERR_HW;
    return ret;
}

/* ================================================================
 *  虚表函数 —— 初始化 / 反初始化
 * ================================================================ */

/* 单独复位 MCU 时，ES8388 可能一直带电。只复用本驱动已配置的单速通路。
 * 在重新输出 MCLK 前先静音。上电默认值、待机、双速或读回不符均走完整初始化。 */
static uint8_t es8388_retained_output(es8388_t *dev, uint8_t *gain)
{
    static const uint8_t expected[][2] = {
        {ES8388_DAC_POWER, ES8388_DAC_OUT1_ON}, {ES8388_CHIP_POWER, ES8388_ADC_POWER_DOWN},
        {0x00, 0x06}, {0x01, 0x50}, {0x03, 0xFF}, {0x08, 0x00},
        {ES8388_DAC_RATE_REG, ES8388_DAC_RATE_SINGLE},
        {0x27, 0x80}, {0x2A, 0x80}, {0x2B, 0x80}
    };
    uint8_t value;
    for (size_t i = 0; i < ARRAY_SIZE(expected); i++) {
        if (es8388_reg_read(dev, expected[i][0], &value, ES8388_I2C_TIMEOUT_MS) != ERR_OK ||
            value != expected[i][1]) return 0u;
    }
    if (es8388_reg_read(dev, ES8388_LOUT1_GAIN_REG, gain, ES8388_I2C_TIMEOUT_MS) != ERR_OK ||
        *gain > AUDIO_DEV_VOLUME_MAX ||
        es8388_reg_read(dev, ES8388_ROUT1_GAIN_REG, &value, ES8388_I2C_TIMEOUT_MS) != ERR_OK ||
        value != *gain) return 0u;
    return es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED) == ERR_OK;
}

static int es8388_resume_output(es8388_t *dev)
{
    int ret = es8388_restore_dac_power(dev);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_DAC_FORMAT_REG, ES8388_DAC_FORMAT_PCM16);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_STEREO_REG, 0u);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_LDAC_VOL_REG, 0u);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, ES8388_RDAC_VOL_REG, 0u);
    if (ret == ERR_OK) os_svc_task_delay(ES8388_MCLK_SETTLE_MS);
    return ret;
}

static int es8388_init(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;
    if (base->status == AUDIO_DEV_STAT_READY) return ERR_OK;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* 初始化 I2S 通道。 */
    int ret = bsp_i2s_init(dev->i2s_ch);
    if (ret != ERR_OK) {
        LOG_E("%s i2s init failed: %d", base->name, ret);
        return ret;
    }

    uint8_t retained_gain = 0u;
    const uint8_t retained = es8388_retained_output(dev, &retained_gain);
    /* 数字电路和 DLL 需要 MCLK，先启动 I2S 再配置编解码器。 */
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
        {ES8388_DAC_CONTROL3, ES8388_DAC_MUTED},  /**< 保留数字软渐变 */
        {0x01, 0x50},  /**< 参考缓冲低功耗，模拟偏置上电 */
        {ES8388_CHIP_POWER, 0x00},  /**< 数字模块与参考电压上电（含音频 DLL，需 MCLK） */
        {0x08, 0x00},  /**< I2S Slave 模式，MCLK 不分频 */
        {ES8388_DAC_POWER, ES8388_DAC_OUT1_OFF},  /**< 等 VMID 稳定后接通 */
        {0x00, 0x07},  /**< 使能参考与 5 kΩ VMID 快充，稳定后切回 500 kΩ */
        {ES8388_DAC_FORMAT_REG, ES8388_DAC_FORMAT_PCM16},
        {ES8388_DAC_RATE_REG, ES8388_DAC_RATE_SINGLE},
        {0x26, 0x00},  /**< 模拟混音输入选择；旁路由 Mixer 禁用 */
        {0x27, 0x80},  /**< 左混音器只接 DAC */
        {0x2A, 0x80},  /**< 右混音器只接 DAC */
        {0x2B, 0x80},  /**< ADC/DAC 共用 LRCK */
        {0x2D, 0x00},  /**< VROI 清零 */
        {ES8388_LDAC_VOL_REG, 0x00},  /**< 左声道 DAC 数字音量：0dB */
        {ES8388_RDAC_VOL_REG, 0x00},  /**< 右声道 DAC 数字音量：0dB */
        {ES8388_LOUT1_GAIN_REG, 0x00},  /**< LOUT1 初始增益：-45dB */
        {ES8388_ROUT1_GAIN_REG, 0x00},  /**< ROUT1 初始增益：-45dB */
        {0x30, 0x00},  /**< LOUT2 增益：-45dB（输出保持关断） */
        {0x31, 0x00},  /**< ROUT2 增益：-45dB（输出保持关断） */
        {0x03, 0xFF},  /**< 关闭录音模拟输入、ADC 和麦克风偏置 */
    };

    if (retained && es8388_resume_output(dev) == ERR_OK) goto ready;
    retained_gain = 0u;
    /* 软复位（前 2 条） */
    ret = es8388_reg_write(dev, init_seq[0].reg, init_seq[0].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        goto fail;
    }
    ret = es8388_reg_write(dev, init_seq[1].reg, init_seq[1].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        goto fail;
    }
    os_svc_task_delay(ES8388_RESET_DELAY_MS);

    for (size_t i = 2; i < ARRAY_SIZE(init_seq); i++) {
        ret = es8388_reg_write(dev, init_seq[i].reg, init_seq[i].val);
        if (ret) {
            LOG_E("%s init fail @ reg 0x%02X: %d", base->name, init_seq[i].reg, ret);
            goto fail;
        }
    }

    /* 开机即进入静音空闲，I2S 循环发送零帧。 */
    ret = es8388_start_out1(dev);
    if (ret != ERR_OK) goto fail;
ready:
    dev->power_state = ES8388_POWER_AWAKE;
    dev->power_lock = os_svc_mutex_create();
    if (!dev->power_lock) {
        ret = ERR_NO_MEM;
        goto fail;
    }

    dev->enabled = 0u;
    /* 只记录实际寄存器，启播前由音频服务应用用户设置。 */
    dev->volume = retained_gain;
    dev->volume_mode = retained_gain ? AUDIO_VOLUME_ANALOG : AUDIO_VOLUME_MODE_DEFAULT;
    dev->volume_valid = 1u;
    dev->sample_rate = 0u;
    base->status = AUDIO_DEV_STAT_READY;
    LOG_I("%s initialized", base->name);
    return ERR_OK;

fail:
    (void)es8388_reg_write(dev, ES8388_DAC_POWER, ES8388_DAC_OUT1_OFF);
    (void)bsp_i2s_play_end(dev->i2s_ch);
    return ret;
}

static int es8388_deinit(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* 注销时沿用整机休眠的下电顺序。 */
    dev->enabled = 0u;
    int ret = es8388_set_standby(dev, 1u);
    if (ret) return ret;

    base->status = AUDIO_DEV_STAT_UNINITED;
    os_svc_mutex_delete(dev->power_lock);
    dev->power_lock = NULL;
    LOG_I("%s deinitialized", base->name);
    return ERR_OK;
}

/* ================================================================
 *  虚表函数 —— 音量控制
 * ================================================================ */

typedef struct {
    uint8_t out1;  /* 模拟增益码，30 为 0 dB */
    uint8_t dac;   /* 衰减码，每步 0.5 dB */
} es8388_gain_t;

/* 一档为三个 0.5 dB 步进。48 kHz 下耗时 8 ms，由硬件渐变，供数任务不等待。 */
static uint8_t es8388_play_control(uint32_t rate)
{
    uint8_t ramp = rate <= 16000u ? ES8388_DAC_RAMP_32 :
                   rate <= 32000u ? ES8388_DAC_RAMP_64 : ES8388_DAC_RAMP_128;
    return ES8388_DAC_LINKED | ramp;
}

/* 先选模拟档，再由 DAC 补足差值。OUT1 一档对应 DAC 三步。 */
static es8388_gain_t es8388_volume_gain(uint8_t vol, audio_volume_mode_t mode)
{
    uint8_t out1 = vol;
    if (vol && mode == AUDIO_VOLUME_DIGITAL) {
        out1 = AUDIO_DEV_VOLUME_MAX;
    } else if (vol && mode == AUDIO_VOLUME_HYBRID) {
        if (vol <= 10u) out1 = 10u;
        else if (vol <= 20u) out1 = 20u;
        else out1 = AUDIO_DEV_VOLUME_MAX;
    }
    return (es8388_gain_t){ .out1 = out1, .dac = (uint8_t)(3u * (out1 - vol)) };
}

/* 左右增益寄存器相邻。切换到较高模拟增益前需确认两声道均已写入。 */
static int es8388_write_gain(es8388_t *dev, uint8_t left, uint8_t value)
{
    uint8_t actual;
    int ret = es8388_reg_write(dev, left, value);
    if (ret == ERR_OK) ret = es8388_reg_write(dev, left + 1u, value);
    for (uint8_t i = 0u; ret == ERR_OK && i < 2u; i++) {
        ret = es8388_reg_read(dev, left + i, &actual, ES8388_I2C_TIMEOUT_MS);
        if (ret == ERR_OK && actual != value) return ERR_HW;
    }
    return ret;
}

static int es8388_set_volume(audio_dev_base_t *base, uint8_t vol, audio_volume_mode_t mode)
{
    if (!base) return ERR_PARAM;
    if (vol > AUDIO_DEV_VOLUME_MAX || (unsigned)mode >= AUDIO_VOLUME_MODE_COUNT) return ERR_RANGE;
    es8388_t *dev = container_of(base, es8388_t, base);
    const uint8_t valid = dev->volume_valid;
    if (valid && dev->volume == vol && dev->volume_mode == mode) return ERR_OK;

    const es8388_gain_t prev = es8388_volume_gain(dev->volume, dev->volume_mode);
    const es8388_gain_t next = es8388_volume_gain(vol, mode);
    /* 快速跨段时（如 19→11→21），上次的慢斜坡可能尚未结束。
     * 即使衰减目标相同，升 OUT1 前也要在静音快斜坡下重新确认衰减。 */
    const uint8_t change_dac = !valid || prev.dac != next.dac ||
                               (next.out1 > prev.out1 && next.dac);
    const uint8_t mute = !valid || !vol || !dev->volume ||
                         (prev.out1 != next.out1 && change_dac);
    int ret;

    /* 普通单级调节无需中断播放。两级同时变化时先静音，先降增益再升增益。 */
    dev->volume_valid = 0u;
    if (mute && (!valid || dev->volume)) {
        ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
        if (ret != ERR_OK) goto fail;
    }
    /* 上次写入中断时不能信任缓存，先将两路 OUT1 降至最低再重新设置。 */
    if (!valid || next.out1 < prev.out1) {
        ret = es8388_write_gain(dev, ES8388_LOUT1_GAIN_REG, valid ? next.out1 : 0u);
        if (ret != ERR_OK) goto fail;
    }
    if (change_dac) {
        ret = es8388_write_gain(dev, ES8388_LDAC_VOL_REG, next.dac);
        if (ret != ERR_OK) goto fail;
    }
    if (next.out1 && (!valid || next.out1 > prev.out1)) {
        /* 静音期间使用快速斜坡，每 0.5 dB 需 4 个 LRCK，另留一个系统节拍。 */
        if (change_dac && next.dac) {
            const uint32_t rate = dev->sample_rate ? dev->sample_rate : ES8388_IDLE_RATE_HZ;
            os_svc_task_delay(1u + (4000u * next.dac + rate - 1u) / rate);
        }
        ret = es8388_write_gain(dev, ES8388_LOUT1_GAIN_REG, next.out1);
        if (ret != ERR_OK) goto fail;
    }
    if (mute && dev->enabled && vol) {
        ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, es8388_play_control(dev->sample_rate));
        if (ret != ERR_OK) goto fail;
    }
    dev->volume = vol;
    dev->volume_mode = mode;
    dev->volume_valid = 1u;
    return ERR_OK;

fail:
    (void)es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
    return ret;
}

/* ================================================================
 *  虚表函数 —— 播放控制
 * ================================================================ */

static void es8388_output_fault(es8388_t *dev)
{
    dev->power_state = ES8388_POWER_UNKNOWN;
    (void)es8388_reg_write(dev, ES8388_DAC_POWER, ES8388_DAC_OUT1_OFF);
    (void)bsp_i2s_play_end(dev->i2s_ch);
}

/* 仅在已验证过换钟的单速档进入静音保持。整机 STOP 仍走完整上下电。 */
int es8388_idle_clock(es8388_t *dev)
{
    if (!dev || dev->base.status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    int ret = os_svc_mutex_lock(dev->power_lock, OS_WAIT_FOREVER);
    if (ret != ERR_OK) return ret;
    uint32_t rate = dev->sample_rate ? dev->sample_rate : ES8388_IDLE_RATE_HZ;
    if (dev->enabled) ret = ERR_BUSY;
    else if (dev->power_state == ES8388_POWER_AWAKE) {
        if (rate != 44100u && rate != 48000u && rate != 32000u) {
            ret = ERR_NOT_SUPPORT;
        } else {
            ret = bsp_i2s_play_hold_mclk(dev->i2s_ch);
            if (ret == ERR_OK) {
                /* 即使低功耗写入失败，仍保持 PC7 高电平和静音，恢复时回读。 */
                dev->power_state = ES8388_POWER_HOLD;
                ret = es8388_dac_low_power(dev, 1u);
            } else if (ret != ERR_NOT_SUPPORT && ret != ERR_BUSY) {
                es8388_output_fault(dev);
            }
        }
    }
    os_svc_mutex_unlock(dev->power_lock);
    return ret;
}

/* 44.1/48 kHz 共用寄存器 0x18 的单速配置，可保留 DAC 数字域和 DLL 状态。 */
static int es8388_reclock_muted(es8388_t *dev, uint32_t old_rate)
{
    if (es8388_dac_rate_mode(old_rate) == es8388_dac_rate_mode(dev->sample_rate) &&
        bsp_i2s_play_is_running_at(dev->i2s_ch, old_rate, dev->bits)) {
        int ret = bsp_i2s_play_reclock(dev->i2s_ch, dev->sample_rate);
        if (ret == ERR_OK) os_svc_task_delay(ES8388_MCLK_SETTLE_MS);
        /* 只有不支持原位换钟才回退。已开始换钟后的故障交给上层处理。 */
        if (ret != ERR_NOT_SUPPORT) return ret;
    }
    return es8388_sync_dac(dev, 1u);
}

/* 持有 power_lock，前一会话已静音并排空。SD 和 USB 均在 config 阶段完成换钟。 */
static int es8388_prepare_clock(es8388_t *dev, uint32_t rate)
{
    const uint32_t old_rate = dev->sample_rate ? dev->sample_rate : ES8388_IDLE_RATE_HZ;

    /* 跨单双速仍由原有同步流程调整 DAC 速率；同档可直接恢复到新频率。 */
    if (dev->power_state == ES8388_POWER_HOLD &&
        es8388_dac_rate_mode(old_rate) != es8388_dac_rate_mode(rate)) {
        int ret = es8388_power(dev, ES8388_POWER_AWAKE);
        if (ret != ERR_OK) return ret;
    }
    dev->sample_rate = rate;
    if (dev->power_state != ES8388_POWER_AWAKE)
        return es8388_power(dev, ES8388_POWER_AWAKE);
    if (bsp_i2s_play_is_running_at(dev->i2s_ch, rate, dev->bits)) return ERR_OK;

    int ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
    if (ret != ERR_OK) return ret;
    ret = es8388_reclock_muted(dev, old_rate);
    if (ret != ERR_OK) return ret;
    return bsp_i2s_play_is_running_at(dev->i2s_ch, rate, dev->bits) ? ERR_OK : ERR_IO;
}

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

    int ret = os_svc_mutex_lock(dev->power_lock, OS_WAIT_FOREVER);
    if (ret != ERR_OK) return ret;
    if (dev->enabled) ret = ERR_BUSY;
    else {
        ret = es8388_prepare_clock(dev, cfg->sample_rate);
        if (ret != ERR_OK) es8388_output_fault(dev);
    }
    os_svc_mutex_unlock(dev->power_lock);
    return ret;
}

/* 停流时保持 I2S 和 OUT1，并等待 DMA 交还 PCM。 */
static int es8388_stream_enable(es8388_t *dev, uint8_t on)
{
    int ret;

    dev->enabled = 0u;
    ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3, ES8388_DAC_MUTED);
    if (!on) {
        int drain = bsp_i2s_play_wait(dev->i2s_ch, ES8388_DRAIN_MS);

        if (ret == ERR_OK) ret = drain;
        if (ret != ERR_OK) {
            /* 先停止 DMA，保证上层可以释放 PCM。 */
            es8388_output_fault(dev);
        }
        if (dev->power_state == ES8388_POWER_UNKNOWN) {
            int idle = es8388_power(dev, ES8388_POWER_AWAKE);
            if (ret == ERR_OK) ret = idle;
        }
        return ret;
    }
    if (ret != ERR_OK) return ret;
    if (!dev->sample_rate || !dev->volume_valid) return ERR_NOT_READY;
    if (dev->power_state == ES8388_POWER_AWAKE) {
        if (!bsp_i2s_play_is_running_at(dev->i2s_ch, dev->sample_rate, dev->bits))
            ret = es8388_sync_dac(dev, 1u);
    } else {
        ret = es8388_power(dev, ES8388_POWER_AWAKE);
    }
    if (ret == ERR_OK)
        ret = es8388_reg_write(dev, ES8388_DAC_CONTROL3,
                               dev->volume == 0u ? ES8388_DAC_MUTED : es8388_play_control(dev->sample_rate));
    if (ret != ERR_OK) {
        es8388_output_fault(dev);
        return ret;
    }
    dev->enabled = 1u;
    return ERR_OK;
}

static int es8388_enable(audio_dev_base_t *base, uint8_t on)
{
    if (!base) return ERR_PARAM;
    es8388_t *dev = container_of(base, es8388_t, base);
    int ret = os_svc_mutex_lock(dev->power_lock, OS_WAIT_FOREVER);
    if (ret != ERR_OK) return ret;
    ret = es8388_stream_enable(dev, on);
    os_svc_mutex_unlock(dev->power_lock);
    return ret;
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
    .set_output_effects  = es8388_set_output_effects,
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
    dev->i2c_ch       = i2c_ch;
    dev->i2s_ch       = i2s_ch;
    dev->addr         = addr;
    dev->sample_rate  = 0u;
    dev->bits         = 16u;
    dev->enabled      = 0u;
    dev->volume       = 0u;
    dev->volume_mode  = AUDIO_VOLUME_MODE_DEFAULT;
    dev->volume_valid = 0u;

    int ret = audio_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("%s created, i2s_ch=%u, addr=0x%02X", name, i2s_ch, addr);
    return ERR_OK;
}
