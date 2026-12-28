#ifndef APP_PLAYER_H
#define APP_PLAYER_H

#include <stdint.h>

#include "audio_svc.h"

#define APP_PLAYER_LYRIC_OFFSET_MAX_MS 2000 /**< 用户歌词偏移上限（ms） */
#define APP_PLAYER_TIMER_MAX_MINUTES 90u /**< 一次性定时上限，分钟 */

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
    APP_PLAYER_MODE_DIRECTORY_LOOP = 0, /**< 在当前播放范围内首尾循环 */
    APP_PLAYER_MODE_SEQUENCE,           /**< 按当前范围顺序播放，末曲后停止 */
    APP_PLAYER_MODE_SINGLE_LOOP,        /**< 单曲循环，手动仍可切歌 */
    APP_PLAYER_MODE_RANDOM,             /**< 随机播放，前后共用三首历史 */
    APP_PLAYER_MODE_COUNT
} app_player_mode_t;

/* 与 mode 正交的播放范围；数值用于 player.scope 持久化。 */
typedef enum {
    APP_PLAYER_SCOPE_FOLDER = 0, /**< 只播放当前文件所在目录 */
    APP_PLAYER_SCOPE_RECURSIVE,  /**< 从卡根递归播放全部目录 */
    APP_PLAYER_SCOPE_COUNT
} app_player_scope_t;

/** 播放页显示标志，可组合。歌词和频谱同显时快照自动包含同行标志。 */
#define APP_PLAYER_DISPLAY_LYRIC    0x01u
#define APP_PLAYER_DISPLAY_SPECTRUM 0x02u
#define APP_PLAYER_DISPLAY_INLINE   0x04u
#define APP_PLAYER_DISPLAY_CONTENT  (APP_PLAYER_DISPLAY_LYRIC | APP_PLAYER_DISPLAY_SPECTRUM)
#define APP_PLAYER_DISPLAY_DEFAULT  APP_PLAYER_DISPLAY_CONTENT
#define APP_PLAYER_DISPLAY_MASK     0x07u

typedef struct {
    app_player_state_t state;             /**< 当前播放状态 */
    uint32_t track_id;                     /**< 曲目会话编号，防止旧界面请求定位新曲 */
    uint8_t seeking;                       /**< 定位请求处理中 */
    uint8_t playlist_id;                   /**< 自建歌单 ID，0 表示普通播放或收藏 */
    int seek_error;                        /**< 最近定位结果 */
    uint32_t position_ms;                  /**< 播放位置 */
    audio_meta_t meta;                     /**< UTF-8 元数据副本 */
    uint8_t volume;                        /**< 音量（0~30） */
    app_player_mode_t mode;                /**< 当前播放模式 */
    app_player_scope_t scope;              /**< 当前播放范围 */
    uint8_t display_flags;                 /**< APP_PLAYER_DISPLAY_* 组合 */
    uint8_t favorites;                     /**< 非零表示后续选曲限定收藏列表 */
    int16_t lyric_offset_ms;               /**< 用户歌词偏移（ms，正=提前） */
    int error;                            /**< 播放错误码 */
    audio_failure_stage_t error_stage;     /**< 播放失败阶段 */
    uint8_t card_removed;                 /**< 播放期间检测到拔卡 */
    uint32_t file_size;                   /**< 包含文件头和标签的总字节数，0 表示未知 */
} app_player_snapshot_t;

typedef struct {
    uint32_t sequence;             /**< 最终失败序号，区分重复的同一错误码 */
    int error;                     /**< 最终播放错误 */
    audio_reject_info_t rejection; /**< 格式拒绝详情 */
    audio_failure_stage_t stage;   /**< 播放失败阶段 */
    uint8_t card_removed;          /**< 播放期间检测到拔卡 */
} app_player_failure_t;

/**
 * @brief   非阻塞读取当前最终失败，用于前后台统一提醒
 * @param   [out] failure: 失败详情，只在 ERR_OK 时写入
 * @retval  ERR_OK 当前会话最终失败
 * @retval  ERR_EMPTY 当前没有最终失败
 * @retval  ERR_BUSY 快照锁忙
 * @retval  ERR_PARAM 输出为空
 * @retval  ERR_NOT_READY 播放器尚未初始化
 */
int app_player_get_failure(app_player_failure_t *failure);

