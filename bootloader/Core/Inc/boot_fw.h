#ifndef BOOT_FW_H
#define BOOT_FW_H

#include <stdint.h>

#include "fw_meta.h"

typedef struct {
    uint8_t  valid;       /* App 可启动 */
    uint8_t  meta_valid;  /* 尾部 trailer 有效 */
    uint32_t version;     /* meta_valid 时有效 */
} boot_app_info_t;

typedef enum {
    BOOT_UPDATE_NONE       = 0,   /* 不需要升级 */
    BOOT_UPDATE_READY      = 1,   /* 找到可升级文件 */
    BOOT_UPDATE_NO_CARD    = -2,  /* 未检测到 SD 卡 */
    BOOT_UPDATE_MOUNT_FAIL = -3,  /* SD 卡检测到但 FatFs 挂载失败 */
    BOOT_UPDATE_NO_FILE    = -4,  /* 挂载成功但根目录没有 UPDATE.BIN */
    BOOT_UPDATE_BAD_FILE   = -5,  /* 文件存在但头/大小不合法 */
} boot_update_status_t;

/* 校验 App 向量表 + 尾部 trailer（CRC） */
int boot_fw_probe_app(boot_app_info_t *info);

/*
 * 检查 SD 根目录 UPDATE.BIN：
 *   返回 boot_update_status_t
 *   BOOT_UPDATE_READY 时 file_meta 有效
 */
int boot_fw_check_update(const boot_app_info_t *current, int force,
                         fw_meta_t *file_meta);

/* 最近一次 f_mount() 的 FRESULT，供状态日志使用 */
int boot_fw_get_mount_result(void);

/*
 * 执行升级（会重新校验整包 CRC，再擦写 App）：
 *   返回 1 = 成功
 *   返回 <0 = 失败（-2 文件 CRC 错，-3 擦除失败，-4 写入失败，-5 回读失败）
 */
int boot_fw_perform_update(const boot_app_info_t *current, const fw_meta_t *file_meta);

#endif /* BOOT_FW_H */
