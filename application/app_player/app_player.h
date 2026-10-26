#ifndef APP_PLAYER_H
#define APP_PLAYER_H

#include <stdint.h>

#include "audio_dev.h"
#include "audio_codec.h"

#define APP_PLAYER_NAME_LEN  128u  /**< 播放文件名缓冲大小 */

typedef enum {
    APP_PLAYER_IDLE = 0,   /**< 未播放 */
    APP_PLAYER_PREPARING,  /**< 正在准备 */
    APP_PLAYER_PLAYING,    /**< 正在播放 */
    APP_PLAYER_PAUSED,     /**< 已暂停 */
    APP_PLAYER_STOPPING,   /**< 正在停止 */
    APP_PLAYER_COMPLETED,  /**< 播放结束 */
    APP_PLAYER_ERROR,      /**< 播放失败 */
} app_player_state_t;

typedef enum {
    APP_PLAYER_MEDIA_ABSENT = 0, /**< 未插入介质 */
    APP_PLAYER_MEDIA_PENDING,    /**< 介质尚未就绪 */
    APP_PLAYER_MEDIA_READY,      /**< 介质可访问 */
} app_player_media_t;

/* 数值用于 player.mode 持久化；目录循环保留为默认值 0。 */
typedef enum {
    APP_PLAYER_MODE_DIRECTORY_LOOP = 0, /**< 当前目录首尾循环 */
    APP_PLAYER_MODE_SEQUENCE,           /**< 当前目录顺序播放，末曲后停止 */
    APP_PLAYER_MODE_SINGLE_LOOP,        /**< 单曲循环，手动仍可切歌 */
    APP_PLAYER_MODE_RANDOM,             /**< 随机起点向后查找，无播放历史 */
    APP_PLAYER_MODE_COUNT
} app_player_mode_t;

typedef struct {
    app_player_state_t state;             /**< 当前播放状态 */
    char name[APP_PLAYER_NAME_LEN];        /**< 文件名副本 */
    uint32_t track_id;                     /**< 曲目会话编号，防止旧界面请求定位新曲 */
    uint8_t seeking;                       /**< 定位请求处理中 */
    int seek_error;                        /**< 最近定位结果 */
    uint32_t position_ms;                  /**< 播放位置 */
    audio_meta_t meta;                     /**< UTF-8 元数据副本 */
    uint8_t volume;                        /**< 音量（0~33） */
    app_player_mode_t mode;                /**< 当前播放模式 */
    int error;                            /**< 播放错误码 */
} app_player_snapshot_t;

/**
 * @brief   绑定输出设备和存储卷，订阅卷移除事件
 * @param   [in] dev: 已初始化的音频设备
 * @param   [in] drive: 存储卷盘符
 * @retval  ERR_OK 成功；ERR_PARAM 参数无效；其他负值为初始化失败
 */
int app_player_init(audio_dev_base_t *dev, const char *drive);

/**
 * @brief   查询播放介质状态
 * @param   [out] media: 介质状态
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_BUSY 卷状态正在变化
 */
int app_player_get_media(app_player_media_t *media);

/**
 * @brief   从指定音频文件开始按当前模式播放，接受请求时复制路径
 * @param   [in] path: 完整文件路径
 * @retval  ERR_OK 已接受；ERR_BUSY 上一会话未结束；ERR_NOT_SUPPORT 格式未启用
 * @retval  ERR_RANGE 路径过长；ERR_NOT_READY 设备或介质未就绪
 */
int app_player_play(const char *path);

/**
 * @brief   请求停止，完成状态通过快照查询
 * @param   无
 * @retval  ERR_OK 请求已接受；ERR_NOT_READY 未播放
 */
int app_player_stop(void);

/**
 * @brief   请求下一曲；随机模式重新随机，其他模式按目录顺序首尾回绕
 * @param   无
 * @retval  ERR_OK 已接受；ERR_NOT_READY 当前不可切歌
 */
int app_player_next(void);

/**
 * @brief   请求上一曲；随机模式重新随机，不返回播放历史
 * @param   无
 * @retval  ERR_OK 已接受；ERR_NOT_READY 当前不可切歌
 */
int app_player_prev(void);

/**
 * @brief   切换播放与暂停
 * @param   无
 * @retval  ERR_OK 成功；ERR_NOT_READY 当前不可切换
 */
int app_player_toggle_pause(void);

/**
 * @brief   定位指定曲目会话，结果从快照读取
 * @param   [in] track_id: 发起预览时的曲目编号
 * @param   [in] position_ms: 目标毫秒位置
 * @retval  ERR_OK 已提交；ERR_NOT_READY 曲目已变化；其他负值为服务拒绝
 */
int app_player_seek(uint32_t track_id, uint32_t position_ms);

/**
 * @brief   设置逻辑音量
 * @param   [in] volume: 音量（0~33）
 * @retval  ERR_OK 成功；ERR_RANGE 超出范围
 */
int app_player_set_volume(uint8_t volume);

/**
 * @brief   读取当前逻辑音量
 * @param   [out] volume: 音量（0~33）
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_volume(uint8_t *volume);

/**
 * @brief   设置播放模式，不中断当前歌曲
 * @param   [in] mode: 播放模式，影响后续切歌和自然结束
 * @retval  ERR_OK 成功；ERR_RANGE 模式无效；ERR_NOT_READY 尚未初始化
 */
int app_player_set_mode(app_player_mode_t mode);

/**
 * @brief   读取当前播放模式
 * @param   [out] mode: 播放模式
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_mode(app_player_mode_t *mode);

/**
 * @brief   复制播放状态，不暴露内部对象
 * @param   [out] snapshot: 状态副本
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_snapshot(app_player_snapshot_t *snapshot);

#endif /* APP_PLAYER_H */