typedef struct {
    uint16_t minutes;     /**< 剩余分钟，向上取整；尚未播放时为设定时长 */
    uint8_t finish_track; /**< 到时是否播完本曲 */
    uint8_t expired;      /**< 已到时，与关闭区分 */
    uint8_t running;      /**< 开播后计时，待开播的预设不扣时间 */
} app_player_timer_t;

/**
 * @brief   绑定输出设备和存储卷，订阅卷移除事件
 * @param   [in] dev: 已初始化的音频设备
 * @param   [in] drive: 存储卷盘符
 * @retval  ERR_OK 成功；ERR_PARAM 参数无效；其他负值为初始化失败
 */
int app_player_init(audio_dev_base_t *dev, const char *drive);

/**
 * @brief   提交立体声增强设置，不改变当前歌曲、音量或暂停状态
 * @param   [in] strength: 0 关闭，1~7 逐级增强，步长 1；不是 dB
 * @retval  ERR_OK 已接受；ERR_BUSY 更新中；ERR_RANGE 越界；ERR_NOT_READY 未初始化
 * @note    结果通过 get_stereo_strength 查询；空闲时仅记录，下次启播应用。
 */
int app_player_set_stereo_strength(uint8_t strength);

/**
 * @brief   读取已确认的增强值和异步应用结果
 * @param   [out] strength: 已确认值，失败时不提交新值
 * @param   [out] pending: 可为 NULL；非 0 表示应用中
 * @param   [out] result: 可为 NULL；最近应用结果，ERR_HW 表示恢复未确认
 * @retval  ERR_OK 查询成功；ERR_PARAM strength 为空；ERR_NOT_READY 未初始化
 */
int app_player_get_stereo_strength(uint8_t *strength, uint8_t *pending, int *result);

/**
 * @brief   查询播放介质状态
 * @param   [out] media: 介质状态
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_BUSY 卷状态正在变化
 */
int app_player_get_media(app_player_media_t *media);

/** @brief 停止使用已不可访问的介质，并记录是否检测到拔卡。 */
void app_player_media_lost(app_player_media_t media);

/**
 * @brief   播放指定文件；同曲不重播，其他曲目在旧会话释放后切换
 * @param   [in] path: 完整文件路径
 * @retval  ERR_OK 已接受；ERR_BUSY 正在准备、切换、停止或定时已到；ERR_NOT_SUPPORT 格式未启用
 * @retval  ERR_RANGE 路径过长；ERR_NOT_READY 设备或介质未就绪
 */
int app_player_play(const char *path);

/**
 * @brief   从收藏列表播放路径，同曲只切换选曲来源，不重播
 * @param   [in] path: 已收藏的完整路径
 * @retval  ERR_OK 已接受；ERR_NOT_FOUND 已移除；其他 ERR_* 同 play 或收藏读取错误
 */
int app_player_play_favorite(const char *path);

/** 从指定挂载上的自建歌单选歌。 */
int app_player_play_playlist(const char *path, uint8_t id, uint32_t generation);

/** 播放或待切换到该歌单时拒绝删除。 */
int app_player_delete_playlist(uint8_t id, uint32_t generation);

/** 返回非零表示文件扩展名受播放器支持。 */
uint8_t app_player_path_playable(const char *path);

/**
 * @brief   查询指定曲目会话的收藏状态
 * @param   [in] track_id: UI 正在展示的会话编号
 * @param   [out] selected: 是否已收藏
 * @retval  ERR_OK 成功；ERR_NOT_READY 会话已变化；其他 ERR_* 收藏读取失败
 */
int app_player_favorite_status(uint32_t track_id, uint8_t *selected);

/**
 * @brief   提交指定曲目会话的收藏切换请求
 * @param   [in] track_id: 双击时展示的会话编号
 * @retval  ERR_OK 已提交；ERR_NOT_READY 会话已变化或不可收藏；ERR_BUSY 前次请求未完成
 * @note    只复制路径，写入由现有应用循环执行；结果由收藏模块领取。
 */
int app_player_favorite_request(uint32_t track_id);

/**
 * @brief   请求停止播放，供后台介质管理使用
 * @param   无
 * @retval  ERR_OK 请求已接受；ERR_NOT_READY 未播放
 */
int app_player_stop(void);

/** @brief 请求停止播放并跟踪清理结果，供用户界面使用。 */
int app_player_request_stop(void);

/** @brief 查询最近一次接受的停止请求。ERR_OK 时 result 为清理结果，ERR_AGAIN 表示处理中。 */
int app_player_get_stop_result(int *result);

