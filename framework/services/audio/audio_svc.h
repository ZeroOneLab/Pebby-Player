/**
 * @file    audio_svc.h
 * @brief   音频会话控制与解码输出接口
 */

#ifndef AUDIO_SVC_H
#define AUDIO_SVC_H

#include <stdint.h>

#include "audio_codec.h"
#include "audio_dev.h"

/* ================================================================
 *  事件回调
 * ================================================================ */

typedef enum {
    AUDIO_EVT_META      = 0,  /**< 元数据提取完成，可调 get_info */
    AUDIO_EVT_STARTED   = 1,  /**< 解码循环已启动                */
    AUDIO_EVT_COMPLETED = 2,  /**< 播放正常结束                   */
    AUDIO_EVT_STOPPED   = 3,  /**< 停止请求释放完成，value 为输出收尾结果 */
    AUDIO_EVT_ERROR     = 6,  /**< 播放错误，value=错误码          */
    AUDIO_EVT_SEEKED    = 7,  /**< 定位完成，value=结果；非终止事件 */
} audio_event_t;

/** @brief 播放事件回调；终止事件在资源释放后通知，可提交下一次播放。 */
typedef void (*audio_event_cb_t)(audio_event_t event, int value);

typedef enum {
    AUDIO_FAILURE_NONE = 0,
    AUDIO_FAILURE_OPEN,
    AUDIO_FAILURE_HEADER,
    AUDIO_FAILURE_DECODE,
    AUDIO_FAILURE_OUTPUT,
} audio_failure_stage_t;

typedef enum {
    AUDIO_STATE_IDLE = 0,       /**< 资源已释放，可提交新播放 */
    AUDIO_STATE_PREPARING,      /**< 请求已接受，正在准备 */
    AUDIO_STATE_PLAYING,        /**< 正在播放 */
    AUDIO_STATE_PAUSED,         /**< 已暂停 */
    AUDIO_STATE_STOPPING,       /**< 已请求停止，正在释放资源 */
} audio_state_t;

/* ================================================================
 *  播放配置（值语义，内部拷贝）
 * ================================================================ */

typedef struct {
    audio_dev_config_t  pcm_config; /**< 裸 PCM 的采样率、位宽和声道数；其他格式忽略 */
    audio_format_t      format;     /**< 编码格式（AUTO=自动探测）       */
    audio_read_fn_t     read;       /**< 数据读取回调（必须）             */
    audio_seek_fn_t     seek;       /**< 数据定位回调（NULL=不支持 seek） */
    void               *user_data;  /**< 回调透传参数                     */
    audio_dev_base_t   *dev;        /**< 音频输出设备（必须）             */
    audio_event_cb_t    on_event;   /**< 事件回调（必须）                 */
    int  (*prepare)(void *ud);      /**< 可选：准备数据源，在解码任务执行 */
    void (*cleanup)(void *ud);      /**< 可选：释放数据源，准备失败时也调用 */
} audio_play_config_t;

/* ================================================================
 *  公开 API
 * ================================================================ */

/* === 生命周期 === */

/**
 * @brief   初始化音频服务（创建常驻解码任务 + 播放信号量）
 * @param   on_idle 可选空闲回调。停止或暂停期间由解码任务周期调用，NULL 禁用。
 * @retval  ERR_OK       成功
 * @retval  ERR_NO_MEM   任务/信号量创建失败
 * @note    应在系统初始化阶段调用一次。
 */
int audio_svc_init(void (*on_idle)(void));

/**
 * @brief   反初始化（通知常驻任务退出）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_BUSY     解码任务中不可等待自身退出
 * @retval  ERR_TIMEOUT  任务尚未退出，可再次调用等待
 */
int audio_svc_deinit(void);

/* === 播放控制 === */

/**
 * @brief   启动播放（配置入槽 → 信号量唤醒常驻任务）
 * @param   [in] cfg:  播放配置（值拷贝，调用后可释放局部变量）
 * @retval  ERR_OK       已提交
 * @retval  ERR_BUSY     已有音频在播放
 * @retval  ERR_PARAM    参数无效
 * @note    codec 格式校验由解码任务在 prepare 之后执行；
 *          格式不支持时通过 AUDIO_EVT_ERROR 事件异步通知。
 */
int audio_svc_play(const audio_play_config_t *cfg);

/**
 * @brief   请求停止播放，资源释放后通知 AUDIO_EVT_STOPPED
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  未在播放
 */
int audio_svc_stop(void);

/**
 * @brief   暂停播放
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  未在播放
 * @note    UI 通过 audio_svc_get_state() 轮询获知暂停状态。
 */
int audio_svc_pause(void);

/**
 * @brief   恢复播放
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  未暂停
 * @note    UI 通过 audio_svc_get_state() 轮询获知恢复状态。
 */
int audio_svc_resume(void);

