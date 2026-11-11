/**
 * @file    audio_spectrum.c
 * @brief   播放 PCM 的定点 FFT 与频段聚合
 */

#include "audio_spectrum.h"

#include <string.h>

#include "error_code.h"
#include "os_svc.h"

#define SPECTRUM_SAMPLES       256u
#define SPECTRUM_INTERVAL_MS   66u  /**< 分析上限约 15Hz */
#define SPECTRUM_STALE_MS      250u /**< 数据停滞后清空显示 */
#define SPECTRUM_Q15_SCALE     32768
#define SPECTRUM_LOG_FLOOR     (4u * 256u)
#define SPECTRUM_LOG_RANGE     (20u * 256u)

/* sin(2*pi*k/256) 的四分之一周期，Q15；兼作周期 Hann 窗的余弦表。 */
static const int16_t s_sine_quarter[] = {
    0, 804, 1608, 2410, 3212, 4011, 4808, 5602,
    6393, 7179, 7962, 8739, 9512, 10278, 11039, 11793,
    12539, 13279, 14010, 14732, 15446, 16151, 16846, 17530,
    18204, 18868, 19519, 20159, 20787, 21403, 22005, 22594,
    23170, 23731, 24279, 24811, 25329, 25832, 26319, 26790,
    27245, 27683, 28105, 28510, 28898, 29268, 29621, 29956,
    30273, 30571, 30852, 31113, 31356, 31580, 31785, 31971,
    32137, 32285, 32412, 32521, 32609, 32678, 32728, 32757,
    32767,
};

/* 低频逐 bin、高频逐步合并；包含 Nyquist bin，排除直流。 */
static const uint8_t s_band_edges[AUDIO_SPECTRUM_BANDS + 1u] = {
    1, 2, 3, 4, 5, 6, 8, 11, 15, 20, 27, 36, 48, 64, 85, 106, 129,
};

static int16_t s_pcm[SPECTRUM_SAMPLES][2];
static int16_t s_imag[SPECTRUM_SAMPLES];
static uint32_t s_power[AUDIO_SPECTRUM_BANDS];
static uint8_t s_levels[AUDIO_SPECTRUM_BANDS];
static uint32_t s_generation;
static uint32_t s_count;
static uint32_t s_captured_ms;
static uint32_t s_analyzed_ms;
static uint8_t s_active;
static uint8_t s_ready;
static uint8_t s_processing; /**< UI 独占分析时，重置也不允许生产者覆盖 PCM */

/* 调用方持有临界区；不触碰 UI 正在使用的输入和 FFT 工作区。 */
static void spectrum_reset(void)
{
    s_generation++;
    s_count = 0u;
    s_ready = 0u;
    s_captured_ms = os_svc_get_tick_ms();
    s_analyzed_ms = s_captured_ms - SPECTRUM_INTERVAL_MS;
    memset(s_levels, 0, sizeof(s_levels));
}

void audio_spectrum_set_active(uint8_t active)
{
    active = active ? 1u : 0u;
    os_svc_enter_critical();
    if (s_active != active) {
        s_active = active;
        spectrum_reset();
    }
    os_svc_exit_critical();
}

void audio_spectrum_reset(void)
{
    os_svc_enter_critical();
    spectrum_reset();
    os_svc_exit_critical();
}

/* 调度锁保护最多 1KiB 的复制，DMA 中断仍可响应。 */
void audio_spectrum_feed(const uint8_t *pcm, uint32_t bytes)
{
    uint32_t count = bytes / (2u * sizeof(int16_t));
    uint32_t remaining = SPECTRUM_SAMPLES - s_count;

    if (!pcm || !count || !s_active || s_ready || s_processing) return;
    if (count > remaining) count = remaining;
    memcpy(s_pcm[s_count], pcm, count * sizeof(s_pcm[0]));
    s_count += count;
    if (s_count == SPECTRUM_SAMPLES) {
        s_captured_ms = os_svc_get_tick_ms();
        s_ready = 1u;
    }
}

static int32_t spectrum_sine(uint32_t phase)
{
    phase &= SPECTRUM_SAMPLES - 1u;
    if (phase <= 64u) return s_sine_quarter[phase];
    if (phase <= 128u) return s_sine_quarter[128u - phase];
    if (phase <= 192u) return -s_sine_quarter[phase - 128u];
    return -s_sine_quarter[SPECTRUM_SAMPLES - phase];
}

/* 当前声道快照原位存放实部，另一声道在处理前保持不变。
 * 每级除二，输入额外保留一位余量，避免蝶形运算写回 int16_t 时溢出。
 */
