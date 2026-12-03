#ifndef AUDIO_EQ_H
#define AUDIO_EQ_H

#include <stdint.h>

#define AUDIO_EQ_MIN_DB (-10)
#define AUDIO_EQ_MAX_DB 10
#define AUDIO_EQ_BASS_HZ 120
#define AUDIO_EQ_MID_HZ 1000
#define AUDIO_EQ_TREBLE_HZ 3000

enum { AUDIO_EQ_BASS, AUDIO_EQ_MID, AUDIO_EQ_TREBLE, AUDIO_EQ_BANDS };

typedef struct {
    int8_t db[AUDIO_EQ_BANDS];
} audio_eq_gains_t;

typedef struct {
    float b0, b1, b2, a1, a2;
    float left1, left2, right1, right2;
} audio_eq_band_t;

/* 各输出任务持有自己的状态。首次使用前清零，或调用 reset。 */
typedef struct {
    uint32_t sample_rate;
    audio_eq_gains_t gains;
    uint8_t active;
    float preamp;
    audio_eq_band_t bands[AUDIO_EQ_BANDS];
} audio_eq_t;

audio_eq_gains_t audio_eq_get_gains(void);
int audio_eq_set_gains(const audio_eq_gains_t *gains);
void audio_eq_reset(audio_eq_t *eq);
/* 在提交 DMA 前，就地处理 16 位交错立体声 PCM。 */
void audio_eq_process(audio_eq_t *eq, uint32_t sample_rate, uint8_t *pcm, uint32_t bytes);

#endif /* AUDIO_EQ_H */
