#ifndef BOOT_FW_H
#define BOOT_FW_H

#include <stdint.h>

#include "fw_meta.h"

typedef struct {
    uint8_t  valid;          /* App 可启动 */
    uint8_t  meta_valid;     /* 尾部 trailer 和 App CRC 校验通过 */
    uint8_t  version_known;  /* 版本来自有效的 trailer 或直烧标记 */
    uint32_t version;        /* version_known 时有效，允许 0.0.0 */
} boot_app_info_t;

typedef enum {
    BOOT_UPDATE_NONE       = 0,   /* 不需要升级 */
    BOOT_UPDATE_READY      = 1,   /* 找到可升级文件 */
    BOOT_UPDATE_NO_CARD    = -2,  /* 未检测到 SD 卡 */
    BOOT_UPDATE_MOUNT_FAIL = -3,  /* SD 卡已插入，挂载失败或检查超时 */
    BOOT_UPDATE_NO_FILE    = -4,  /* 挂载成功但根目录没有 UPDATE.BIN */
    BOOT_UPDATE_BAD_FILE   = -5,  /* 文件存在但头/大小不合法 */
} boot_update_status_t;

/* 校验 App 向量表和 trailer（CRC）。无 trailer 时尝试读取直烧版本。 */
int boot_fw_probe_app(boot_app_info_t *info);

/*
 * 在单次读卡预算内检查 SD 根目录 UPDATE.BIN。
 * 可启动但版本未知的旧 App 仅在 force 非零时接受升级。
 *   返回 boot_update_status_t
 *   BOOT_UPDATE_READY 时 file_meta 有效
 */
int boot_fw_check_update(const boot_app_info_t *current, int force,
                         fw_meta_t *file_meta);

/* 最近一次挂载结果或读卡超时状态，供恢复界面日志使用 */
int boot_fw_get_mount_result(void);

/*
 * 执行升级。擦除前核对上次扫描的文件头，校验整包 CRC 并定位到正文。
 *   返回 1 = 成功
 *   返回 <0 = 失败（-1 参数或挂载，-2 文件检查，-3 擦除，-4 读写，
 *                    -5 回读校验，-6 尾部元数据提交或最终校验）
 */
int boot_fw_perform_update(const boot_app_info_t *current, const fw_meta_t *file_meta);

#endif /* BOOT_FW_H */
