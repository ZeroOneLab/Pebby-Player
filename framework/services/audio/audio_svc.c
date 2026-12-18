/**
 * @file    audio_svc.c
 * @brief   音频会话、解码与输出调度
 */

#include "audio_svc.h"

#include <string.h>

#include "audio_eq.h"
#include "audio_spectrum.h"

#include "common.h"
#include "error_code.h"
#define LOG_TAG "audio_svc"
#include "log_svc.h"
#include "os_svc.h"

#define AUDIO_TASK_STACK_WORDS  576u   /**< 32 位字，覆盖 FLAC 定位时的嵌套解码和 SD 读取 */
#define AUDIO_DRAIN_TIMEOUT_MS  400u   /**< 覆盖 8kHz 下两块 PCM 的输出等待 */
#define AUDIO_IDLE_TIMEOUT_MS   500u   /**< 开机空闲、停止或暂停后留半秒给切歌，条件未满足时同周期重试 */
#define AUDIO_DEINIT_TIMEOUT_MS 2000u  /**< 任务退出等待上限 */

extern const audio_codec_ops_t mp3_codec_ops;
extern const audio_codec_ops_t wav_codec_ops;
extern const audio_codec_ops_t pcm_codec_ops;
extern const audio_codec_ops_t flac_codec_ops;

static const audio_codec_ops_t *const s_registry[AUDIO_FORMAT_COUNT] = {
    [AUDIO_FORMAT_MP3]  = &mp3_codec_ops,
    [AUDIO_FORMAT_WAV]  = &wav_codec_ops,
    [AUDIO_FORMAT_PCM]  = &pcm_codec_ops,
    [AUDIO_FORMAT_FLAC] = &flac_codec_ops,
};

static void (*s_on_idle)(void);                   /**< 初始化后由解码任务独占调用 */
static audio_play_config_t s_cfg;                  /**< 已提交的配置 */
static audio_meta_t s_info;                        /**< 已发布的元数据 */
static audio_reject_info_t s_rejection;             /**< 当前请求的格式拒绝详情，结束后保留 */
static audio_failure_stage_t s_failure_stage;
static volatile audio_state_t s_state;             /**< 播放生命周期 */
static volatile uint32_t s_pos_ms;                 /**< 播放位置 */
/* 设置在临界区交接，寄存器由当前输出任务写入。 */
static uint8_t s_volume;
static audio_volume_mode_t s_volume_mode = AUDIO_VOLUME_MODE_DEFAULT;
static audio_dev_output_effects_t s_output_effects;
static audio_dev_output_effects_t s_output_target;
static uint8_t s_output_pending;
static uint8_t s_output_applying;
static int s_output_result;
static uint8_t s_usb_output_active;
static volatile uint8_t s_info_ready;              /**< 元数据可读标志 */
static volatile uint8_t s_seek_pending;            /**< 待处理定位请求 */
static volatile uint8_t s_seeking;                 /**< 定位请求尚未完成 */
static uint32_t s_seek_ms;                         /**< 请求位置，临界区保护 */
static volatile uint8_t s_shutdown;                /**< 任务退出请求 */
static os_task_handle_t volatile s_task;           /**< 常驻解码任务 */
static os_mutex_handle_t s_info_mutex;            /**< 元数据复制的任务互斥锁 */
static os_semaphore_handle_t s_play_sem;           /**< 播放请求信号量 */
/* 单独唤醒暂停循环，避免迟到的控制通知触发旧曲重播。 */
static os_semaphore_handle_t s_control_sem;

/* 指定格式查表，自动模式通过数据源魔数匹配 */
static const audio_codec_ops_t *resolve_codec(const audio_play_config_t *cfg)
{
    int i;

    if (cfg->format != AUDIO_FORMAT_AUTO) {
        if (cfg->format > AUDIO_FORMAT_AUTO && cfg->format < AUDIO_FORMAT_COUNT)
            return s_registry[cfg->format];
        return NULL;
    }
    if (!cfg->seek) return NULL;
    for (i = 1; i < AUDIO_FORMAT_COUNT; i++) {
        if (s_registry[i] && s_registry[i]->probe(cfg->read, cfg->seek, cfg->user_data) > 0)
            return s_registry[i];
    }
    return NULL;
}