/**
 * @brief   查询播放会话是否仍占用，含准备、暂停、切歌与停止清理
 * @param   无
 * @return  1 占用；0 已释放或尚未初始化。仅为状态快照，不用于跨任务资源预占。
 */
uint8_t app_player_is_busy(void);

/** @brief 空闲时为 USB 声卡保留音频输出；释放前拒绝新的本地播放。 */
int app_player_reserve_usb_audio(uint8_t reserve);

/**
 * @brief   检查停止定时并保存停稳后的统计，由现有应用循环周期调用
 * @param   无
 * @retval  无
 */
void app_player_update(void);

/**
 * @brief   查询累计听歌时长（秒），按已提交播放进度统计，不计定位跳转
 * @param   [out] seconds: 累计秒数；上限 UINT32_MAX 饱和
 * @retval  ERR_OK 成功；ERR_PARAM 空指针；ERR_NOT_READY 未初始化
 */
int app_player_get_listening_time(uint32_t *seconds);

/**
 * @brief   启动时恢复累计秒数，不供用户编辑
 * @param   [in] seconds: 从持久化读取的累计秒数
 * @retval  ERR_OK 成功；ERR_BUSY 会话占用；ERR_NOT_READY 未初始化
 */
int app_player_restore_listening_time(uint32_t seconds);

/**
 * @brief   停止清理完成后保存累计秒数；未初始化或持久化关闭时无需写入
 * @param   无
 * @retval  ERR_OK 成功；ERR_BUSY 会话占用；其他为初始化或存储错误
 */
int app_player_save_listening_time(void);

/**
 * @brief   仅供恢复出厂：删除累计记录成功后清零 RAM，失败不清零
 * @param   无
 * @retval  ERR_OK 成功；ERR_BUSY 会话占用；其他为初始化或存储错误
 */
int app_player_reset_listening_time(void);

/**
 * @brief   设置一次性剩余时间；播放中从本次设置计时，未播放时等首次开始
 * @param   [in] minutes: 0 取消但不停止音乐，1~90 为剩余分钟
 * @param   [in] finish_track: 0 到时立即停止，1 播完本曲；暂停到时仍立即停止
 * @retval  ERR_OK 成功；ERR_RANGE 参数无效；ERR_BUSY 正在结束；ERR_NOT_READY 未初始化
 * @note    不持久化；退出页面、换歌和暂停不重置，播放序列结束或停止后取消。
 */
int app_player_set_stop_timer(uint16_t minutes, uint8_t finish_track);

/**
 * @brief   修改到期策略，不重置计时；已到时切为立即停止会结束播放
 * @param   [in] finish_track: 0 立即停止，1 播完本曲
 * @retval  ERR_OK 成功；ERR_RANGE 参数无效；ERR_NOT_READY 未初始化
 */
int app_player_set_finish_track(uint8_t finish_track);

/**
 * @brief   读取一次性定时状态，区分关闭和已到时播完本曲
 * @param   [out] timer: 状态副本
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 未初始化
 */
int app_player_get_stop_timer(app_player_timer_t *timer);

/** @brief 提取真正结束的定时停止事件，并在 Stop 期间保持播放器空闲。 */
uint8_t app_player_take_timed_stop(void);
int app_player_hold_idle(void);
void app_player_release_idle(void);

/**
 * @brief   请求下一曲；随机模式先沿历史前进，到最新后随机，其他模式按当前范围顺序首尾回绕
 * @param   无
 * @retval  ERR_OK 已接受；ERR_NOT_READY 当前不可切歌
 * @note    文件夹随机遵循播放范围，收藏和歌单只在当前列表中随机。
 */
int app_player_next(void);

/**
 * @brief   请求上一曲；随机时最多回溯三首，到最早时保持当前播放
 * @param   无
 * @retval  ERR_OK 已接受；ERR_NOT_READY 当前不可切歌
 * @retval  ERR_EMPTY 随机播放已到最早记录，未请求停止音频
 * @note    选择「全部文件夹」时，按顺序查找上一曲可跨目录回到前一子树的最后一首。
 */
int app_player_prev(void);

/**
 * @brief   切换播放与暂停
 * @param   无
 * @retval  ERR_OK 成功；ERR_NOT_READY 当前不可切换
 */
int app_player_toggle_pause(void);
/** 延迟的中键单击只对原来的曲目生效。 */
int app_player_toggle_track(uint32_t track_id);

