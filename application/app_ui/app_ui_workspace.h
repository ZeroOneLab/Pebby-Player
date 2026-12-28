/**
 * @file    app_ui_workspace.h
 * @brief   前台页面共用的静态缓冲区
 */

#ifndef APP_UI_WORKSPACE_H
#define APP_UI_WORKSPACE_H

#include "app_config.h"
#include "app_ui.h"
#if APP_PLAYER_EN
#include "audio_codec.h"
#define PLAYER_ARTIST_BYTES   sizeof(((audio_meta_t *)0)->artist)
#define PLAYER_TITLE_SEPARATOR " - "
#endif

#define EBOOK_PATH_BYTES    APP_MEDIA_PATH_BYTES
#define EBOOK_ROWS          4u
#define EBOOK_ROW_BYTES     32u
#define EBOOK_READ_BYTES    256u  /**< 首尾指纹的固定采样长度，不能跟随元数据缓存变化 */
#define EBOOK_IO_BYTES      (EBOOK_PATH_BYTES + 40u) /**< 最大索引头 */
#define EBOOK_LINE_BYTES    64u
#define EBOOK_HISTORY       32u

/* 仅前台 UI 任务使用。切换应用后原内容失效，进入页面时重新装载。
 * 后台播放、异步请求、歌词解码和持久状态均不得引用这块空间。 */
typedef union {
    struct {
        char path[EBOOK_PATH_BYTES];
        /* 索引扫描期间同时保留输入和章节行。读写整条元数据只发生在扫描之外。 */
        union {
            uint8_t buffer[EBOOK_IO_BYTES];
            struct {
                uint8_t input[EBOOK_IO_BYTES - EBOOK_LINE_BYTES];
                char line[EBOOK_LINE_BYTES];
            } scan;
        } io;
        char rows[EBOOK_ROWS][EBOOK_ROW_BYTES];
        uint32_t history[EBOOK_HISTORY];
    } book;
#if APP_PLAYER_EN
    struct {
        char action_path[APP_MUSIC_PATH_BYTES];
        char heading[APP_MUSIC_PATH_BYTES + PLAYER_ARTIST_BYTES + sizeof(PLAYER_TITLE_SEPARATOR) - 1u];
        char artist[PLAYER_ARTIST_BYTES];
    } music;
#endif
    uint64_t game[(APP_UI_GAME_BYTES + 7u) / 8u];
} app_ui_workspace_t;

extern app_ui_workspace_t g_app_ui_workspace;

#endif