/* 每次启播重新应用；运行期只消费一次已确认请求，失败不退出解码循环。 */
void audio_svc_apply_output_effects(audio_dev_base_t *dev, uint8_t force)
{
    audio_dev_output_effects_t effects;
    int ret;

    os_svc_enter_critical();
    if (!force && !s_output_pending) {
        os_svc_exit_critical();
        return;
    }
    effects = s_output_pending ? s_output_target : s_output_effects;
    s_output_applying = 1u;
    os_svc_exit_critical();

    ret = audio_dev_set_output_effects(dev, &effects);
    os_svc_enter_critical();
    if (ret == ERR_OK) s_output_effects = effects;
    s_output_result = ret;
    s_output_pending = 0u;
    s_output_applying = 0u;
    os_svc_exit_critical();
}

/* 调用方持有临界区。停流时将未处理的档位留给下一次输出。 */
static void retain_pending_output_effects(void)
{
    if (!s_output_pending) return;
    s_output_effects = s_output_target;
    s_output_pending = 0u;
    s_output_result = ERR_OK;
}

void audio_svc_set_usb_output_active(uint8_t active)
{
    os_svc_enter_critical();
    s_usb_output_active = active;
    if (!active && s_state == AUDIO_STATE_IDLE) retain_pending_output_effects();
    os_svc_exit_critical();
}

/* 详情与错误事件分开发送；按请求保留，不借用 codec 的临时对象。 */
static int reject_playback(audio_reject_reason_t reason, uint32_t value)
{
    os_svc_enter_critical();
    s_rejection.reason = reason;
    s_rejection.value = value;
    os_svc_exit_critical();
    return ERR_NOT_SUPPORT;
}

/* 准备数据源、元数据、解码上下文与输出设备；各阶段均允许取消 */
static int prepare_playback(const audio_play_config_t *cfg,
                            const audio_codec_ops_t **codec, void **ctx,
                            audio_failure_stage_t *stage)
{
    audio_meta_t info = {0};
    audio_dev_config_t acfg;
    int rc;

    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    if (cfg->prepare) {
        *stage = AUDIO_FAILURE_OPEN;
        rc = cfg->prepare(cfg->user_data);
        if (rc != ERR_OK) return rc;
    }
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    *stage = AUDIO_FAILURE_HEADER;
    *codec = resolve_codec(cfg);
    if (!*codec) return ERR_NOT_SUPPORT;
    if ((*codec)->pcm_buffers < 1u || (*codec)->pcm_buffers > 2u) return ERR_NOT_SUPPORT;
    if (cfg->format == AUDIO_FORMAT_PCM) {
        info.sample_rate = cfg->pcm_config.sample_rate;
        info.bits_per_sample = cfg->pcm_config.bits;
        info.num_channels = cfg->pcm_config.channels;
    }
    rc = (*codec)->extract_info(cfg->read, cfg->seek, cfg->user_data, &info);
    if (rc != ERR_OK) {
        if (rc == ERR_NOT_SUPPORT)
            return reject_playback(info.rejection.reason, info.rejection.value);
        return rc;
    }
    if (!info.sample_rate) return reject_playback(AUDIO_REJECT_RATE, info.sample_rate);
    if (info.num_channels < 1u || info.num_channels > 2u)
        return reject_playback(AUDIO_REJECT_CHANNELS, info.num_channels);
    if (info.bits_per_sample != 16u && info.bits_per_sample != 24u)
        return reject_playback(AUDIO_REJECT_BITS, info.bits_per_sample);
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;

    info.seekable = (*codec)->seek && cfg->seek && info.duration_ms;
    os_svc_mutex_lock(s_info_mutex, OS_WAIT_FOREVER);
    s_info = info;
    s_info_ready = 1u;
    os_svc_mutex_unlock(s_info_mutex);
    cfg->on_event(AUDIO_EVT_META, 0);
    *ctx = (*codec)->init(&info);
    if (!*ctx) return ERR_NO_MEM;
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;

    *stage = AUDIO_FAILURE_OUTPUT;
    acfg.sample_rate = info.sample_rate;
    /* codec 接口约定输出 16 位双声道，源位深只用于元数据。 */
    acfg.bits = 16u;
    acfg.channels = 2u;
    rc = audio_dev_config(cfg->dev, &acfg);
    if (rc == ERR_NOT_SUPPORT) return reject_playback(AUDIO_REJECT_RATE, info.sample_rate);
    if (rc != ERR_OK) return rc;
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    /* 换钟在设备静音期间完成，避免先降再升 OUT1 模拟增益。 */
    rc = audio_svc_apply_volume(cfg->dev);
    if (rc != ERR_OK) return rc;
    audio_svc_apply_output_effects(cfg->dev, 1u);
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    rc = audio_dev_enable(cfg->dev, 1u);
    if (rc != ERR_OK) return rc;

    os_svc_enter_critical();
    if (s_state == AUDIO_STATE_PREPARING) s_state = AUDIO_STATE_PLAYING;
    os_svc_exit_critical();
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    cfg->on_event(AUDIO_EVT_STARTED, 0);
    return ERR_OK;
}

