/**
 * @file    audio_spectrum.h
 * @brief   按需采集播放 PCM 并生成柱状频谱
 */

#ifndef AUDIO_SPECTRUM_H
#define AUDIO_SPECTRUM_H

#include <stdint.h>

#define AUDIO_SPECTRUM_BANDS  16u /**< 按输入采样率从低频到 Nyquist 分组 */

/**
 * @brief   启停频谱采集，切换时丢弃旧样本与柱高
 * @param   [in] active: 非零启用，零关闭
 * @retval  无
 * @note    仅 UI 任务调用；未变化时不重置。关闭后不采样、不分析。
 */
void audio_spectrum_set_active(uint8_t active);

/**
 * @brief   丢弃当前播放片段的样本与柱高，保留启用状态
 * @param   无
 * @retval  无
 * @note    音频服务在播放、暂停、恢复、停止和定位边界调用；仅任务上下文。
 */
void audio_spectrum_reset(void);

/**
 * @brief   旁路复制已成功提交输出的 PCM，最多收集一个分析窗口
 * @param   [in] pcm: 16 位交错立体声 PCM，仅调用期间有效
 * @param   [in] bytes: 字节数，不足一个立体声采样的尾部忽略
 * @retval  无
 * @note    仅解码任务调用；调用方需锁定调度并确认仍在播放且未定位。
 *          不修改输入、不等待消费者、不分配内存、不执行 FFT。
 */
void audio_spectrum_feed(const uint8_t *pcm, uint32_t bytes);

/**
 * @brief   限频分析最新窗口，返回平滑后的柱高
 * @param   [out] levels: AUDIO_SPECTRUM_BANDS 个 0~255 柱高，调用方持有
 * @retval  ERR_OK 成功，初始、重置或数据过期时返回全零
 * @retval  ERR_PARAM 输出为空
 * @note    单一 UI 消费者，不可重入；FFT 期间允许音频任务抢占。
 *          窗口为连续原始采样，不抽取；双声道分别变换后取各频段最大功率。
 */
int audio_spectrum_read(uint8_t *levels);

#endif /* AUDIO_SPECTRUM_H */