static void spectrum_transform(uint32_t channel)
{
    int32_t mean = 0;
    uint32_t reverse = 0u;

    for (uint32_t i = 0; i < SPECTRUM_SAMPLES; i++) mean += s_pcm[i][channel];
    mean /= (int32_t)SPECTRUM_SAMPLES;
    for (uint32_t i = 0; i < SPECTRUM_SAMPLES; i++) {
        int32_t window = (32767 - spectrum_sine(i + 64u)) / 2;

        s_pcm[i][channel] = (int16_t)(((s_pcm[i][channel] - mean) * window /
                                      SPECTRUM_Q15_SCALE) / 2);
        s_imag[i] = 0;
    }
    for (uint32_t i = 1; i < SPECTRUM_SAMPLES; i++) {
        uint32_t bit = SPECTRUM_SAMPLES / 2u;

        while (reverse & bit) {
            reverse ^= bit;
            bit >>= 1;
        }
        reverse ^= bit;
        if (i < reverse) {
            int16_t value = s_pcm[i][channel];

            s_pcm[i][channel] = s_pcm[reverse][channel];
            s_pcm[reverse][channel] = value;
        }
    }
    for (uint32_t length = 2u; length <= SPECTRUM_SAMPLES; length *= 2u) {
        uint32_t half = length / 2u;
        uint32_t step = SPECTRUM_SAMPLES / length;

        for (uint32_t base = 0u; base < SPECTRUM_SAMPLES; base += length) {
            for (uint32_t i = 0u; i < half; i++) {
                uint32_t even = base + i;
                uint32_t odd = even + half;
                int32_t sine = spectrum_sine(i * step);
                int32_t cosine = spectrum_sine(i * step + 64u);
                int32_t real = (cosine * s_pcm[odd][channel] + sine * s_imag[odd]) /
                               SPECTRUM_Q15_SCALE;
                int32_t imag = (cosine * s_imag[odd] - sine * s_pcm[odd][channel]) /
                               SPECTRUM_Q15_SCALE;
                int32_t old_real = s_pcm[even][channel];
                int32_t old_imag = s_imag[even];

                s_pcm[even][channel] = (int16_t)((old_real + real) / 2);
                s_imag[even] = (int16_t)((old_imag + imag) / 2);
                s_pcm[odd][channel] = (int16_t)((old_real - real) / 2);
                s_imag[odd] = (int16_t)((old_imag - imag) / 2);
            }
        }
    }
    for (uint32_t band = 0u; band < AUDIO_SPECTRUM_BANDS; band++) {
        for (uint32_t bin = s_band_edges[band]; bin < s_band_edges[band + 1u]; bin++) {
            int32_t real = s_pcm[bin][channel];
            int32_t imag = s_imag[bin];
            uint32_t power = (uint32_t)(real * real) + (uint32_t)(imag * imag);

            if (power > s_power[band]) s_power[band] = power;
        }
    }
}

/* 用整数 log2 功率映射约 60dB 范围，不引入浮点或数学库。 */
static uint8_t spectrum_level(uint32_t power)
{
    uint32_t exponent = 0u;
    uint32_t value = power;
    uint32_t fraction, logarithm;

    if (!power) return 0u;
    while (value > 1u) {
        value >>= 1;
        exponent++;
    }
    fraction = exponent >= 8u ? power >> (exponent - 8u) : power << (8u - exponent);
    logarithm = exponent * 256u + (fraction & 255u);
    if (logarithm <= SPECTRUM_LOG_FLOOR) return 0u;
    logarithm -= SPECTRUM_LOG_FLOOR;
    if (logarithm >= SPECTRUM_LOG_RANGE) return 255u;
    return (uint8_t)(logarithm * 255u / SPECTRUM_LOG_RANGE);
}

int audio_spectrum_read(uint8_t *levels)
{
    uint32_t generation;
    uint32_t now;
    uint8_t stereo = 0u;

    if (!levels) return ERR_PARAM;
    os_svc_sched_lock();
    now = os_svc_get_tick_ms();
    if (now - s_captured_ms > SPECTRUM_STALE_MS) {
        s_ready = 0u;
        s_count = 0u;
        s_captured_ms = now;
        memset(s_levels, 0, sizeof(s_levels));
    }
    if (!s_active || !s_ready || now - s_analyzed_ms < SPECTRUM_INTERVAL_MS) {
        memcpy(levels, s_levels, sizeof(s_levels));
        os_svc_sched_unlock();
        return ERR_OK;
    }
    generation = s_generation;
    s_processing = 1u;
    os_svc_sched_unlock();

    memset(s_power, 0, sizeof(s_power));
    for (uint32_t i = 0u; i < SPECTRUM_SAMPLES; i++) {
        if (s_pcm[i][0] != s_pcm[i][1]) {
            stereo = 1u;
            break;
        }
    }
    spectrum_transform(0u);
    if (stereo) spectrum_transform(1u);
    for (uint32_t band = 0u; band < AUDIO_SPECTRUM_BANDS; band++)
        s_power[band] = spectrum_level(s_power[band]);

    os_svc_enter_critical();
    now = os_svc_get_tick_ms();
    if (s_active && generation == s_generation &&
        now - s_captured_ms <= SPECTRUM_STALE_MS) {
        for (uint32_t band = 0u; band < AUDIO_SPECTRUM_BANDS; band++) {
            uint8_t level = (uint8_t)s_power[band];

            s_levels[band] = level < s_levels[band] ?
                            (uint8_t)(((uint32_t)s_levels[band] + level) / 2u) : level;
        }
        s_analyzed_ms = now;
    } else {
        memset(s_levels, 0, sizeof(s_levels));
    }
    s_processing = 0u;
    s_ready = 0u;
    s_count = 0u;
    memcpy(levels, s_levels, sizeof(s_levels));
    os_svc_exit_critical();
    return ERR_OK;
}