/* 定位与解码串行执行；待 DMA 完成后才允许复用 PCM 和重置 codec */
static int apply_seek(const audio_play_config_t *cfg,
                      const audio_codec_ops_t *codec, void *ctx, uint64_t *played,
                      audio_eq_t *eq, audio_failure_stage_t *stage)
{
    uint32_t target, actual = 0;
    int rc, result;

    os_svc_enter_critical();
    target = s_seek_ms;
    s_seek_pending = 0u;
    os_svc_exit_critical();
    rc = audio_dev_drain(cfg->dev, AUDIO_DRAIN_TIMEOUT_MS);
    if (rc != ERR_OK) return rc;
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    rc = audio_dev_enable(cfg->dev, 0u);
    if (rc != ERR_OK) return rc;
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    result = codec->seek(ctx, cfg->read, cfg->seek, cfg->user_data, target, &actual);
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    if (result != ERR_OK && result != ERR_NOT_SUPPORT) {
        *stage = AUDIO_FAILURE_DECODE;
        return result;
    }
    rc = audio_dev_enable(cfg->dev, 1u);
    if (rc != ERR_OK) return rc;

    if (result == ERR_OK) {
        audio_eq_reset(eq);
        *played = (uint64_t)actual * s_info.sample_rate / 1000u;
        s_pos_ms = actual;
    }
    /* 单次定位失败不清除 seekable：可能只是存储瞬时问题，允许再次尝试 */
    s_seeking = 0u;
    if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
    cfg->on_event(AUDIO_EVT_SEEKED, result);
    return ERR_OK;
}

