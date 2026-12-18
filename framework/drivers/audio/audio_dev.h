/**
 * @file    audio_dev.h
 * @brief   音频设备驱动抽象层
 *
 * 设计模式：
 *   - audio_dev_base_t 基类 + audio_dev_ops_t 虚表 → 统一接口
 *   - 具体编解码器通过 xxx_create() 填充基类并登记
 *   - 应用层通过 audio_dev_base_t* 操作，不依赖具体芯片
 *   - 芯片不支持的音频能力返回 ERR_NOT_SUPPORT
 */

#ifndef AUDIO_DEV_H
#define AUDIO_DEV_H

#include <stdint.h>

#include "common.h"

/** @brief 0 静音，1~30 每档 1.5 dB，30 为 0 dB。 */
#define AUDIO_DEV_VOLUME_MAX  30u

/* 编号写入参数区，保持已保存的模式兼容。 */
typedef enum {
    AUDIO_VOLUME_ANALOG = 0,
    AUDIO_VOLUME_DIGITAL = 1,
    AUDIO_VOLUME_HYBRID = 2,
    AUDIO_VOLUME_MODE_COUNT
} audio_volume_mode_t;

#define AUDIO_VOLUME_MODE_DEFAULT  AUDIO_VOLUME_HYBRID

/** @brief 立体声增强等级上限；0 关闭，7 最强，步长 1。 */
#define AUDIO_DEV_STEREO_STRENGTH_MAX  7u

#define AUDIO_DEV_CHANNEL_MONO  (1u << 0)
#define AUDIO_DEV_CHANNEL_SWAP  (1u << 1)
#define AUDIO_DEV_CHANNEL_MASK  (AUDIO_DEV_CHANNEL_MONO | AUDIO_DEV_CHANNEL_SWAP)

/* ================================================================
 *  前置声明
 * ================================================================ */
typedef struct audio_dev_base audio_dev_base_t;

/* ================================================================
 *  枚举
 * ================================================================ */

/** @brief 音频设备状态 */
typedef enum {
    AUDIO_DEV_STAT_UNINITED = 0, /**< 未初始化 */
    AUDIO_DEV_STAT_READY    = 1, /**< 就绪     */
    AUDIO_DEV_STAT_ERROR    = 2, /**< 异常     */
} audio_dev_status_t;

/* ================================================================
 *  类型定义
 * ================================================================ */

/** @brief 音频播放参数（每首歌可能不同） */
typedef struct audio_dev_config {
    uint32_t sample_rate;  /**< 采样率（Hz） */
    uint8_t  bits;         /**< 位宽 16/24  */
    uint8_t  channels;     /**< 声道数 1/2  */
} audio_dev_config_t;

typedef struct {
    uint8_t stereo_strength;
    uint8_t channel_mode;  /**< AUDIO_DEV_CHANNEL_* 标志，可以组合。 */
} audio_dev_output_effects_t;

/** @brief 音频设备描述信息（只读） */
typedef struct audio_dev_info {
    const char *vendor;  /**< 厂商名称                      */
    const char *model;   /**< 型号                          */
    const char *type;    /**< 类型："dac" / "adc" / "codec" */
} audio_dev_info_t;

/**
 * @brief 虚表——音频设备操作。
 *
 * 所有函数均须实现。未提供的录音等可选能力返回 ERR_NOT_SUPPORT。
 * 播放链路使用 wait_writable/write/drain 管理 PCM 所有权；同步输出可立即完成等待。
 * 逻辑音量由具体驱动映射为寄存器刻度，上层不使用芯片寄存器值。
 */
typedef struct audio_dev_ops {
    int (*init)      (audio_dev_base_t *dev);                             /**< 初始化（上电 + 默认寄存器配置）               */
    int (*deinit)    (audio_dev_base_t *dev);                             /**< 反初始化（下电省电）                          */
    int (*config)    (audio_dev_base_t *dev, const audio_dev_config_t *cfg);  /**< 配置音频参数（每首歌调用）                    */
    int (*enable)    (audio_dev_base_t *dev, uint8_t on);                 /**< 启动/停止播放硬件（1=启动, 0=停止）           */
    int (*set_volume)(audio_dev_base_t *dev, uint8_t vol, audio_volume_mode_t mode); /**< 档位与调节方式 */
    int (*write)     (audio_dev_base_t *dev, const uint8_t *data, uint32_t len); /**< 写入 PCM 数据（播放）                 */
    int (*read)      (audio_dev_base_t *dev, uint8_t *data, uint32_t len);      /**< 读取 PCM 数据（录音）。仅 DAC 返回 ERR_NOT_SUPPORT */
    int (*drain)     (audio_dev_base_t *dev, uint32_t timeout_ms);             /**< 等待已提交的 PCM 发送完成 */
    int (*set_stereo_strength)(audio_dev_base_t *dev, uint8_t strength);      /**< 可选：硬件立体声增强；NULL 表示不支持 */
    int (*wait_writable)(audio_dev_base_t *dev, uint8_t buffer_count,
                         uint32_t timeout_ms);                             /**< 等待调用方的下一块 PCM 可改写 */
    int (*set_output_effects)(audio_dev_base_t *dev, const audio_dev_output_effects_t *effects);
} audio_dev_ops_t;