/**
 * @brief   异步定位，保留当前播放/暂停状态
 * @param   [in] position_ms: 目标毫秒位置，小于总时长
 * @retval  ERR_OK 已接受；ERR_BUSY 定位中；ERR_NOT_READY 当前不可定位
 * @retval  ERR_NOT_SUPPORT 无定位能力；ERR_RANGE 超过时长
 * @note    结果由 AUDIO_EVT_SEEKED 通知；I/O 等致命错误走 AUDIO_EVT_ERROR。
 */
int audio_svc_seek(uint32_t position_ms);

/* === 查询 === */

/**
 * @brief   获取播放器状态
 * @param   [out] state: 播放状态副本
 * @retval  ERR_OK     成功
 * @retval  ERR_PARAM  输出参数为空
 * @note    线程安全，可从任意任务轮询。
 */
int audio_svc_get_state(audio_state_t *state);

/**
 * @brief   获取最近提交的播放位置，结束后保留最终位置
 * @param   [out] pos_ms: 输出位置（毫秒）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      pos_ms 为 NULL
 * @note    线程安全，可从任意任务调用。
 */
int audio_svc_get_position(uint32_t *pos_ms);

/**
 * @brief   获取元数据副本
 * @param   [out] info: 输出元数据
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      info 为 NULL
 * @retval  ERR_NOT_READY  META 事件尚未触发
 */
int audio_svc_get_info(audio_meta_t *info);

/**
 * @brief   复制最近请求的格式拒绝详情，资源释放后仍可读取
 * @param   [out] detail: 拒绝原因与源文件实际参数
 * @retval  ERR_OK 成功
 * @retval  ERR_PARAM 输出参数为空
 * @note    新请求被接受时清零；NONE 表示没有详情，不替代 AUDIO_EVT_ERROR 错误码。
 */
int audio_svc_get_rejection(audio_reject_info_t *detail);

/** @brief 读取最近一次播放失败的阶段；接收新请求时清零。 */
audio_failure_stage_t audio_svc_get_failure_stage(void);

/**
 * @brief   获取当前音量
 * @param   [out] vol: 输出音量（0=静音, 30=最大）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      vol 为 NULL
 */
int audio_svc_get_volume(uint8_t *vol);

/**
 * @brief   设置音量
 * @param   [in] vol:  音量值（0=静音, 30=最大）
 * @retval  ERR_OK         成功
 * @retval  ERR_RANGE      超出音量范围
 * @note    本地播放与 USB 声卡共用，硬件由当前输出任务更新。
 */
int audio_svc_set_volume(uint8_t vol);

/** 开机与恢复出厂时一次提交档位和模式，避免输出任务读到中间状态。 */
int audio_svc_set_volume_config(uint8_t vol, audio_volume_mode_t mode);

audio_volume_mode_t audio_svc_get_volume_mode(void);
int audio_svc_set_volume_mode(audio_volume_mode_t mode);

/** 仅当前输出任务调用。一次读取档位和模式，驱动跳过已应用的设置。 */
int audio_svc_apply_volume(audio_dev_base_t *dev);

/**
 * @brief   提交硬件立体声增强设置，不改变播放位置或暂停状态
 * @param   [in] strength: 0 关闭，1~7 逐级增强，步长 1；不是 dB
 * @retval  ERR_OK 已接受；ERR_BUSY 上次更新尚未完成；ERR_RANGE 越界
 * @note    播放中由当前输出任务应用；空闲时仅记录，启播前应用。
 *          已接受不等于硬件成功，结果通过 get_stereo_strength 查询。
 */
int audio_svc_set_stereo_strength(uint8_t strength);

/**
 * @brief   原子读取已确认的增强设置和最近应用结果
 * @param   [out] strength: 已确认等级；更新失败时保持上次确认值
 * @param   [out] pending: 可为 NULL；非 0 表示任务尚在处理，result 暂不可判定
 * @param   [out] result: 可为 NULL；最近硬件更新错误码，ERR_HW 表示恢复未确认
 * @retval  ERR_OK 已取得快照；ERR_PARAM strength 为空
 * @note    空闲确认值尚未写硬件；启播时会重新应用。更新错误不终止播放。
 */
int audio_svc_get_stereo_strength(uint8_t *strength, uint8_t *pending, int *result);

/** @brief 提交硬件声道模式，保留已确认的立体声增强档位。 */
int audio_svc_set_channel_mode(uint8_t mode);

/** @brief 同时提交两项硬件设置，用于初始化与恢复默认值。 */
int audio_svc_set_output_effects(audio_dev_output_effects_t effects);

/** @brief 原子读取已确认设置、处理状态与最近硬件结果。 */
int audio_svc_get_output_effects(audio_dev_output_effects_t *effects, uint8_t *pending, int *result);

/** @brief 在 USB 输出任务中标记硬件输出开始或结束，用于路由音效更新。 */
void audio_svc_set_usb_output_active(uint8_t active);

/** @brief 由当前输出任务串行应用硬件音效设置。启播时 force=1，运行时 force=0。 */
void audio_svc_apply_output_effects(audio_dev_base_t *dev, uint8_t force);

#endif /* AUDIO_SVC_H */
