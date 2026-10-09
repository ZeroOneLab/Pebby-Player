#include "audio_svc.h"

#define LOG_TAG "audio_svc"

#include "log_svc.h"
#include "os_svc.h"
#include "error_code.h"
#include "common.h"

/* ================================================================
 *  Codec 注册表
 * ================================================================ */

extern const audio_codec_ops_t mp3_codec_ops;
extern const audio_codec_ops_t wav_codec_ops;
extern const audio_codec_ops_t pcm_codec_ops;

static const audio_codec_ops_t *const s_registry[] = {
    [AUDIO_FORMAT_MP3] = &mp3_codec_ops,
    [AUDIO_FORMAT_WAV] = &wav_codec_ops,
    [AUDIO_FORMAT_PCM] = &pcm_codec_ops,
};


/* ================================================================
 *  静态状态
 * ================================================================ */

typedef enum {
    S_IDLE      = 0,  /**< 空闲                           */
    S_SUBMITTED = 1,  /**< 已提交，等待解码任务接管          */
    S_PLAYING   = 2,  /**< 播放中                         */
    S_PAUSED    = 3,  /**< 暂停                           */
} play_state_t;

static audio_play_config_t      s_cfg;          /* 配置副本                         */
static audio_meta_t             s_info;         /* 元数据                           */
static volatile uint32_t        s_pos_ms;       /* 播放位置（ms），UI 线程可无锁读取   */
static volatile play_state_t    s_state;        /* 播放状态                          */
static volatile uint8_t         s_volume;       /* 当前音量（0~33）                   */
static volatile uint8_t         s_info_ready;   /* 元数据就绪标志                     */
static const audio_codec_ops_t *s_codec;        /* 当前匹配的 codec                  */
static os_task_handle_t         s_task;         /* 解码任务句柄                      */
static os_semaphore_handle_t    s_play_sem;     /* 播放信号量：唤醒常驻任务            */
static volatile uint8_t         s_shutdown;     /* deinit 退出标志                   */
static volatile uint8_t         s_stop_reason;  /* stop 原因: 0=无 1=next 2=prev    */

/* ================================================================
 *  内部函数
 * ================================================================ */

/* 匹配 codec：指定格式直接查表，AUTO 则自动探测魔数 */
static const audio_codec_ops_t *resolve_codec(audio_format_t fmt,
                                               audio_read_fn_t read,
                                               audio_seek_fn_t seek,
                                               void *ud)
{
    if (fmt != AUDIO_FORMAT_AUTO) {
        if (fmt > 0 && fmt < (int)AUDIO_FORMAT_COUNT && s_registry[fmt]) {
            return s_registry[fmt];
        }
        return NULL;
    }

    if (!seek) return NULL;

    for (int i = 1; i < AUDIO_FORMAT_COUNT; i++) {
        if (!s_registry[i]) continue;
        if (s_registry[i]->probe(read, seek, ud) > 0) {
            return s_registry[i];
        }
    }
    return NULL;
}

static void fire_event(audio_event_t event, int value)
{
    if (s_cfg.on_event) {
        s_cfg.on_event(event, value);
    }
}