/** @brief 基类——所有音频设备的公共字段 */
struct audio_dev_base {
    const char          *name;    /**< 设备名称            */
    const audio_dev_ops_t *ops;   /**< 虚表指针            */
    audio_dev_status_t   status;  /**< 当前状态            */
    audio_dev_info_t     info;    /**< 设备描述信息（只读）  */
};

/* ================================================================
 *  核心 API —— dispatch 层，虚表转发 + 参数校验
 * ================================================================ */

/**
 * @brief   设置硬件立体声增强，不改变音量和播放状态
 * @param   [in] dev: 已初始化的音频设备
 * @param   [in] strength: 增强等级，0 关闭，1~7 逐级增强；不是 dB
 * @retval  ERR_OK 已应用；ERR_NOT_SUPPORT 不支持；ERR_RANGE 等级越界
 * @retval  ERR_PARAM 参数无效；ERR_NOT_READY 未初始化；其他为设备错误
 * @note    与设备配置、音量、启停串行调用；不能从 ISR 调用。
 */
int audio_dev_set_stereo_strength(audio_dev_base_t *dev, uint8_t strength);

/** @brief 由输出任务串行更新立体声增强与硬件声道设置。 */
int audio_dev_set_output_effects(audio_dev_base_t *dev, const audio_dev_output_effects_t *effects);

/**
 * @brief   初始化音频设备（上电 + 默认寄存器配置）
 * @param   [in] dev: 音频设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev/ops 无效）
 * @retval  其他负值:   驱动 init 返回的错误
 */
int audio_dev_init(audio_dev_base_t *dev);

/**
 * @brief   反初始化音频设备（下电省电）
 * @param   [in] dev: 音频设备指针
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（dev/ops 无效）
 * @retval  ERR_NOT_READY: 设备未就绪
 * @retval  其他负值:     驱动 deinit 返回的错误
 */
int audio_dev_deinit(audio_dev_base_t *dev);

/**
 * @brief   配置音频参数（每首歌调用）
 * @param   [in] dev: 音频设备指针
 * @param   [in] cfg: 音频参数配置
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（dev/ops/cfg 无效）
 * @retval  ERR_NOT_READY: 设备未就绪
 * @retval  其他负值:     驱动 config 返回的错误
 */
int audio_dev_config(audio_dev_base_t *dev, const audio_dev_config_t *cfg);

/**
 * @brief   等待已提交的音频输出完成
 * @param   [in] dev: 音频设备
 * @param   [in] timeout_ms: 最大等待时间（毫秒）
 * @retval  ERR_OK       输出已完成
 * @retval  ERR_PARAM    设备为空
 * @retval  ERR_NOT_SUPPORT 设备不支持等待
 * @retval  ERR_TIMEOUT  等待超时
 * @note    成功后不再读取已提交的 PCM，调用方可以修改或释放缓冲。
 *          同步驱动应返回 ERR_OK；超时或不支持时不能假定 DMA 已停止。
 */
int audio_dev_drain(audio_dev_base_t *dev, uint32_t timeout_ms);

/**
 * @brief   启动/停止播放硬件
 * @param   [in] dev: 音频设备指针
 * @param   [in] on:  1=启动 0=停止
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（dev/ops 无效）
 * @retval  ERR_NOT_READY: 设备未就绪
 * @retval  其他负值:     驱动 enable 返回的错误
 * @note    关闭成功后不得继续读取此前提交的 PCM；关闭失败不代表缓冲已释放。
 */
int audio_dev_enable(audio_dev_base_t *dev, uint8_t on);

