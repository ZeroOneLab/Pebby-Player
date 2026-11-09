/**
 * @file    flac_dec.h
 * @brief   FLAC 帧解码器（16-bit，≤2 声道）——无动态内存、无浮点
 *
 * 本文件只负责"FLAC 位流 → 16-bit 立体声 PCM"，不涉及文件、FatFs、
 * 元数据或播放业务；容器解析与播放调度在 audio_dec_flac.c 中完成。
 *
 * 内存约定（重要）：
 *   flac_frame_decode() 只要求一块 4*max_frames 字节的 PCM 缓冲。
 *   解码时把 [bs, 2*bs) 这一段的 int16 空间临时当作"通道 0"平面缓冲，
 *   通道 1 解码时再逐样本与通道 0 交织回 [0, 2*bs)。
 *   因此调用方不需要额外的通道缓冲，代价是解码期间 PCM 缓冲内容不完整。
 *
 * 许可：本实现参考 FFmpeg 的 FLAC 解码器（LGPL-2.1+）与 FLAC 格式规范，
 *       按 LGPL-2.1+ 分发；详见同目录 LICENSE。
 */

#ifndef FLAC_DEC_H
#define FLAC_DEC_H

#include <stdint.h>

/* ================================================================
 *  返回码
 * ================================================================ */

#define FLAC_OK                 0
#define FLAC_ERR_DATA         (-1)  /**< 位流损坏、截断或不是 FLAC 帧 */
#define FLAC_ERR_PARAM        (-2)  /**< 参数非法（缓冲不足等）       */
#define FLAC_ERR_UNSUPPORT    (-3)  /**< 超出自持范围（位宽/块长等）  */

/* ================================================================
 *  上限
 * ================================================================ */

#define FLAC_MAX_BLOCK        4608u /**< 支持的最大块长（48kHz 默认） */
#define FLAC_MAX_CHANNELS     2u
#define FLAC_MAX_LPC_ORDER    32u
#define FLAC_MAX_CH0_HI_BYTES (FLAC_MAX_BLOCK / 8u)

/* ================================================================
 *  STREAMINFO 与帧头
 * ================================================================ */

/** @brief STREAMINFO 中的流参数 */
typedef struct {
    uint16_t min_blocksize;
    uint16_t max_blocksize;
    uint32_t min_framesize;
    uint32_t max_framesize;
    uint32_t sample_rate;
    uint8_t  channels;           /**< 1 / 2                        */
    uint8_t  bps;                /**< 位宽，本解码器只接受 16      */
    uint8_t  variable_blocksize; /**< 1=变块长流                   */
    uint64_t total_samples;
} flac_stream_t;

/** @brief 单个帧头解析结果 */
typedef struct {
    uint32_t blocksize;      /**< 本帧采样数                     */
    uint32_t sample_rate;
    uint32_t header_bytes;   /**< 帧头字节数（含 CRC8）          */
    uint32_t frame_bytes;    /**< 整帧字节数（解码后才有值）     */
    uint64_t number;         /**< 帧号或起始采样号（按帧头策略） */
    uint64_t start_sample;   /**< 本帧第一个采样的绝对位置       */
    uint8_t  channels;
    uint8_t  assignment;     /**< 0..7 独立，8 L/S，9 R/S，10 M/S */
    uint8_t  bps;
    uint8_t  variable;       /**< 1=变块长（帧头存采样号）       */
} flac_frame_info_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   解析 STREAMINFO（34 字节裸数据）
 * @param   [in]  data: 指向 STREAMINFO 块内容
 * @param   [out] st:   输出流参数
 * @retval  FLAC_OK / FLAC_ERR_PARAM
 */
int flac_streaminfo_parse(const uint8_t *data, flac_stream_t *st);

/**
 * @brief   解析一帧的帧头（含 CRC8 校验）
 * @param   [in]  st:  流参数（用于补全继承字段）
 * @param   [in]  p:   帧起始位置（必须指向同步字）
 * @param   [in]  len: 可用字节数
 * @param   [out] fi:  输出帧信息
 * @retval  FLAC_OK / FLAC_ERR_DATA
 * @note    p[0]/p[1] 已由调用方确认是 0xFFF8..0xFFFB 时最快。
 */
int flac_frame_parse(const flac_stream_t *st, const uint8_t *p, uint32_t len,
                     flac_frame_info_t *fi);

/**
 * @brief   解码一帧为 16-bit 立体声 PCM
 * @param   [in]  st:         流参数
 * @param   [in]  p:          帧起始位置
 * @param   [in]  len:        可用字节数
 * @param   [out] pcm:        PCM 缓冲，至少 4*max_frames 字节；
 *                            解码期间 [bs, 2*bs) 段被当作通道 0 暂存
 * @param   [in]  max_frames: PCM 缓冲可容纳的帧数（= 最大块长）
 * @param   [out] ch0_hi:     通道 0 高位位图，max_frames/8 字节；
 *                            right-side 帧用到，其他帧不写入
 * @param   [out] fi:         帧信息（frame_bytes 由本函数填）
 * @retval  FLAC_OK           成功
 * @retval  FLAC_ERR_DATA     位流错误
 * @retval  FLAC_ERR_PARAM    参数或缓冲不足
 * @note    单声道输出会复制成双声道；调用方保证 max_frames 不超过
 *          FLAC_MAX_BLOCK。
 */
int flac_frame_decode(const flac_stream_t *st, const uint8_t *p, uint32_t len,
                      int16_t *pcm, uint32_t max_frames, uint8_t *ch0_hi,
                      flac_frame_info_t *fi);

#endif /* FLAC_DEC_H */
