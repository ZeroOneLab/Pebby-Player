#ifndef AUDIO_SVC_H
#define AUDIO_SVC_H

#include <stdint.h>

#include "audio_codec.h"
#include "audio_dev.h"

/**
 * @file    audio_svc.h
 * @brief   音频播放服务层——统一入口、格式无关、数据源无关
 */

/* ================================================================
 *  事件回调
 * ================================================================ */

typedef enum {
    AUDIO_EVT_META      = 0,  /**< 元数据提取完成，可调 get_info */
    AUDIO_EVT_STARTED   = 1,  /**< 解码循环已启动                */
    AUDIO_EVT_COMPLETED = 2,  /**< 播放正常结束                   */
    AUDIO_EVT_STOPPED   = 3,  /**< 用户主动停止                   */
    AUDIO_EVT_NEXT      = 4,  /**< 用户切下一曲                   */
    AUDIO_EVT_PREV      = 5,  /**< 用户切上一曲                   */
    AUDIO_EVT_ERROR     = 6,  /**< 解码错误，value=错误码          */
} audio_event_t;

/** @brief 播放事件回调 */
typedef void (*audio_event_cb_t)(audio_event_t event, int value);

/* ================================================================
 *  播放配置（值语义，内部拷贝）
 * ================================================================ */

typedef struct {
    audio_format_t      format;     /**< 编码格式（AUTO=自动探测）       */
    audio_read_fn_t     read;       /**< 数据读取回调（必须）             */
    audio_seek_fn_t     seek;       /**< 数据定位回调（NULL=不支持 seek） */
    void               *user_data;  /**< 回调透传参数                     */
    audio_dev_base_t   *dev;        /**< 音频输出设备（必须）             */
    audio_event_cb_t    on_event;   /**< 事件回调（必须）                 */
    int  (*prepare)(void *ud);      /**< 可选：解码任务入口钩子（在解码任务栈上调用） */
    void (*cleanup)(void *ud);      /**< 可选：解码任务出口钩子（必定调用）           */
} audio_play_config_t;

/* ================================================================
 *  公开 API
 * ================================================================ */

/* === 生命周期 === */

/**
 * @brief   初始化音频服务（创建常驻解码任务 + 播放信号量）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_NO_MEM   任务/信号量创建失败
 * @note    应在系统初始化阶段调用一次。
 */
int audio_svc_init(void);

/**
 * @brief   反初始化（通知常驻任务退出）
 * @param   无
 * @retval  ERR_OK       成功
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
 * @brief   停止播放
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
 * @brief   切下一曲（停止当前 → 触发 AUDIO_EVT_NEXT）
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  未在播放
 * @note    调用方在 NEXT 事件回调中执行切歌逻辑 + audio_svc_play()。
 */
int audio_svc_next(void);

/**
 * @brief   切上一曲（停止当前 → 触发 AUDIO_EVT_PREV）
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  未在播放
 * @note    调用方在 PREV 事件回调中执行切歌逻辑 + audio_svc_play()。
 */
int audio_svc_prev(void);

/* === 查询 === */

/**
 * @brief   获取播放器状态
 * @param   无
 * @retval  0  空闲（未播放）
 * @retval  1  播放中
 * @retval  2  已暂停
 * @note    线程安全，可从任意任务轮询。
 */
int audio_svc_get_state(void);

/**
 * @brief   获取实时播放位置
 * @param   [out] pos_ms: 输出位置（毫秒）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      pos_ms 为 NULL
 * @retval  ERR_NOT_READY  未在播放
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
int audio_svc_get_info(audio_meta_t **info);

/**
 * @brief   获取当前音量
 * @param   [out] vol: 输出音量（0=静音, 33=最大）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      vol 为 NULL
 */
int audio_svc_get_volume(uint8_t *vol);

/**
 * @brief   设置音量
 * @param   [in] vol:  音量值（0=静音, 33=最大）
 * @retval  ERR_OK         成功
 * @note    设备就绪前仅缓存，就绪后写入硬件。
 */
int audio_svc_set_volume(uint8_t vol);

#endif /* AUDIO_SVC_H */