/**
 * @brief   设置播放音量
 * @param   [in] dev: 音频设备指针
 * @param   [in] vol: 音量（0=静音, 30=最大）
 * @param   [in] mode: 音量调节方式
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（dev/ops 无效）
 * @retval  ERR_NOT_READY: 设备未就绪
 * @retval  其他负值:     驱动 set_volume 返回的错误
 */
int audio_dev_set_volume(audio_dev_base_t *dev, uint8_t vol, audio_volume_mode_t mode);

/**
 * @brief   提交一块 PCM 到输出队列
 * @param   [in] dev:  音频设备指针
 * @param   [in] data: PCM 数据，格式由 config 确定
 * @param   [in] len:  数据长度（字节）
 * @retval  ERR_OK        已接受，缓冲可能仍被异步引用
 * @retval  ERR_PARAM     设备、缓冲或长度无效
 * @retval  ERR_NOT_READY 设备未就绪
 * @retval  ERR_BUSY      输出队列已满
 * @retval  ERR_IO        输出设备错误
 * @note    单一生产者按固定顺序循环使用 1 或 2 块 PCM。改写下一块前必须调用
 *          wait_writable；write 成功不释放上一块，最多同时引用两块 PCM。
 *          drain 或关闭成功后释放全部引用，失败不能据此复用缓冲。
 */
int audio_dev_write(audio_dev_base_t *dev, const uint8_t *data, uint32_t len);

/**
 * @brief   等待调用方的下一块 PCM 可改写
 * @param   [in] dev:          音频设备
 * @param   [in] buffer_count: 循环使用的 PCM 缓冲数量，取 1 或 2
 * @param   [in] timeout_ms:   最大等待时间（毫秒）
 * @retval  ERR_OK            下一块 PCM 已释放
 * @retval  ERR_PARAM         设备或缓冲数量无效
 * @retval  ERR_NOT_READY     设备未就绪
 * @retval  ERR_NOT_SUPPORT   设备未实现播放等待
 * @retval  ERR_TIMEOUT       等待超时
 * @retval  ERR_IO            输出设备错误
 * @note    buffer_count 为 1 时等待全部输出结束；为 2 时允许仍持有最近提交的一块。
 *          仅限任务上下文，与 write、drain 和启停由同一生产者串行调用。
 */
int audio_dev_wait_writable(audio_dev_base_t *dev, uint8_t buffer_count, uint32_t timeout_ms);

/**
 * @brief   读取 PCM 数据（录音）
 * @param   [in]  dev:  音频设备指针
 * @param   [out] data: PCM 数据缓冲
 * @param   [in]  len:  期望读取长度
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（dev/ops/data 无效）
 * @retval  ERR_NOT_READY: 设备未就绪
 * @retval  ERR_NOT_SUPPORT: 设备不支持录音
 * @retval  其他负值:     驱动 read 返回的错误
 */
int audio_dev_read(audio_dev_base_t *dev, uint8_t *data, uint32_t len);

/**
 * @brief   获取设备描述信息
 * @param   [in] dev:  设备句柄
 * @retval  非 NULL:  只读信息指针
 * @retval  NULL:     dev 为 NULL
 */
const audio_dev_info_t *audio_dev_get_info(audio_dev_base_t *dev);

/* ================================================================
 *  设备注册表（增/删/查/遍历）
 * ================================================================ */

/**
 * @brief   注册音频设备到全局注册表
 * @param   [in] dev: 音频设备指针
 * @retval  ERR_OK:     成功
 * @retval  ERR_PARAM:  参数无效（dev 为空）
 * @retval  ERR_FULL:   注册表已满
 */
int audio_dev_registry_add(audio_dev_base_t *dev);

/**
 * @brief   按名称移除音频设备
 * @param   [in] name: 设备名称
 * @retval  ERR_OK:       成功
 * @retval  ERR_PARAM:    参数无效（name 为空）
 * @retval  ERR_NOT_FOUND: 未找到该设备
 */
int audio_dev_registry_remove(const char *name);

/**
 * @brief   获取已注册设备数量
 * @param   无
 * @retval  已注册设备数量
 */
uint8_t audio_dev_registry_get_count(void);

/**
 * @brief   按名称查找音频设备
 * @param   [in] name: 设备名称
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     未找到
 */
audio_dev_base_t* audio_dev_registry_find(const char *name);

/**
 * @brief   按索引获取音频设备
 * @param   [in] index: 索引（0-based）
 * @retval  非 NULL:   设备指针
 * @retval  NULL:     索引越界
 */
audio_dev_base_t* audio_dev_registry_get_by_index(uint8_t index);

#endif
