/**
 * @file    fs_vol_svc.h
 * @brief   文件系统卷生命周期服务 —— 卷注册 + 热插拔监测 + 状态查询
 *
 * 职责：
 *  - 管理"存储介质 → 可读写卷"的生命周期，与文件系统后端无关（FATFS/LittleFS 均适用）
 *  - 固定卷（内部 Flash / SPI NOR）：服务启动时自动挂载，失败退避重试
 *  - 可热插拔卷（SD 卡 / USB 存储）：监测任务轮询 is_available()，插拔时自动挂载/卸载
 *  - 热插拔卷挂载失败后有限重试，确认插拔或交还本地时重新开始
 *  - 挂载/卸载通过 fs_svc_mount / fs_svc_unmount 抽象接口完成
 *  - 卷状态变化发布 EVENT_VOL_INSERTED / EVENT_VOL_REMOVED（data = 盘符字符串）
 *  - 可选 media_changed 回调通知介质在位状态；暂停本地挂载期间仍检测插拔
 *
 * 使用示例：
 *   static int  sd_init(void)     { return sd_dev_init(&s_sd_card.base); }
 *   static void sd_deinit(void)   { sd_dev_deinit(&s_sd_card.base); }
 *   static int  sd_available(void){ return sd_dev_is_available(&s_sd_card.base); }
 *
 *   static const fs_vol_dev_t s_sd_vol = {
 *       .drive = "0:", .init = sd_init, .deinit = sd_deinit,
 *       .is_available = sd_available, .hotplug = 1,
 *   };
 *   fs_vol_svc_register(&s_sd_vol);
 *   fs_vol_svc_init();
 *   ...
 *   if (fs_vol_svc_status("0:") == ERR_OK) { fs_svc_open("0:/data.txt", ...); }
 */

#ifndef FS_VOL_SVC_H
#define FS_VOL_SVC_H

#include <stdint.h>
#include "error_code.h"

/* ================================================================
 *  卷介质描述符 —— 由 app_main 实例化并注册
 * ================================================================ */

typedef struct fs_vol_dev {
    const char *drive;          /**< 盘符（如 "0:"），同时作为事件 data */
    int  (*init)(void);         /**< 介质初始化（SD 识别 / Flash 就绪） */
    void (*deinit)(void);       /**< 介质去初始化 */
    int  (*is_available)(void); /**< 在不在位：ERR_OK=在位；固定设备恒 ERR_OK */
    uint8_t hotplug;            /**< 1=可热插拔（服务轮询监测）；0=固定（启动即挂载） */
    /**
     * 可选介质回调：present=确认在位，suspended=本地卷已暂停，均为 0/1。
     * 在监测任务中于初始检测、插拔消抖确认及暂停/恢复后重新确认在位时调用；
     * 此时持有卷表锁，不得调用注册、注销、暂停或恢复接口，也不得操作 UI。
     */
    void (*media_changed)(uint8_t present, uint8_t suspended);
} fs_vol_dev_t;

/* ================================================================
 *  生命周期
 * ================================================================ */

/**
 * @brief   初始化卷生命周期服务（创建监测任务）
 * @retval  ERR_OK      成功
 * @retval  ERR_NO_MEM  任务创建失败
 * @note    卷注册与初始化顺序无关，可先 register 后 init；重复调用安全。
 */
int fs_vol_svc_init(void);

/**
 * @brief   注册一个卷，由服务接管其生命周期
 * @param   [in] vdev: 卷描述符（调用者静态持有，服务仅引用）
 * @retval  ERR_OK      成功
 * @retval  ERR_PARAM   vdev 或回调为空
 * @retval  ERR_EXIST   盘符已注册
 * @retval  ERR_FULL    卷表已满
 */
int fs_vol_svc_register(const fs_vol_dev_t *vdev);