/**
 * @brief   设置当前会话的暂停状态，重复设置同一状态返回成功
 * @param   [in] paused: 非零暂停，0 恢复
 * @retval  ERR_OK 成功；ERR_NOT_READY 当前会话尚不能暂停或恢复
 */
int app_player_set_paused(uint8_t paused);

/**
 * @brief   定位指定曲目会话，结果从快照读取
 * @param   [in] track_id: 发起预览时的曲目编号
 * @param   [in] position_ms: 目标毫秒位置
 * @retval  ERR_OK 已提交；ERR_NOT_READY 曲目已变化；其他负值为服务拒绝
 */
int app_player_seek(uint32_t track_id, uint32_t position_ms);

/**
 * @brief   定位执行时正在播放或暂停的曲目，结果从快照读取
 * @param   [in] position_ms: 目标毫秒位置
 * @retval  ERR_OK 已提交；ERR_NOT_READY 当前不可定位；其他负值为服务拒绝
 */
int app_player_seek_current(uint32_t position_ms);

/**
 * @brief   设置逻辑音量
 * @param   [in] volume: 音量（0~30）
 * @retval  ERR_OK 成功；ERR_RANGE 超出范围
 */
int app_player_set_volume(uint8_t volume);

/**
 * @brief   读取当前逻辑音量
 * @param   [out] volume: 音量（0~30）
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
 * @brief   设置播放范围，不中断当前歌曲
 * @param   [in] scope: 播放范围，影响后续自然结束和手动切歌
 * @retval  ERR_OK 成功；ERR_RANGE 范围无效；ERR_NOT_READY 尚未初始化
 * @note    范围适用于文件夹顺序、循环、随机及单曲循环时的手动切歌。
 */
int app_player_set_scope(app_player_scope_t scope);

/**
 * @brief   读取当前播放范围
 * @param   [out] scope: 播放范围
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_scope(app_player_scope_t *scope);

/**
 * @brief   设置播放页显示标志，不中断当前歌曲
 * @param   [in] flags: APP_PLAYER_DISPLAY_* 组合；0 表示仅显示曲目信息
 * @retval  ERR_OK 成功；ERR_RANGE 含未知标志；ERR_NOT_READY 尚未初始化
 * @note    同时显示歌词和频谱时，快照将歌名和歌手合为一行，保留用户原来的排版偏好。
 */
int app_player_set_display_flags(uint8_t flags);

/**
 * @brief   读取播放页显示标志
 * @param   [out] flags: 用户选择的 APP_PLAYER_DISPLAY_* 组合，同行位保留原偏好
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_display_flags(uint8_t *flags);

/**
 * @brief   设置用户歌词偏移，不重载歌词
 * @param   [in] offset_ms: -2000~2000 ms，正值让歌词提前
 * @retval  ERR_OK 成功；ERR_RANGE 超出范围；ERR_NOT_READY 尚未初始化
 */
int app_player_set_lyric_offset(int16_t offset_ms);

/**
 * @brief   读取用户歌词偏移
 * @param   [out] offset_ms: 偏移毫秒
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_lyric_offset(int16_t *offset_ms);

/**
 * @brief   复制当前播放文件路径，供歌词侧车文件定位
 * @param   [out] path: 输出缓冲区
 * @param   [in]  size: 缓冲区字节数
 * @retval  ERR_OK 成功；ERR_PARAM 参数无效；ERR_NOT_FOUND 当前无路径；
 *          ERR_RANGE 缓冲区不足；ERR_NOT_READY 尚未初始化
 * @note    只在曲目切换/歌词加载时调用，避免在绘制回调中复制长路径。
 */
int app_player_copy_path(char *path, uint32_t size);
int app_player_copy_track_path(char *path, uint32_t size, uint32_t track_id);

/**
 * @brief   查询音频读取等待文件系统锁的最长时间
 * @param   [in] reset: 非零时返回清零前的值，并重新开始统计
 * @return  最长等待毫秒数。Shell 关闭或尚无等待记录时返回 0。
 */
uint32_t app_player_read_wait_max(uint8_t reset);

/**
 * @brief   复制播放状态，不含文件名；换曲时可按 track_id 单独复制完整路径
 * @param   [out] snapshot: 状态副本
 * @retval  ERR_OK 成功；ERR_PARAM 输出参数为空；ERR_NOT_READY 尚未初始化
 */
int app_player_get_snapshot(app_player_snapshot_t *snapshot);

#endif /* APP_PLAYER_H */
