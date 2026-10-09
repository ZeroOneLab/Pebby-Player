#ifndef AUDIO_CODEC_H
#define AUDIO_CODEC_H

#include <stdint.h>

/**
 * @file    audio_codec.h
 * @brief   音频编解码器操作接口——每个格式实现一份
 */

/* ================================================================
 *  格式枚举
 * ================================================================ */

typedef enum {
    AUDIO_FORMAT_AUTO = 0,  /**< 自动探测（按注册表顺序） */
    AUDIO_FORMAT_MP3  = 1,  /**< MPEG1/2/2.5 Layer 3    */
    AUDIO_FORMAT_WAV  = 2,  /**< RIFF WAVE PCM          */
    AUDIO_FORMAT_PCM  = 3,  /**< 裸 PCM 直通            */
    AUDIO_FORMAT_COUNT
} audio_format_t;

/* ================================================================
 *  数据源回调（App 层注入）
 * ================================================================ */

/** @brief Seek 基准点 */
typedef enum {
    AUDIO_SEEK_SET = 0,  /**< 文件开头 */
    AUDIO_SEEK_CUR = 1,  /**< 当前位置 */
    AUDIO_SEEK_END = 2,  /**< 文件末尾 */
} audio_seek_whence_t;

/**
 * @brief   读取数据
 * @param   ud:   用户上下文
 * @param   buf:  输出缓冲区
 * @param   want: 期望读取字节数
 * @param   got:  实际读取字节数
 * @retval  ERR_OK       成功（*got 指示实际字节数，0=EOF）
 * @retval  ERR_IO       I/O 错误
 */
typedef int (*audio_read_fn_t)(void *ud, uint8_t *buf, uint32_t want, uint32_t *got);

/**
 * @brief   定位数据
 * @param   ud:     用户上下文
 * @param   offset: 偏移量（可为负）
 * @param   whence: 基准点
 * @retval  >=0          绝对位置（字节偏移）
 * @retval  ERR_IO       错误或不支持
 */
typedef int (*audio_seek_fn_t)(void *ud, int32_t offset, audio_seek_whence_t whence);

/* ================================================================
 *  元数据（Prepare 阶段填充，播放期间只读）
 * ================================================================ */

typedef struct {
    char     title[64];          /**< 歌曲名                    */
    char     artist[64];         /**< 艺术家                    */
    char     album[64];          /**< 专辑                      */
    uint32_t sample_rate;        /**< 采样率（Hz）              */
    uint8_t  num_channels;       /**< 声道数 1/2                */
    uint8_t  bits_per_sample;    /**< 位宽 16/24                */
    uint32_t bitrate_nominal;    /**< 标称码率（bps）           */
    uint32_t duration_ms;        /**< 总时长（毫秒）            */
    audio_format_t format;       /**< 编码格式                   */
    uint8_t  vbr;                /**< 0=CBR, 1=VBR              */
} audio_meta_t;

/* ================================================================
 *  Codec 操作虚表
 * ================================================================ */

typedef struct audio_codec_ops {
    /**
     * @brief   快速探测：判断数据源是否为本格式
     * @param   read: 读取回调
     * @param   seek: 定位回调（用于探测后恢复位置）
     * @param   ud:   用户上下文
     * @retval  >0           匹配置信度（越大越可信）
     * @retval  0            不匹配
     * @retval  ERR_IO       I/O 错误
     * @note    读 ≤16 字节魔数后 seek(0, SET) 恢复位置。
     *          若无 seek，需显式指定格式，不走 AUTO 探测。
     */
    int (*probe)(audio_read_fn_t read, audio_seek_fn_t seek, void *ud);

    /**
     * @brief   提取元数据：解析标签头 → 填充 info
     * @param   read: 读取回调
     * @param   seek: 定位回调
     * @param   ud:   用户上下文
     * @param   info: 输出元数据
     * @retval  ERR_OK             成功
     * @retval  ERR_IO             I/O 错误
     * @retval  ERR_FRAME           帧格式错误
     * @retval  ERR_NO_MEM          内存不足
     * @retval  ERR_NOT_SUPPORT     格式不支持
     * @note    完成后 read 指针应在数据起始处，为解码准备。
     */
    int (*extract_info)(audio_read_fn_t read, audio_seek_fn_t seek,
                        void *ud, audio_meta_t *info);

    /**
     * @brief   初始化解码上下文（创建内部缓冲区等资源）
     * @param   info: 元数据（用于初始化内部状态）
     * @retval  非NULL          上下文指针
     * @retval  NULL            资源不足
     * @note    返回的 ctx 首字段为 ops 回指指针。
     *          缓冲区内嵌为结构体数组字段，由 deinit 统一释放。
     */
    void *(*init)(const audio_meta_t *info);

    /**
     * @brief   解码一帧
     * @param   ctx:       解码上下文
     * @param   read:      读取回调
     * @param   ud:        用户上下文
     * @param   pcm_out:   输出 PCM 数据指针（指向 ctx 内部缓冲）
     * @param   pcm_bytes: 输出 PCM 字节数
     * @param   samples:   输出每声道采样数（用于进度计算）
     * @retval  1              解码一帧
     * @retval  0              EOF（文件结束）
     * @retval  ERR_IO         I/O 错误
     */
    int (*decode_frame)(void *ctx, audio_read_fn_t read, void *ud,
                        uint8_t **pcm_out, uint32_t *pcm_bytes,
                        uint32_t *samples);

    /**
     * @brief   反初始化解码上下文（释放 init 中创建的所有资源）
     * @param   ctx: 解码上下文
     */
    void (*deinit)(void *ctx);

} audio_codec_ops_t;

#endif /* AUDIO_CODEC_H */