/* 逐帧解码与输出，串行处理音量和硬件操作 */
static int play_frames(const audio_play_config_t *cfg,
                       const audio_codec_ops_t *codec, void *ctx,
                       audio_failure_stage_t *stage)
{
    audio_eq_t eq = {0};
    uint8_t paused_off = 0u;
    uint32_t paused_since = 0u;
    uint64_t played_samples = 0;
    uint8_t *pcm;
    uint32_t bytes, samples;
    int rc;

    while (s_state == AUDIO_STATE_PLAYING || s_state == AUDIO_STATE_PAUSED) {
        *stage = AUDIO_FAILURE_OUTPUT;
        audio_svc_apply_output_effects(cfg->dev, 0u);
        rc = audio_svc_apply_volume(cfg->dev);
        if (rc != ERR_OK) return rc;
        if (s_seek_pending) {
            rc = apply_seek(cfg, codec, ctx, &played_samples, &eq, stage);
            if (rc != ERR_OK) return rc;
            /* 定位重新启用输出。仍暂停时在下方重新静音、排空并计时。 */
            paused_off = 0u;
        }
        if (s_state == AUDIO_STATE_PAUSED) {
            if (!paused_off) {
                rc = audio_dev_enable(cfg->dev, 0u);
                if (rc != ERR_OK) return rc;
                paused_off = 1u;
                paused_since = os_svc_get_tick_ms();
            } else if (s_on_idle && !s_seek_pending &&
                       os_svc_get_tick_ms() - paused_since >= AUDIO_IDLE_TIMEOUT_MS) {
                /* 保留文件、解码位置和音量。设备层忽略重复的空闲请求。 */
                paused_since = os_svc_get_tick_ms();
                s_on_idle();
            }
            /* 控制事件可以合并，实际请求以上方状态为准。频繁调音量也不延后空闲时限。 */
            uint32_t elapsed = os_svc_get_tick_ms() - paused_since;
            uint32_t wait = elapsed < AUDIO_IDLE_TIMEOUT_MS ? AUDIO_IDLE_TIMEOUT_MS - elapsed : 0u;
            if (s_state == AUDIO_STATE_PAUSED && !s_seek_pending)
                (void)os_svc_semaphore_take(s_control_sem, s_on_idle ? wait : OS_WAIT_FOREVER);
            continue;
        }
        if (paused_off) {
            rc = audio_dev_enable(cfg->dev, 1u);
            if (rc != ERR_OK) return rc;
            paused_off = 0u;
        }
        /* 内部准备不改写 PCM，可利用两块输出仍在排队的时间。 */
        if (codec->prepare_frame) {
            rc = codec->prepare_frame(ctx);
            if (rc != ERR_OK) {
                *stage = AUDIO_FAILURE_DECODE;
                return rc;
            }
        }
        if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
        rc = audio_dev_wait_writable(cfg->dev, codec->pcm_buffers, AUDIO_DRAIN_TIMEOUT_MS);
        if (rc != ERR_OK) return rc;
        if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
        rc = codec->decode_frame(ctx, cfg->read, cfg->user_data, &pcm, &bytes, &samples);
        if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
        if (rc < 0) {
            *stage = AUDIO_FAILURE_DECODE;
            return rc;
        }
        if (rc == 0) return audio_dev_drain(cfg->dev, AUDIO_DRAIN_TIMEOUT_MS);
        audio_eq_process(&eq, s_info.sample_rate, pcm, bytes);
        if (s_state == AUDIO_STATE_STOPPING) return ERR_AGAIN;
        rc = audio_dev_write(cfg->dev, pcm, bytes);
        if (rc != ERR_OK) return rc;
        os_svc_sched_lock();
        if (s_state == AUDIO_STATE_PLAYING && !s_seeking)
            audio_spectrum_feed(pcm, bytes);
        os_svc_sched_unlock();
        played_samples += samples;
        s_pos_ms = (uint32_t)(played_samples * 1000u / s_info.sample_rate);
    }
    return ERR_AGAIN;
}

/* 常驻任务独占会话资源，释放完成后才恢复空闲并通知调用方 */
static void decode_task(void *arg)
{
    audio_play_config_t cfg;
    const audio_codec_ops_t *codec;
    audio_event_t event;
    void *ctx;
    int rc, end_rc;

    UNUSED(arg);
    for (;;) {
        /* 超时只处理空闲事件，不能把旧的 s_cfg 当作新播放请求。 */
        if (os_svc_semaphore_take(s_play_sem, s_on_idle ? AUDIO_IDLE_TIMEOUT_MS : OS_WAIT_FOREVER)
            != ERR_OK) {
            if (s_on_idle && !s_shutdown && s_state == AUDIO_STATE_IDLE) s_on_idle();
            continue;
        }
        if (s_shutdown && s_state == AUDIO_STATE_IDLE) break;
        cfg = s_cfg;
        codec = NULL;
        ctx = NULL;
        audio_failure_stage_t stage = AUDIO_FAILURE_NONE;
        rc = prepare_playback(&cfg, &codec, &ctx, &stage);
        if (rc == ERR_OK) rc = play_frames(&cfg, codec, ctx, &stage);
        audio_spectrum_reset();
        end_rc = audio_dev_enable(cfg.dev, 0u);
        if (ctx) codec->deinit(ctx);
        if (cfg.cleanup) cfg.cleanup(cfg.user_data);
        os_svc_enter_critical();
        /* 收尾期间的新停止请求也以释放完成时的状态为准。 */
        if (s_state == AUDIO_STATE_STOPPING || rc == ERR_AGAIN) {
            event = AUDIO_EVT_STOPPED;
            rc = end_rc;
        } else {
            if (rc == ERR_OK) {
                rc = end_rc;
                stage = AUDIO_FAILURE_OUTPUT;
            }
            event = rc == ERR_OK ? AUDIO_EVT_COMPLETED : AUDIO_EVT_ERROR;
        }
        s_failure_stage = event == AUDIO_EVT_ERROR ? stage : AUDIO_FAILURE_NONE;
        s_seek_pending = 0u;
        s_seeking = 0u;
        s_info_ready = 0u;
        /* 停止或准备失败期间提交的设置留给下一次启播，不丢失用户确认值。 */
        retain_pending_output_effects();
        s_state = AUDIO_STATE_IDLE;
        os_svc_exit_critical();
        if (event == AUDIO_EVT_STOPPED && rc != ERR_OK) LOG_W("stop output failed: %d", rc);
        cfg.on_event(event, rc);
    }
    s_task = NULL;
    os_svc_task_delete(NULL);
}

