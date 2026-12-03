#include "audio_eq.h"

#include <math.h>
#include <string.h>

#include "cmsis_compiler.h"
#include "error_code.h"
#include "os_svc.h"

#define EQ_TRANSITION_FRAMES 48u

static audio_eq_gains_t s_gains;

audio_eq_gains_t audio_eq_get_gains(void)
{
    audio_eq_gains_t gains;

    os_svc_enter_critical();
    gains = s_gains;
    os_svc_exit_critical();
    return gains;
}

int audio_eq_set_gains(const audio_eq_gains_t *gains)
{
    if (!gains) return ERR_PARAM;
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++) {
        if (gains->db[i] < AUDIO_EQ_MIN_DB || gains->db[i] > AUDIO_EQ_MAX_DB)
            return ERR_RANGE;
    }
    os_svc_enter_critical();
    s_gains = *gains;
    os_svc_exit_critical();
    return ERR_OK;
}

void audio_eq_reset(audio_eq_t *eq)
{
    eq->sample_rate = 0u;
}

/* 双二阶滤波器系数。低音和高音采用搁架，中音采用 Q=1 的峰值滤波。 */
static void configure_band(audio_eq_band_t *band, unsigned index, uint32_t sample_rate, float a)
{
    static const float frequency[AUDIO_EQ_BANDS] = {
        AUDIO_EQ_BASS_HZ, AUDIO_EQ_MID_HZ, AUDIO_EQ_TREBLE_HZ
    };
    const float angle = 6.283185307f * frequency[index] / (float)sample_rate;
    const float sn = sinf(angle);
    const float cs = cosf(angle);
    float b0, b1, b2, a0, a1, a2;

    if (index == AUDIO_EQ_MID) {
        const float alpha = 0.5f * sn;
        b0 = 1.0f + alpha * a;
        b1 = -2.0f * cs;
        b2 = 1.0f - alpha * a;
        a0 = 1.0f + alpha / a;
        a1 = b1;
        a2 = 1.0f - alpha / a;
    } else {
        const float plus = a + 1.0f;
        const float minus = a - 1.0f;
        const float slope = sqrtf(2.0f * a) * sn;

        if (index == AUDIO_EQ_BASS) {
            b0 = a * (plus - minus * cs + slope);
            b1 = 2.0f * a * (minus - plus * cs);
            b2 = a * (plus - minus * cs - slope);
            a0 = plus + minus * cs + slope;
            a1 = -2.0f * (minus + plus * cs);
            a2 = plus + minus * cs - slope;
        } else {
            b0 = a * (plus + minus * cs + slope);
            b1 = -2.0f * a * (minus + plus * cs);
            b2 = a * (plus + minus * cs - slope);
            a0 = plus - minus * cs + slope;
            a1 = 2.0f * (minus - plus * cs);
            a2 = plus - minus * cs - slope;
        }
    }
    const float normalize = 1.0f / a0;
    *band = (audio_eq_band_t){ .b0 = b0 * normalize, .b1 = b1 * normalize,
                              .b2 = b2 * normalize, .a1 = -a1 * normalize,
                              .a2 = -a2 * normalize };
}

static void configure(audio_eq_t *eq, const audio_eq_gains_t *gains)
{
    /* 滤波器幅度 A = 10^(dB/40)，索引依次对应 -10 到 +10 dB。 */
    static const float amplitude[AUDIO_EQ_MAX_DB - AUDIO_EQ_MIN_DB + 1] = {
        0.562341325f, 0.595662144f, 0.630957344f, 0.668343918f,
        0.707945784f, 0.749894209f, 0.794328235f, 0.841395142f, 0.891250938f,
        0.944060876f, 1.000000000f, 1.059253725f, 1.122018454f, 1.188502227f,
        1.258925412f, 1.333521432f, 1.412537545f, 1.496235656f,
        1.584893192f, 1.678804018f, 1.778279410f
    };

    eq->active = 0u;
    eq->preamp = 1.0f;
    for (unsigned i = 0u; i < AUDIO_EQ_BANDS; i++) {
        const int gain = gains->db[i];
        if (gain == 0) continue;

        /* 把各段的正增益相加作为数字余量，供满幅 PCM 使用。 */
        const float a = amplitude[gain - AUDIO_EQ_MIN_DB];
        if (gain > 0) eq->preamp /= a * a;
        if (gain != eq->gains.db[i]) configure_band(&eq->bands[i], i, eq->sample_rate, a);
        eq->active |= 1u << i;
    }
    eq->gains = *gains;
}

