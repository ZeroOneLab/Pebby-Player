#ifndef APP_LYRIC_H
#define APP_LYRIC_H

#include <stdint.h>

/** 单行歌词文本缓冲，含结尾 '\0'。 */
#define APP_LYRIC_LINE_BYTES  96u

/**
 * @brief   打开音频对应的同名 .lrc 并解析到第一行歌词
 * @param   [in] audio_path: 当前播放文件完整路径
 * @retval  ERR_OK 已打开；ERR_NOT_FOUND 没有侧车文件；
 *          ERR_FRAME 没有有效歌词；ERR_IO 读取失败；其他文件错误
 * @note    文件保持打开，后续按播放位置顺序读取；只在 UI 任务调用。
 */
int app_lyric_open(const char *audio_path);

/**
 * @brief   关闭歌词文件并清空当前行
 * @param   无
 * @retval  无
 */
void app_lyric_close(void);

/**
 * @brief   按播放位置推进到当前歌词行
 * @param   [in]  position_ms: 当前播放位置
 * @param   [out] changed: 当前行是否变化，可为 NULL
 * @retval  ERR_OK 成功；ERR_NOT_READY 未打开；ERR_IO 读取失败
 * @note    正常前进每次只读取必要的后续行；检测到回退时从文件头重扫。
 */
int app_lyric_update(uint32_t position_ms, uint8_t *changed);

/**
 * @brief   返回当前歌词文本；尚未到第一行时返回空字符串
 * @param   无
 * @retval  指向模块静态缓冲的只读文本，下一次 update 前有效
 */
const char *app_lyric_current(void);

#endif /* APP_LYRIC_H */
