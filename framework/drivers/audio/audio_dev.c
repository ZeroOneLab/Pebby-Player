/**
 * @file    audio_dev.c
 * @brief   音频设备驱动抽象层实现 —— 虚表转发 + 参数校验
 */

#include "audio_dev.h"

#include <string.h>

#define LOG_TAG "audio_dev"

#include "log_svc.h"
#include "error_code.h"

/* 等待输出完成：由设备实现管理异步传输生命周期 */
int audio_dev_drain(audio_dev_base_t *dev, uint32_t timeout_ms)
{
    if (!dev || !dev->ops) return ERR_PARAM;
    if (!dev->ops->drain) return ERR_NOT_SUPPORT;
    if (dev->status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    return dev->ops->drain(dev, timeout_ms);
}

/* 立体声增强为可选能力，不支持的设备保持明确错误语义。 */
int audio_dev_set_stereo_strength(audio_dev_base_t *dev, uint8_t strength)
{
    if (!dev || !dev->ops) return ERR_PARAM;
    if (strength > AUDIO_DEV_STEREO_STRENGTH_MAX) return ERR_RANGE;
    if (!dev->ops->set_stereo_strength) return ERR_NOT_SUPPORT;
    if (dev->status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    return dev->ops->set_stereo_strength(dev, strength);
}

int audio_dev_set_output_effects(audio_dev_base_t *dev, const audio_dev_output_effects_t *effects)
{
    if (!dev || !dev->ops || !effects) return ERR_PARAM;
    if (effects->stereo_strength > AUDIO_DEV_STEREO_STRENGTH_MAX ||
        effects->channel_mode > AUDIO_DEV_CHANNEL_MASK) return ERR_RANGE;
    if (!dev->ops->set_output_effects) {
        if (effects->channel_mode) return ERR_NOT_SUPPORT;
        return audio_dev_set_stereo_strength(dev, effects->stereo_strength);
    }
    if (dev->status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    return dev->ops->set_output_effects(dev, effects);
}

/* 初始化音频设备：校验参数 → 转发到驱动层 init */
int audio_dev_init(audio_dev_base_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->init) return ERR_PARAM;
    return dev->ops->init(dev);
}

/* 反初始化音频设备：校验状态 → 转发到驱动层 deinit */
int audio_dev_deinit(audio_dev_base_t *dev)
{
    if (!dev || !dev->ops || !dev->ops->deinit) return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)    return ERR_NOT_READY;
    return dev->ops->deinit(dev);
}

/* 配置音频参数：校验状态与参数 → 转发到驱动层 config */
int audio_dev_config(audio_dev_base_t *dev, const audio_dev_config_t *cfg)
{
    if (!dev || !dev->ops || !dev->ops->config) return ERR_PARAM;
    if (!cfg)                                    return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)     return ERR_NOT_READY;
    return dev->ops->config(dev, cfg);
}

/* 启动/停止播放硬件：校验状态 → 转发到驱动层 enable */
int audio_dev_enable(audio_dev_base_t *dev, uint8_t on)
{
    if (!dev || !dev->ops || !dev->ops->enable) return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)    return ERR_NOT_READY;
    return dev->ops->enable(dev, on);
}

/* 设置音量：状态校验 → 转发到驱动层（范围校验由驱动实现） */
int audio_dev_set_volume(audio_dev_base_t *dev, uint8_t vol, audio_volume_mode_t mode)
{
    if (!dev || !dev->ops || !dev->ops->set_volume) return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)         return ERR_NOT_READY;
    return dev->ops->set_volume(dev, vol, mode);
}

/* 提交 PCM，异步输出在消费结束前保留缓冲引用。 */
int audio_dev_write(audio_dev_base_t *dev, const uint8_t *data, uint32_t len)
{
    if (!dev || !dev->ops || !dev->ops->write) return ERR_PARAM;
    if (!data || !len)                           return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)    return ERR_NOT_READY;
    return dev->ops->write(dev, data, len);
}

/* 等待输出释放调用方下一次循环使用的 PCM。 */
int audio_dev_wait_writable(audio_dev_base_t *dev, uint8_t buffer_count, uint32_t timeout_ms)
{
    if (!dev || !dev->ops || buffer_count < 1u || buffer_count > 2u) return ERR_PARAM;
    if (!dev->ops->wait_writable) return ERR_NOT_SUPPORT;
    if (dev->status != AUDIO_DEV_STAT_READY) return ERR_NOT_READY;
    return dev->ops->wait_writable(dev, buffer_count, timeout_ms);
}

/* 读取 PCM 数据：校验状态与参数 → 转发到驱动层 read */
int audio_dev_read(audio_dev_base_t *dev, uint8_t *data, uint32_t len)
{
    if (!dev || !dev->ops || !dev->ops->read) return ERR_PARAM;
    if (!data)                                 return ERR_PARAM;
    if (dev->status != AUDIO_DEV_STAT_READY)   return ERR_NOT_READY;
    return dev->ops->read(dev, data, len);
}

/* 获取设备描述信息：返回只读指针 */
const audio_dev_info_t *audio_dev_get_info(audio_dev_base_t *dev)
{
    if (!dev) return NULL;
    return &dev->info;
}

/* ================================================================
 *  设备注册表
 * ================================================================ */

#define AUDIO_DEV_REGISTRY_MAX  2

static audio_dev_base_t *s_registry[AUDIO_DEV_REGISTRY_MAX];
static uint8_t            s_registry_cnt;

int audio_dev_registry_add(audio_dev_base_t *dev)
{
    if (!dev)
        return ERR_PARAM;

    if (s_registry_cnt >= AUDIO_DEV_REGISTRY_MAX)
        return ERR_FULL;

    s_registry[s_registry_cnt++] = dev;
    return ERR_OK;
}

audio_dev_base_t* audio_dev_registry_find(const char *name)
{
    if (!name) return NULL;
    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

int audio_dev_registry_remove(const char *name)
{
    if (!name)
        return ERR_PARAM;

    for (uint8_t i = 0; i < s_registry_cnt; i++) {
        if (s_registry[i]->name && strcmp(s_registry[i]->name, name) == 0) {
            s_registry[i] = s_registry[--s_registry_cnt];
            return ERR_OK;
        }
    }
    return ERR_NOT_FOUND;
}

uint8_t audio_dev_registry_get_count(void)
{
    return s_registry_cnt;
}

audio_dev_base_t* audio_dev_registry_get_by_index(uint8_t index)
{
    if (index >= s_registry_cnt)
        return NULL;
    return s_registry[index];
}
