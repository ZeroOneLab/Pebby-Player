/**
 * @file    es8388.h
 * @brief   ES8388 音频编解码器驱动
 */

#ifndef ES8388_H
#define ES8388_H

#include "audio_dev.h"
#include "os_svc.h"

typedef struct {
    audio_dev_base_t base;
    uint8_t          i2c_ch;       /**< 逻辑 I2C 通道号，由板级配置绑定 */
    uint8_t          i2s_ch;       /**< 逻辑 I2S 通道号，由板级配置绑定 */
    uint8_t          addr;         /**< 7 位 I2C 地址（AD0=0 -> 0x10, AD0=1 -> 0x11） */
    uint32_t         sample_rate;  /**< 当前播放采样率  */
    uint8_t          bits;         /**< 当前播放位宽（16 位） */
    uint8_t          enabled;      /**< 播放会话已启用，独立于 OUT1 电源状态 */
    uint8_t          volume;       /**< 当前逻辑音量（0~30） */
    audio_volume_mode_t volume_mode; /**< 当前增益分配方式 */
    uint8_t          power_state;  /**< 编解码器电源状态，切换失败时待恢复 */
    uint8_t          volume_valid; /**< 两声道 OUT1、DAC 和静音状态均已写入 */
    os_mutex_handle_t power_lock;  /**< 串行化休眠和播放状态切换 */
} es8388_t;

/** 仅用于静音空闲。保留模拟通路和 DAC 状态，播放或配置时恢复零帧 DMA。 */
int es8388_idle_clock(es8388_t *dev);

/** 整机 Stop 前进入待机，唤醒后恢复静音待播。进入待机前须独占空闲设备。 */
int es8388_set_standby(es8388_t *dev, uint8_t standby);

/**
 * @brief   创建 ES8388 编解码器实例
 * @param   [out] dev:    实例指针
 * @param   [in]  name:   设备名称
 * @param   [in]  i2c_ch: 逻辑 I2C 通道号
 * @param   [in]  i2s_ch: 逻辑 I2S 通道号
 * @param   [in]  addr:   7 位 I2C 地址（0x10 或 0x11，由 AD0 引脚决定）
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效
 * @retval  ERR_FULL:   注册表已满
 */
int es8388_create(es8388_t *dev, const char *name,
                  uint8_t i2c_ch, uint8_t i2s_ch, uint8_t addr);

#endif
