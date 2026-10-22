/**
 * @file    es8388.h
 * @brief   ES8388 音频编解码器驱动
 */

#ifndef ES8388_H
#define ES8388_H

#include "audio_dev.h"

typedef struct {
    audio_dev_base_t base;
    uint8_t          i2c_ch;       /**< 逻辑 I2C 通道号，由板级配置绑定 */
    uint8_t          i2s_ch;       /**< 逻辑 I2S 通道号，由板级配置绑定 */
    uint8_t          addr;         /**< 7 位 I2C 地址（AD0=0 -> 0x10, AD0=1 -> 0x11） */
    uint32_t         sample_rate;  /**< 当前播放采样率  */
    uint8_t          bits;         /**< 当前播放位宽（16 位） */
    uint8_t          enabled;      /**< 输出已启用 */
    uint8_t          volume;       /**< 当前逻辑音量（0~33） */
} es8388_t;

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
