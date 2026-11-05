#ifndef APP_PLAYER_SCAN_H
#define APP_PLAYER_SCAN_H

#include <stdint.h>

#define APP_PLAYER_SCAN_PATH_LEN  128u /**< 与播放器路径缓冲保持一致 */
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
 * @param   [out] path:      找到的完整路径
 * @param   [in]  size:      path 缓冲字节数
 * @retval  ERR_OK 找到；ERR_EMPTY 没有其他可播文件；ERR_NOT_FOUND 当前文件不在目录中
 * @retval  ERR_AGAIN 扫描已被取消；其他负值为目录读取失败
 * @note    只在音频任务串行调用；内部使用静态缓冲，不可重入，也不得在
 *          fs_svc_dir_walk 回调中调用。
 */
int app_player_scan_adjacent(const app_player_scan_ops_t *ops, const char *current,
                             int direction, uint8_t wrap, char *path, uint32_t size);

#endif /* APP_PLAYER_SCAN_H */