/**
 * @brief   注销一个卷，停止服务对其生命周期管理
 * @param   [in] drive: 盘符（如 "0:"）
 * @retval  ERR_OK         成功（已移除）
 * @retval  ERR_PARAM      drive 为空
 * @retval  ERR_NOT_FOUND  未注册
 * @note    若卷已挂载，注销前会先卸载（等订阅者清理 + FS 卸载 + 介质去初始化）；
 *          随后该卷立即从服务卷表移除，监测任务不再管理它。
 */
int fs_vol_svc_unregister(const char *drive);

/* ================================================================
 *  独占交接（介质交给 USB 等外部使用者）
 * ================================================================ */

/**
 * @brief   暂停卷：卸载并停止本地挂载，交介质给其他使用者
 * @param   [in] drive: 盘符（如 "0:"）
 * @retval  ERR_OK         成功（重复调用幂等）
 * @retval  ERR_PARAM      drive 为空
 * @retval  ERR_NOT_FOUND  未注册
 * @note    已挂载时先发布 EVENT_VOL_REMOVED 让文件使用者释放，再卸载并去初始化介质；
 *          暂停期间继续检测热插拔并调用 media_changed，但不挂载本地卷。
 *          文件关闭失败则返回错误，
 *          不授予外部所有权，监测任务可重挂本地卷。
 */
int fs_vol_svc_suspend(const char *drive);

/**
 * @brief   恢复卷：允许监测任务重新接管（在位则自动挂载并发布 EVENT_VOL_INSERTED）
 * @param   [in] drive: 盘符（如 "0:"）
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      drive 为空
 * @retval  ERR_NOT_FOUND  未注册
 * @note    调用前外部使用者须停止介质访问；卷锁内先调用 deinit 释放介质，
 *          再允许监测任务重新挂载，避免与介质回调并行交接。
 */
int fs_vol_svc_resume(const char *drive);

/* ================================================================
 *  状态查询
 * ================================================================ */

/**
 * @brief   查询卷是否已挂载可读写
 * @param   [in] drive: 盘符（如 "0:"）
 * @retval  ERR_OK         已挂载，可读写
 * @retval  ERR_NOT_FOUND  未注册
 * @retval  ERR_NOT_READY  未挂载（不在位 / 初始化失败 / 挂载失败）
 */
int fs_vol_svc_status(const char *drive);

/**
 * @brief   查询介质在位与卷挂载状态
 * @param   [in] drive: 盘符
 * @param   [out] present: 介质在位标志（0/1）
 * @param   [out] ready: 卷可访问标志（0/1）
 * @retval  ERR_OK        查询成功
 * @retval  ERR_PARAM     参数为空
 * @retval  ERR_NOT_FOUND 卷未注册
 * @retval  ERR_NOT_READY 卷服务未初始化
 * @retval  ERR_BUSY      卷生命周期正在变化，稍后重试
 */
int fs_vol_svc_get_state(const char *drive, uint8_t *present, uint8_t *ready);

/** @brief 同时查询是否还在等待首次挂载或自动重试。mount_pending 可为 NULL。 */
int fs_vol_svc_get_state_ex(const char *drive, uint8_t *present, uint8_t *ready,
                           uint8_t *mount_pending);

typedef enum {
    FS_VOL_ABSENT = 0,
    FS_VOL_DETECTING,
    FS_VOL_MOUNTED,
    FS_VOL_SUSPENDED,
    FS_VOL_INIT_FAILED,
    FS_VOL_MOUNT_FAILED,
} fs_vol_mount_state_t;

/** @brief 查询当前挂载阶段，失败状态同时给出最后一次错误码。 */
int fs_vol_svc_get_mount_state(const char *drive, fs_vol_mount_state_t *state, int *error);

/** @brief 非阻塞独占卷和文件系统，调用者须成对释放，期间不能访问文件。 */
int fs_vol_svc_hold_idle(void);
void fs_vol_svc_release_idle(void);

#endif /* FS_VOL_SVC_H */
