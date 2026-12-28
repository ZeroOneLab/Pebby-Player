#ifndef APP_PLAYER_SCAN_H
#define APP_PLAYER_SCAN_H

#include <stdint.h>

#include "app_config.h"

#define APP_PLAYER_SCAN_PATH_LEN  APP_MUSIC_PATH_BYTES
#define APP_PLAYER_SCAN_MAX_DEPTH 10u  /**< 与文件浏览器最大目录深度一致 */

/** @brief 判断目录条目是否为可播放文件，参数为文件名。 */
typedef uint8_t (*app_player_scan_playable_fn_t)(const char *name);

/** @brief 返回非 0 表示停止或拔卡；定时到期会先置停止标志。 */
typedef uint8_t (*app_player_scan_abort_fn_t)(void);

/** @brief 扫描依赖，由播放器注入；root 为裸盘符（如 "0:"），不要带结尾斜杠。 */
typedef struct {
    const char *root;
    app_player_scan_playable_fn_t is_playable;
    app_player_scan_abort_fn_t aborted;
} app_player_scan_ops_t;

/**
 * @brief   按目录顺序查找当前曲目的上一首或下一首
 * @param   [in]  ops:       扫描依赖，整个调用期间有效
 * @param   [in]  current:   当前文件完整路径
 * @param   [in]  direction: 正数向后，负数向前
 * @param   [in]  wrap:      非 0 时在卷首/卷尾回绕
 * @param   [out] path:      遍历工作区兼结果缓冲，与 current 不得重叠
 * @param   [in]  size:      path 缓冲字节数
 * @retval  ERR_OK 找到；ERR_EMPTY 无匹配；ERR_NOT_FOUND 当前文件不在目录中
 * @retval  ERR_RANGE 当前路径过长或层级过深
 * @retval  ERR_AGAIN 扫描已被取消；其他负值为目录读取失败
 * @note    只在音频任务串行调用，禁止在 fs_svc_dir_walk 回调中调用。
 */
int app_player_scan_adjacent(const app_player_scan_ops_t *ops, const char *current,
                             int direction, uint8_t wrap, char *path, uint32_t size);

/** 对全卡可播曲目等概率抽样。path 至少有 APP_PLAYER_SCAN_PATH_LEN 字节，
 *  与 current 不得重叠。revision 为当前随机播放历史代次，播放序列变化时
 *  作废预取结果。预取池跨次复用，仅在音频任务内串行调用。 */
int app_player_scan_random(const app_player_scan_ops_t *ops, const char *current,
                           uint32_t revision, uint32_t (*draw)(uint32_t), char *path);

#endif /* APP_PLAYER_SCAN_H */