/* 创建常驻任务，失败时回收已创建的内核对象 */
int audio_svc_init(void (*on_idle)(void))
{
    if (s_task) return ERR_OK;
    s_info_mutex = os_svc_mutex_create();
    if (!s_info_mutex) return ERR_NO_MEM;
    s_play_sem = os_svc_semaphore_create(1u, 0u);
    if (s_play_sem) s_control_sem = os_svc_semaphore_create(1u, 0u);
    if (!s_play_sem || !s_control_sem) {
        if (s_play_sem) os_svc_semaphore_delete(s_play_sem);
        s_play_sem = NULL;
        os_svc_mutex_delete(s_info_mutex);
        s_info_mutex = NULL;
        return ERR_NO_MEM;
    }
    s_on_idle = on_idle;
    s_shutdown = 0u;
    s_state = AUDIO_STATE_IDLE;
    s_task = os_svc_task_create("audio_svc", decode_task, NULL,
                                AUDIO_TASK_STACK_WORDS, OS_PRIO_HIGH);
    if (!s_task) {
        os_svc_semaphore_delete(s_control_sem);
        s_control_sem = NULL;
        os_svc_semaphore_delete(s_play_sem);
        s_play_sem = NULL;
        os_svc_mutex_delete(s_info_mutex);
        s_info_mutex = NULL;
        return ERR_NO_MEM;
    }
    return ERR_OK;
}

/* 请求任务退出并等待实际完成，超时保留仍由任务使用的对象 */
int audio_svc_deinit(void)
{
    uint32_t start;

    if (!s_play_sem) return ERR_OK;
    if (os_svc_get_current_task() == s_task) return ERR_BUSY;
    s_shutdown = 1u;
    audio_spectrum_reset();
    if (s_state != AUDIO_STATE_IDLE) s_state = AUDIO_STATE_STOPPING;
    os_svc_semaphore_give(s_control_sem);
    os_svc_semaphore_give(s_play_sem);
    start = os_svc_get_tick_ms();
    while (s_task) {
        if (os_svc_get_tick_ms() - start >= AUDIO_DEINIT_TIMEOUT_MS) return ERR_TIMEOUT;
        os_svc_task_delay(1u);
    }
    os_svc_semaphore_delete(s_control_sem);
    s_control_sem = NULL;
    os_svc_semaphore_delete(s_play_sem);
    s_play_sem = NULL;
    os_svc_mutex_delete(s_info_mutex);
    s_info_mutex = NULL;
    return ERR_OK;
}

/* 原子预占会话后复制配置，停止完成前拒绝新请求 */
int audio_svc_play(const audio_play_config_t *cfg)
{
    if (!cfg || !cfg->read || !cfg->dev || !cfg->on_event) return ERR_PARAM;
    if (!s_task || s_shutdown) return ERR_NOT_READY;
    os_svc_enter_critical();
    if (s_state != AUDIO_STATE_IDLE || s_usb_output_active) {
        os_svc_exit_critical();
        return ERR_BUSY;
    }
    s_seek_pending = 0u;
    s_seeking = 0u;
    s_cfg = *cfg;
    s_info_ready = 0u;
    s_pos_ms = 0u;
    s_rejection.reason = AUDIO_REJECT_NONE;
    s_rejection.value = 0u;
    s_failure_stage = AUDIO_FAILURE_NONE;
    s_state = AUDIO_STATE_PREPARING;
    audio_spectrum_reset();
    os_svc_exit_critical();
    os_svc_semaphore_give(s_play_sem);
    return ERR_OK;
}

/* 标记停止请求，由解码任务完成清理 */
int audio_svc_stop(void)
{
    os_svc_enter_critical();
    if (s_state == AUDIO_STATE_IDLE) {
        os_svc_exit_critical();
        return ERR_NOT_READY;
    }
    s_state = AUDIO_STATE_STOPPING;
    audio_spectrum_reset();
    os_svc_semaphore_give(s_control_sem);
    os_svc_exit_critical();
    return ERR_OK;
}

