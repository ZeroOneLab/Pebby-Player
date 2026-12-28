/**
 * @file app_media.h
 * @brief 文件浏览与播放器遍历共用的介质规则。回调只比较名字，不访问 SD 卡。
 */
#ifndef APP_MEDIA_H
#define APP_MEDIA_H

#include "app_config.h"
#include "fs_svc.h"

static inline uint8_t app_media_directory(const char *name, uint8_t attributes, uint8_t root)
{
    if (attributes & (FS_DIR_ATTR_HIDDEN | FS_DIR_ATTR_SYSTEM)) return 0u;
    return !root || !fs_svc_path_equal(name, APP_SD_SYSTEM_NAME);
}

static inline uint8_t app_media_text(const char *path)
{
    const char *ext = fs_svc_file_get_type(path);
    return ext && fs_svc_path_equal(ext, "txt");
}

#endif
