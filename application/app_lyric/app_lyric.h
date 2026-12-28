/**
 * @file    app_lyric.h
 * @brief   流式 LRC 歌词读取与当前句时间查询
 */

#ifndef APP_LYRIC_H
#define APP_LYRIC_H

#include <stdint.h>

/** 单行歌词文本缓冲，含结尾 '\0'。 */
#define APP_LYRIC_LINE_BYTES  96u

/** 当前句的歌词时间信息；只在 UI 任务查询。 */
typedef struct {
    uint32_t elapsed_ms;  /**< 本句已过时间，包含文件 offset；最大 UINT32_MAX */
    uint32_t duration_ms; /**< 到下一时间行的间隔；没有下一行时为 0 */
} app_lyric_timing_t;

/**
 * @brief   在音频同目录查找 .lrc 并预读首句
 * @param   [in] audio_path: 当前播放文件完整路径
 * @param   [in] title: 标签歌名，可为 NULL 或空字符串
 * @param   [in] artist: 标签歌手，可为 NULL 或空字符串
 * @retval  ERR_OK 已预读首句
 * @retval  ERR_AGAIN 已打开，调用 app_lyric_update 继续查找首句
 * @retval  ERR_NOT_FOUND 没有匹配的歌词文件
 * @retval  ERR_RANGE 音频或同名 .lrc 路径超长，过长的备选名会跳过
 * @retval  ERR_FRAME 没有有效歌词
 * @retval  ERR_IO 读取失败
 * @retval  其他 ERR_* 参数或文件操作失败
 * @note    依次尝试同名、同名加“-歌词”、文件名分隔符变体，最后用标签歌名+歌手兜底。
 *          支持“-”、空格和“ - ”分隔；文件保持打开，只在 UI 任务调用。
 */
int app_lyric_open(const char *audio_path, const char *title, const char *artist);

/**
 * @brief   关闭歌词文件并清空当前行
 * @param   无
 * @retval  无
 */
void app_lyric_close(void);

/**
 * @brief   释放歌词文件句柄，保留解析状态供续读
 * @param   无
 * @retval  ERR_OK 可调用 app_lyric_resume
 * @retval  ERR_NOT_READY 没有可恢复的歌词流
 * @retval  其他 ERR_* 关闭文件失败
 * @note    仅限 UI 任务。挂起期间不得推进歌词。
 */
int app_lyric_suspend(void);

/**
 * @brief   恢复挂起的歌词流
 * @param   无
 * @retval  ERR_OK 已恢复保存的文件游标
 * @retval  ERR_NOT_READY 无挂起状态或文件系统版本已变化
 * @retval  其他 ERR_* 打开或定位失败
 * @note    仅限 UI 任务。失败后可用 app_lyric_open 重新查找歌词。
 */
int app_lyric_resume(void);

/**
 * @brief   按播放位置推进到当前歌词行
 * @param   [in]  position_ms: 当前播放位置
 * @param   [out] changed: 本轮是否改变当前句，可为 NULL
 * @retval  ERR_OK 已推进到指定播放位置
 * @retval  ERR_AGAIN 本轮解析预算用尽，保留进度供下次调用
 * @retval  ERR_NOT_READY 歌词流未打开
 * @retval  ERR_FRAME 文件中没有有效歌词
 * @retval  其他 ERR_* 歌词读取或定位失败
 * @note    position_ms 可先叠加用户偏移，文件 offset 由模块内部处理。
 *          正常前进每次只读取必要的后续行；回退到当前句之前时从文件头重扫。
 *          带时间戳的空行同样参与换句，其文本为空。
 */
int app_lyric_update(uint32_t position_ms, uint8_t *changed);

/**
 * @brief   返回当前歌词文本；尚未到第一行时返回空字符串
 * @param   无
 * @return  模块持有的只读文本，下次 open、update 或 close 前有效。
 */
const char *app_lyric_current(void);

/**
 * @brief   返回已预读的下一时间行，不执行文件 I/O
 * @param   无
 * @return  模块持有的只读文本，下次 open、update 或 close 前有效。
 * @note    无下一行或下一行为带时间戳的空行时返回空字符串；只在 UI 任务调用。
 */
const char *app_lyric_next(void);

/**
 * @brief   查询当前句的已过时间和到下一行的间隔，不执行文件 I/O
 * @param   [in] position_ms: 与最近一次 update 相同的位置，包含用户偏移
 * @param   [out] timing: 当前句时间信息；失败时不修改
 * @retval  ERR_OK 查询成功
 * @retval  ERR_PARAM 输出参数为空
 * @retval  ERR_NOT_READY 文件未打开或尚未到第一句
 * @retval  其他 ERR_* 歌词读取失败
 * @note    文件 offset 由模块内部叠加；须先以相同位置调用 update。
 */
int app_lyric_get_timing(uint32_t position_ms, app_lyric_timing_t *timing);

#endif /* APP_LYRIC_H */