/* 暂停解码，保持会话资源 */
int audio_svc_pause(void)
{
    os_svc_enter_critical();
    if (s_state != AUDIO_STATE_PLAYING) {
        os_svc_exit_critical();
        return ERR_NOT_READY;
    }
    s_state = AUDIO_STATE_PAUSED;
    audio_spectrum_reset();
    os_svc_exit_critical();
    return ERR_OK;
}

/* 恢复暂停的解码循环 */
int audio_svc_resume(void)
{
    os_svc_enter_critical();
    if (s_state != AUDIO_STATE_PAUSED) {
        os_svc_exit_critical();
        return ERR_NOT_READY;
    }
    s_state = AUDIO_STATE_PLAYING;
    audio_spectrum_reset();
    os_svc_semaphore_give(s_control_sem);
    os_svc_exit_critical();
    return ERR_OK;
}

/* 单槽定位请求由解码任务消费，禁止覆盖尚未完成的请求 */
int audio_svc_seek(uint32_t position_ms)
{
    int rc = ERR_OK;

    os_svc_enter_critical();
    if (s_state != AUDIO_STATE_PLAYING && s_state != AUDIO_STATE_PAUSED)
        rc = ERR_NOT_READY;
    else if (!s_info.seekable) rc = ERR_NOT_SUPPORT;
    else if (s_seeking) rc = ERR_BUSY;
    else if (position_ms >= s_info.duration_ms) rc = ERR_RANGE;
    else {
        s_seek_ms = position_ms;
        s_seeking = 1u;
        s_seek_pending = 1u;
        audio_spectrum_reset();
        if (s_state == AUDIO_STATE_PAUSED) os_svc_semaphore_give(s_control_sem);
    }
    os_svc_exit_critical();
    return rc;
}

/* 返回当前生命周期状态 */
int audio_svc_get_state(audio_state_t *state)
{
    if (!state) return ERR_PARAM;
    *state = s_state;
    return ERR_OK;
}

/* 返回已提交的播放位置 */
int audio_svc_get_position(uint32_t *pos_ms)
{
    if (!pos_ms) return ERR_PARAM;
    *pos_ms = s_pos_ms;
    return ERR_OK;
}

/* 元数据复制使用任务锁，保留中断响应。 */
int audio_svc_get_info(audio_meta_t *info)
{
    if (!info) return ERR_PARAM;
    if (!s_info_mutex) return ERR_NOT_READY;
    os_svc_mutex_lock(s_info_mutex, OS_WAIT_FOREVER);
    if (!s_info_ready) {
        os_svc_mutex_unlock(s_info_mutex);
        return ERR_NOT_READY;
    }
    *info = s_info;
    os_svc_mutex_unlock(s_info_mutex);
    return ERR_OK;
}

/* 详情仅为两个机器字；临界区保护副本，避免与新请求交接时读取混合值。 */
int audio_svc_get_rejection(audio_reject_info_t *detail)
{
    if (!detail) return ERR_PARAM;
    os_svc_enter_critical();
    *detail = s_rejection;
    os_svc_exit_critical();
    return ERR_OK;
}

audio_failure_stage_t audio_svc_get_failure_stage(void)
{
    audio_failure_stage_t stage;

    os_svc_enter_critical();
    stage = s_failure_stage;
    os_svc_exit_critical();
    return stage;
}

/* 返回逻辑音量 */
int audio_svc_get_volume(uint8_t *vol)
{
    if (!vol) return ERR_PARAM;
    os_svc_enter_critical();
    *vol = s_volume;
    os_svc_exit_critical();
    return ERR_OK;
}

/* 调用方持有临界区。合并档位和模式的变更，暂停时只需唤醒一次。 */
static void update_volume_locked(uint8_t vol, audio_volume_mode_t mode)
{
    if (s_volume == vol && s_volume_mode == mode) return;
    s_volume = vol;
    s_volume_mode = mode;
    if (s_state == AUDIO_STATE_PAUSED) os_svc_semaphore_give(s_control_sem);
}