/* 常驻解码任务：等待信号量 → 解码 → cleanup → 事件回调 → 循环 */
static void decode_task(void *arg)
{
    UNUSED(arg);

    while (1) {
        /* 阻塞等待播放请求 */
        os_svc_semaphore_take(s_play_sem, OS_WAIT_FOREVER);
        if (s_shutdown) break;

        void *ctx = NULL;
        int   rc;
        int   completed = 0;
        int   error_rc  = 0;

        /* Phase 0: 数据源准备（文件打开等，在解码任务栈上执行） */
        if (s_cfg.prepare) {
            rc = s_cfg.prepare(s_cfg.user_data);
            if (rc) {
                LOG_E("prepare failed: %d", rc);
                error_rc = rc;
                goto cleanup;
            }
        }

        /* Phase 0.5: 匹配 codec（prepare 之后，确保数据源已就绪） */
        s_codec = resolve_codec(s_cfg.format, s_cfg.read,
                                 s_cfg.seek, s_cfg.user_data);
        if (!s_codec) {
            LOG_E("unsupported format: %d", s_cfg.format);
            error_rc = ERR_NOT_SUPPORT;
            goto cleanup;
        }

        /* Phase 1: 提取元数据 */
        rc = s_codec->extract_info(s_cfg.read, s_cfg.seek,
                                    s_cfg.user_data, &s_info);
        if (rc) {
            LOG_E("extract_info failed: %d", rc);
            error_rc = rc;
            goto cleanup;
        }
        s_info_ready = 1;
        fire_event(AUDIO_EVT_META, 0);

        /* Phase 1.5: 配置并启动播放硬件 */
        {
            audio_dev_config_t acfg = {
                .sample_rate = s_info.sample_rate,
                .bits        = s_info.bits_per_sample,
                .channels    = s_info.num_channels,
            };
            rc = audio_dev_config(s_cfg.dev, &acfg);
            if (rc != ERR_OK) {
                LOG_E("audio config failed: %d", rc);
                error_rc = rc;
                goto cleanup;
            }
            rc = audio_dev_enable(s_cfg.dev, 1);
            if (rc != ERR_OK) {
                LOG_E("audio enable failed: %d", rc);
                error_rc = rc;
                goto cleanup;
            }
        }

        /* Phase 2: 初始化解码上下文 */
        ctx = s_codec->init(&s_info);
        if (!ctx) {
            LOG_E("codec init failed");
            error_rc = ERR_NO_MEM;
            goto cleanup;
        }

        fire_event(AUDIO_EVT_STARTED, 0);

        /* Phase 3: 解码循环 */
        s_state  = S_PLAYING;
        s_pos_ms = 0;

        while (s_state == S_PLAYING || s_state == S_PAUSED) {
            if (s_state == S_PAUSED) {
                os_svc_task_delay(10);
                continue;
            }

            uint8_t  *pcm;
            uint32_t  bytes;
            uint32_t  samples;

            rc = s_codec->decode_frame(ctx, s_cfg.read, s_cfg.user_data,
                                        &pcm, &bytes, &samples);
            if (rc < 0) {
                LOG_E("decode error: %d", rc);
                error_rc = rc;
                break;
            }
            if (rc == 0) {
                completed = 1;
                break;
            }

            audio_dev_write(s_cfg.dev, pcm, bytes);
            s_pos_ms += (uint64_t)samples * 1000 / s_info.sample_rate;
        }

    cleanup:
        /* 硬件停用 + 资源释放（事件回调之前完成，保证回调中可安全调用 play()） */
        audio_dev_enable(s_cfg.dev, 0);
        s_info_ready = 0;
        if (ctx) s_codec->deinit(ctx);
        if (s_cfg.cleanup) s_cfg.cleanup(s_cfg.user_data);
        s_state = S_IDLE;

        /* cleanup 完成后触发事件（此时 s_cfg 可被回调中的 play() 安全覆盖） */
        if (error_rc) {
            fire_event(AUDIO_EVT_ERROR, error_rc);
        } else if (s_stop_reason == 1) {
            s_stop_reason = 0;
            fire_event(AUDIO_EVT_NEXT, 0);
        } else if (s_stop_reason == 2) {
            s_stop_reason = 0;
            fire_event(AUDIO_EVT_PREV, 0);
        } else if (completed) {
            fire_event(AUDIO_EVT_COMPLETED, 0);
        } else {
            fire_event(AUDIO_EVT_STOPPED, 0);
        }
    }
    
    os_svc_semaphore_delete(s_play_sem);
    os_svc_task_delete(NULL);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化音频服务：创建信号量 + 常驻解码任务 */
int audio_svc_init(void)
{
    s_play_sem = os_svc_semaphore_create(1, 0);
    if (!s_play_sem) {
        LOG_E("semaphore create failed");
        return ERR_NO_MEM;
    }

    s_task = os_svc_task_create("audio_svc", decode_task, NULL,
                             256, OS_PRIO_CRITICAL);
    if (!s_task) {
        LOG_E("task create failed");
        return ERR_NO_MEM;
    }

    s_state  = S_IDLE;
    return ERR_OK;
}

/* 反初始化：通知常驻任务退出 → 等待自毁 → 回收资源 */
int audio_svc_deinit(void)
{
    s_shutdown = 1;
    s_state    = S_IDLE;  /* 中断正在进行的解码循环 */
    os_svc_semaphore_give(s_play_sem);

    /* 等待解码任务完成 cleanup 并自毁 */
    os_svc_task_delay(50);

    s_play_sem = NULL;
    s_task     = NULL;
    return ERR_OK;
}

/* 提交播放请求：校验 → 拷贝配置 → 唤醒常驻任务（codec 解析由解码任务在 prepare 后执行） */
int audio_svc_play(const audio_play_config_t *cfg)
{
    if (!cfg || !cfg->read || !cfg->dev || !cfg->on_event) {
        return ERR_PARAM;
    }
    if (s_state != S_IDLE) {
        return ERR_BUSY;
    }

    /* 值拷贝 + 预占状态；codec 由解码任务在 prepare 之后解析 */
    s_cfg          = *cfg;
    s_codec        = NULL;
    s_info_ready   = 0;
    s_stop_reason  = 0;
    s_state        = S_SUBMITTED;  /* 预占，防止重入；解码任务接管后设为 S_PLAYING */

    os_svc_semaphore_give(s_play_sem);
    return ERR_OK;
}

/* 停止当前播放 */
int audio_svc_stop(void)
{
    play_state_t st = s_state;
    if (st == S_IDLE || st == S_SUBMITTED) {
        /* SUBMITTED 状态下也可取消（解码任务尚未进入播放循环） */
        if (st == S_IDLE) return ERR_NOT_READY;
    }
    s_state = S_IDLE;
    return ERR_OK;
}

/* 暂停当前播放 */
int audio_svc_pause(void)
{
    if (s_state != S_PLAYING) return ERR_NOT_READY;
    s_state = S_PAUSED;
    return ERR_OK;
}

/* 恢复播放 */
int audio_svc_resume(void)
{
    if (s_state != S_PAUSED) return ERR_NOT_READY;
    s_state = S_PLAYING;
    return ERR_OK;
}

/* 请求切下一曲 */
int audio_svc_next(void)
{
    play_state_t st = s_state;
    if (st == S_IDLE || st == S_SUBMITTED) return ERR_NOT_READY;
    s_stop_reason = 1;
    s_state = S_IDLE;
    return ERR_OK;
}

/* 请求切上一曲 */
int audio_svc_prev(void)
{
    play_state_t st = s_state;
    if (st == S_IDLE || st == S_SUBMITTED) return ERR_NOT_READY;
    s_stop_reason = 2;
    s_state = S_IDLE;
    return ERR_OK;
}

/* 获取当前播放位置（毫秒） */
int audio_svc_get_position(uint32_t *pos_ms)
{
    if (!pos_ms)            return ERR_PARAM;
    if (s_state == S_IDLE || s_state == S_SUBMITTED)
                            return ERR_NOT_READY;
    *pos_ms = s_pos_ms;
    return ERR_OK;
}

/* 获取元数据副本 */
int audio_svc_get_info(audio_meta_t **info)
{
    if (!info)         return ERR_PARAM;
    if (!s_info_ready) return ERR_NOT_READY;
    *info = &s_info; 
    return ERR_OK;
}

/* 获取播放状态：0=空闲 1=播放中 2=已暂停 */
int audio_svc_get_state(void)
{
    switch (s_state) {
    case S_PLAYING:  return 1;
    case S_PAUSED:   return 2;
    default:         return 0;
    }
}

/* 获取当前音量 */
int audio_svc_get_volume(uint8_t *vol)
{
    if (!vol) return ERR_PARAM;
    *vol = s_volume;
    return ERR_OK;
}

/* 设置音量（委托给音频设备） */
int audio_svc_set_volume(uint8_t vol)
{
    s_volume = vol;
    if (s_cfg.dev) {
        return audio_dev_set_volume(s_cfg.dev, vol);
    }
    return ERR_OK;  /* 设备尚未就绪时仅缓存 */
}