__STATIC_FORCEINLINE float read_sample(const uint8_t *pcm)
{
    int16_t sample;

    memcpy(&sample, pcm, sizeof(sample));
    return (float)sample;
}

__STATIC_FORCEINLINE void write_sample(uint8_t *pcm, float value)
{
    const int16_t sample = (int16_t)__SSAT((int32_t)value, 16u);
    memcpy(pcm, &sample, sizeof(sample));
}

__STATIC_FORCEINLINE void filter_band(audio_eq_band_t *band, float *left, float *right)
{
    const float in_l = *left;
    const float in_r = *right;
    const float out_l = band->b0 * in_l + band->left1;
    const float out_r = band->b0 * in_r + band->right1;

    band->left1 = band->b1 * in_l + band->a1 * out_l + band->left2;
    band->right1 = band->b1 * in_r + band->a1 * out_r + band->right2;
    band->left2 = band->b2 * in_l + band->a2 * out_l;
    band->right2 = band->b2 * in_r + band->a2 * out_r;
    *left = out_l;
    *right = out_r;
}

__STATIC_FORCEINLINE void filter_frame(audio_eq_t *eq, float *left, float *right)
{
    *left *= eq->preamp;
    *right *= eq->preamp;
    if (eq->active & (1u << AUDIO_EQ_BASS)) filter_band(&eq->bands[AUDIO_EQ_BASS], left, right);
    if (eq->active & (1u << AUDIO_EQ_MID)) filter_band(&eq->bands[AUDIO_EQ_MID], left, right);
    if (eq->active & (1u << AUDIO_EQ_TREBLE)) filter_band(&eq->bands[AUDIO_EQ_TREBLE], left, right);
}

/* 用一小段交叉淡化连接原 EQ 和新 EQ，避免手动调节时的电平突变。 */
static void transition(audio_eq_t *eq, const audio_eq_gains_t *gains, uint8_t *pcm, uint32_t frames)
{
    audio_eq_t previous = *eq;
    const float step = 1.0f / (float)frames;

    configure(eq, gains);
    for (uint32_t i = 1u; i <= frames; i++, pcm += 4u) {
        float left = read_sample(pcm);
        float right = read_sample(pcm + 2u);
        float old_left = left;
        float old_right = right;
        const float weight = (float)i * step;

        filter_frame(&previous, &old_left, &old_right);
        filter_frame(eq, &left, &right);
        write_sample(pcm, old_left + weight * (left - old_left));
        write_sample(pcm + 2u, old_right + weight * (right - old_right));
    }
}

void audio_eq_process(audio_eq_t *eq, uint32_t sample_rate, uint8_t *pcm, uint32_t bytes)
{
    if (bytes < 4u || (bytes & 3u) || sample_rate < 8000u) return;

    const audio_eq_gains_t gains = audio_eq_get_gains();
    uint32_t frames = bytes / 4u;

    if (eq->sample_rate != sample_rate) {
        memset(eq, 0, sizeof(*eq));
        eq->sample_rate = sample_rate;
        configure(eq, &gains);
    } else if (memcmp(&eq->gains, &gains, sizeof(gains)) != 0) {
        const uint32_t fade = frames < EQ_TRANSITION_FRAMES ? frames : EQ_TRANSITION_FRAMES;
        transition(eq, &gains, pcm, fade);
        pcm += fade * 4u;
        frames -= fade;
    }
    if (!eq->active) return;

    for (; frames; frames--, pcm += 4u) {
        float left = read_sample(pcm);
        float right = read_sample(pcm + 2u);

        filter_frame(eq, &left, &right);
        write_sample(pcm, left);
        write_sample(pcm + 2u, right);
    }
}
