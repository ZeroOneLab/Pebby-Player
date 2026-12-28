/**
 * @file    app_favorites.h
 * @brief   SD 卡收藏与自建歌单共用的路径索引
 */

#ifndef APP_FAVORITES_H
#define APP_FAVORITES_H

#include <stdint.h>

#define APP_PLAYLIST_FAVORITES 0u      /**< 已有收藏文件 */
#define APP_PLAYLIST_MAX 8u            /**< 自建歌单 ID 为 1 至 8 */
#define APP_PLAYLIST_NONE UINT8_MAX    /**< 普通目录播放 */
#define APP_FAVORITES_MAX 128u         /**< 每份列表上限；共用 256 字节索引 */
#define APP_FAVORITES_NONE UINT16_MAX  /**< 无曲目记录 */

typedef enum {
    APP_PLAYLIST_CREATE,
    APP_PLAYLIST_ADD,
    APP_PLAYLIST_REMOVE,
    APP_PLAYLIST_DELETE,
    APP_PLAYLIST_TOGGLE /**< 仅供收藏双击使用 */
} app_playlist_action_t;

/* ID 对应目录位图的第 id - 1 位。查询及操作均可绑定本次挂载。 */
int app_playlist_catalog(uint32_t generation, uint8_t *mask);
int app_playlist_count(uint8_t id, uint16_t *count);
int app_playlist_get(uint8_t id, uint16_t index, char *path, uint32_t size, uint16_t *record);
/* 比较 FAT 路径或文件名。忽略 ASCII 大小写，其他 UTF-8 字节原样比较。 */
uint8_t app_playlist_same_path(const char *a, const char *b);
int app_playlist_find(uint8_t id, const char *path, uint16_t *index, uint16_t *record);
int app_playlist_find_on_media(uint8_t id, uint32_t generation, const char *path,
                               uint16_t *index, uint16_t *record);
/* draw(n) 返回 [0,n) 序号，须在歌单锁内无阻塞运行。随机与相邻选曲的 path
 * 至少 APP_MUSIC_PATH_BYTES 字节，随机选曲的 current 和 path 必须独立。 */
int app_playlist_random(uint8_t id, const char *current, uint32_t (*draw)(uint32_t),
                        char *path, uint16_t *record);
int app_playlist_adjacent(uint8_t id, uint16_t current, int direction, uint8_t wrap,
                          char *path, uint16_t *record);

/* 创建使用 APP_PLAYLIST_NONE；添加和移出须传入完整歌曲路径。
 * 收藏列表允许显式移出，已被移出的路径不会再加入，结果由 app_playlist_result 领取。 */
int app_playlist_request(uint8_t id, app_playlist_action_t action, const char *path,
                         uint32_t generation);
int app_playlist_result(uint8_t *id, app_playlist_action_t *action, int *result);

/**
 * @brief   创建收藏互斥锁，不读取 SD 卡
 * @param   无
 * @retval  ERR_OK 成功；ERR_NO_MEM 锁分配失败
 */
int app_favorites_init(void);

/**
 * @brief   查询收藏数量，首次访问本次挂载时恢复索引
 * @param   [out] count: 收藏数量
 * @retval  ERR_OK 成功；其他 ERR_* 介质、内存或格式错误
 */
int app_favorites_count(uint16_t *count);

/**
 * @brief   读取一项收藏的完整路径
 * @param   [in] index: 收藏序号，从 1 开始
 * @param   [out] path: 路径缓冲区
 * @param   [in] size: 缓冲区字节数
 * @param   [out] record: 可为 NULL；本次播放期间稳定的记录编号
 * @retval  ERR_OK 成功；ERR_RANGE 序号或缓冲区越界；其他 ERR_* 读取失败
 * @note    记录编号在无播放会话的文件整理后改变，不用于掉电保存。
 */
int app_favorites_get(uint16_t index, char *path, uint32_t size, uint16_t *record);

/**
 * @brief   按完整路径查找收藏，ASCII 大小写不敏感
 * @param   [in] path: 歌曲路径
 * @param   [out] index: 可为 NULL；命中时为 1 起的序号
 * @param   [out] record: 可为 NULL；命中时为记录编号
 * @retval  ERR_OK 找到；ERR_NOT_FOUND 未收藏；其他 ERR_* 查询失败
 */
int app_favorites_find(const char *path, uint16_t *index, uint16_t *record);

/**
 * @brief   按收藏顺序选择相邻项，当前记录已移除时仍能找到后继
 * @param   [in] current: 当前记录编号
 * @param   [in] direction: 正数下一首，负数上一首，零仅查询当前项
 * @param   [in] wrap: 非零允许首尾回绕
 * @param   [out] path: 至少 APP_MUSIC_PATH_BYTES 字节的路径缓冲区
 * @param   [out] record: 选中的记录编号
 * @retval  ERR_OK 成功；ERR_EMPTY 无候选；其他 ERR_* 读取失败
 */
int app_favorites_adjacent(uint16_t current, int direction, uint8_t wrap,
                            char *path, uint16_t *record);

/**
 * @brief   复制并绑定本次挂载的收藏切换请求，不在调用处写卡
 * @param   [in] path: 至多 APP_MUSIC_PATH_BYTES - 1 字节的完整歌曲路径
 * @retval  ERR_OK 已提交；ERR_BUSY 前次请求未领取；其他 ERR_* 请求无效
 */
int app_favorites_request(const char *path);

/**
 * @brief   由现有应用循环执行一项收藏或歌单请求
 * @param   无
 * @retval  无
 * @note    任务上下文调用；不持有播放器快照锁，结果由 UI 领取。
 */
void app_favorites_update(void);

/**
 * @brief   领取异步收藏结果，未完成时保留请求
 * @param   [out] selected: 成功时的收藏状态
 * @param   [out] result: 写入或查询结果
 * @retval  ERR_OK 结果已领取；ERR_AGAIN 尚无结果；ERR_NOT_READY 未初始化
 */
int app_favorites_result(uint8_t *selected, int *result);

/**
 * @brief   达到阈值时整理一份列表，仅在播放会话已释放时调用
 * @param   无
 * @retval  无
 * @note    调用方须阻止新播放会话并发开始；双文件交替提交，失败保留原文件。
 */
void app_favorites_compact(void);

#endif /* APP_FAVORITES_H */