int audio_svc_set_volume_config(uint8_t vol, audio_volume_mode_t mode)
{
    if (vol > AUDIO_DEV_VOLUME_MAX || (unsigned)mode >= AUDIO_VOLUME_MODE_COUNT) return ERR_RANGE;
    os_svc_enter_critical();
    update_volume_locked(vol, mode);
    os_svc_exit_critical();
    return ERR_OK;
}

int audio_svc_set_volume(uint8_t vol)
{
    if (vol > AUDIO_DEV_VOLUME_MAX) return ERR_RANGE;
    os_svc_enter_critical();
    update_volume_locked(vol, s_volume_mode);
    os_svc_exit_critical();
    return ERR_OK;
}

audio_volume_mode_t audio_svc_get_volume_mode(void)
{
    os_svc_enter_critical();
    const audio_volume_mode_t mode = s_volume_mode;
    os_svc_exit_critical();
    return mode;
}

int audio_svc_set_volume_mode(audio_volume_mode_t mode)
{
    if ((unsigned)mode >= AUDIO_VOLUME_MODE_COUNT) return ERR_RANGE;
    os_svc_enter_critical();
    update_volume_locked(s_volume, mode);
    os_svc_exit_critical();
    return ERR_OK;
}

int audio_svc_apply_volume(audio_dev_base_t *dev)
{
    os_svc_enter_critical();
    const uint8_t vol = s_volume;
    const audio_volume_mode_t mode = s_volume_mode;
    os_svc_exit_critical();
    return audio_dev_set_volume(dev, vol, mode);
}

enum { OUTPUT_EFFECT_STEREO = 1u, OUTPUT_EFFECT_CHANNELS = 2u };

/* 修改单项时在同一临界区保留另一项；单槽请求等待前次硬件结果。 */
static int submit_output_effects(audio_dev_output_effects_t effects, uint8_t fields)
{
    if (effects.stereo_strength > AUDIO_DEV_STEREO_STRENGTH_MAX ||
        effects.channel_mode > AUDIO_DEV_CHANNEL_MASK) return ERR_RANGE;
    os_svc_enter_critical();
    if (s_output_pending || s_output_applying) {
        os_svc_exit_critical();
        return ERR_BUSY;
    }
    if (!(fields & OUTPUT_EFFECT_STEREO)) effects.stereo_strength = s_output_effects.stereo_strength;
    if (!(fields & OUTPUT_EFFECT_CHANNELS)) effects.channel_mode = s_output_effects.channel_mode;
    s_output_result = ERR_OK;
    if (s_state == AUDIO_STATE_IDLE && !s_usb_output_active) s_output_effects = effects;
    else {
        s_output_target = effects;
        s_output_pending = 1u;
        if (s_state == AUDIO_STATE_PAUSED) os_svc_semaphore_give(s_control_sem);
    }
    os_svc_exit_critical();
    return ERR_OK;
}

int audio_svc_set_stereo_strength(uint8_t strength)
{
    const audio_dev_output_effects_t effects = { .stereo_strength = strength };
    return submit_output_effects(effects, OUTPUT_EFFECT_STEREO);
}

int audio_svc_set_channel_mode(uint8_t mode)
{
    const audio_dev_output_effects_t effects = { .channel_mode = mode };
    return submit_output_effects(effects, OUTPUT_EFFECT_CHANNELS);
}

int audio_svc_set_output_effects(audio_dev_output_effects_t effects)
{
    return submit_output_effects(effects, OUTPUT_EFFECT_STEREO | OUTPUT_EFFECT_CHANNELS);
}

int audio_svc_get_output_effects(audio_dev_output_effects_t *effects, uint8_t *pending, int *result)
{
    if (!effects) return ERR_PARAM;
    os_svc_enter_critical();
    *effects = s_output_effects;
    if (pending) *pending = s_output_pending || s_output_applying;
    if (result) *result = s_output_result;
    os_svc_exit_critical();
    return ERR_OK;
}

int audio_svc_get_stereo_strength(uint8_t *strength, uint8_t *pending, int *result)
{
    audio_dev_output_effects_t effects;

    if (!strength) return ERR_PARAM;
    int rc = audio_svc_get_output_effects(&effects, pending, result);
    if (rc == ERR_OK) *strength = effects.stereo_strength;
    return rc;
}
