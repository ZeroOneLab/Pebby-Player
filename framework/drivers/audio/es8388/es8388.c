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
#include "board_config.h"
#include "error_code.h"

/* ================================================================
 *  可调参数
 * ================================================================ */

#define ES8388_I2C_TIMEOUT_MS       100u   /**< I2C 操作超时（ms）       */
#define ES8388_I2C_SPEED_KHZ        100u   /**< I2C 速率（kHz）          */
#define ES8388_RESET_DELAY_MS       100u   /**< 复位后等待时间（ms）     */

/* ================================================================
 *  私有辅助 —— I2C 寄存器访问
 * ================================================================ */

static int es8388_reg_write(es8388_t *dev, uint8_t reg, uint8_t val)
{
    if (!dev) return ERR_PARAM;

    swi2c_set_speed(dev->i2c_ch, ES8388_I2C_SPEED_KHZ);
    return swi2c_write_data(dev->i2c_ch, dev->addr, reg, &val, 1, ES8388_I2C_TIMEOUT_MS);
}

/* ================================================================
 *  虚表函数 —— 初始化 / 反初始化
 * ================================================================ */

static int es8388_init(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* I2S 由 BSP 层统一初始化（重复调用无副作用） */
    int ret = bsp_i2s_init(dev->i2s_ch);
    if (ret != ERR_OK) {
        LOG_E("%s i2s init failed: %d", base->name, ret);
        return ret;
    }

    static const struct {
        uint8_t reg;
        uint8_t val;
    } init_seq[] = {
        {0x00, 0x80},  /**< 软复位：写入复位                                */
        {0x00, 0x00},  /**< 软复位：清除 → 所有寄存器恢复默认               */
        {0x19, 0x04},  /**< DAC 初始静音，防止启动爆音                      */
        {0x01, 0x50},  /**< 时钟管理：标准配置                              */
        {0x02, 0x00},  /**< 全局上电：全部模块使能                          */
        {0x08, 0x00},  /**< I2S Slave 模式，MCLK 不分频                     */
        {0x04, 0xC0},  /**< DAC 电源初始关断（enable 时开启）               */
        {0x00, 0x06},  /**< Playback Only 模式 + VMID 上电（无需录音/输入） */
        {0x17, 0x18},  /**< DAC 数据格式：16-bit I2S                        */
        {0x18, 0x02},  /**< DAC 采样率：Single Speed, MCLK/LRCK = 256fs     */
        {0x26, 0x00},  /**< DAC 输入源：I2S 串行数字音频                    */
        {0x27, 0x80},  /**< 左声道 Mixer：仅 DAC → Mixer, 0dB（模拟输入全关断） */
        {0x2A, 0x80},  /**< 右声道 Mixer：仅 DAC → Mixer, 0dB               */
        {0x2B, 0x80},  /**< ADC/DAC 共用 LRCK               */
        {0x2D, 0x00},  /**< VROI 清零                       */
        {0x1A, 0x00},  /**< 左声道 DAC 数字音量：0dB        */
        {0x1B, 0x00},  /**< 右声道 DAC 数字音量：0dB        */
        {0x2E, 0x00},  /**< LOUT1 输出音量：0dB             */
        {0x2F, 0x00},  /**< ROUT1 输出音量：0dB             */
        {0x30, 0x00},  /**< LOUT2 输出：关断（不使用）      */
        {0x31, 0x00},  /**< ROUT2 输出：关断（不使用）      */
        {0x03, 0xFF},  /**< ADC 全部关断（不录音）          */
        {0x04, 0x3C},  /**< DAC 输出使能：LOUT1 + ROUT1     */
    };

    /* 软复位（前 2 条） */
    ret = es8388_reg_write(dev, init_seq[0].reg, init_seq[0].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        return ERR_IO;
    }
    ret = es8388_reg_write(dev, init_seq[1].reg, init_seq[1].val);
    if (ret) {
        LOG_E("%s reset failed: %d", base->name, ret);
        return ERR_IO;
    }
    os_svc_task_delay(ES8388_RESET_DELAY_MS);

    for (size_t i = 2; i < ARRAY_SIZE(init_seq); i++) {
        ret = es8388_reg_write(dev, init_seq[i].reg, init_seq[i].val);
        if (ret) {
            LOG_E("%s init fail @ reg 0x%02X: %d", base->name, init_seq[i].reg, ret);
            return ERR_IO;
        }
    }

    base->status = AUDIO_DEV_STAT_READY;
    LOG_I("%s initialized", base->name);
    return ERR_OK;
}

static int es8388_deinit(audio_dev_base_t *base)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    /* 静音 → 关断输出 → 全局掉电 */
    es8388_reg_write(dev, 0x19, 0x04);
    es8388_reg_write(dev, 0x04, 0xC0);

    int ret = es8388_reg_write(dev, 0x00, 0x80);
    if (ret) return ERR_IO;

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

    if (vol > 33) return ERR_RANGE;

    int ret;
    ret = es8388_reg_write(dev, 0x2E, vol);
    if (ret) return ERR_IO;
    ret = es8388_reg_write(dev, 0x2F, vol);
    if (ret) return ERR_IO;

    LOG_D("%s volume: %u/33", base->name, vol);
    return ERR_OK;
}

/* ================================================================
 *  虚表函数 —— 播放控制
 * ================================================================ */

static int es8388_config(audio_dev_base_t *base, const audio_dev_config_t *cfg)
{
    if (!base || !cfg) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);

    dev->sample_rate = cfg->sample_rate;
    dev->bits        = cfg->bits;

    uint8_t dac_fmt = (cfg->bits <= 16) ? 0x18 : 0x38;

    int ret = es8388_reg_write(dev, 0x17, dac_fmt);
    if (ret) return ERR_IO;

    return ERR_OK;
}

/* enable: DAC 上电 → I2S 启动 → 解除静音 */
/* disable: 静音 → I2S 停止 → DAC 关断    */
static int es8388_enable(audio_dev_base_t *base, uint8_t on)
{
    if (!base) return ERR_PARAM;

    es8388_t *dev = container_of(base, es8388_t, base);
    int ret;

    if (on) {
        es8388_reg_write(dev, 0x04, 0x3C);
        bsp_i2s_play_end(dev->i2s_ch);
        ret = bsp_i2s_play_begin(dev->i2s_ch, dev->sample_rate, dev->bits);
        if (ret) return ret;
        es8388_reg_write(dev, 0x19, 0x00);
        return ERR_OK;
    }

    es8388_reg_write(dev, 0x19, 0x04);
    bsp_i2s_play_end(dev->i2s_ch);
    es8388_reg_write(dev, 0x04, 0xC0);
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

static const audio_dev_ops_t s_es8388_ops = {
    .init       = es8388_init,
    .deinit     = es8388_deinit,
    .config     = es8388_config,
    .enable     = es8388_enable,
    .set_volume = es8388_set_volume,
    .write      = es8388_write,
    .read       = es8388_read,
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
    dev->i2c_ch     = i2c_ch;
    dev->i2s_ch      = i2s_ch;
    dev->addr        = addr;
    dev->sample_rate = 0;

    int ret = audio_dev_registry_add(&dev->base);
    if (ret != ERR_OK) {
        LOG_E("registry add '%s' failed: %d", name, ret);
        return ret;
    }
    LOG_I("%s created, i2s_ch=%u, addr=0x%02X", name, i2s_ch, addr);
    return ERR_OK;
}
