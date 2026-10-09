#ifndef UPGRADE_SVC_H
#define UPGRADE_SVC_H

#include <stdint.h>
#include "flash_dev.h"

/* ================================================================
 *  固件元信息 —— 描述一份固件镜像（大小 + MD5）
 *  与 bootloader 共用，修改须同步
 * ================================================================ */

#define FW_META_MAGIC   0xB007C0DEu  /**< 固件元信息有效标志            */
#define FW_META_SIZE    64u          /**< 元信息槽大小（分区尾预留字节） */
#define FW_MD5_HEX_LEN  33u          /**< MD5 hex 字符串长度（32 + '\0'） */

typedef struct {
    uint32_t magic;                  /**< FW_META_MAGIC 有效标志              */
    uint32_t fw_size;                /**< 固件大小（字节）                    */
    char     fw_md5[FW_MD5_HEX_LEN]; /**< 固件 MD5 hex 字符串（32 字符 + \0） */
    char     task_id[16];            /**< 升级任务 ID（新 App 上报成功用）     */
    uint8_t  active;                 /**< 升级标志：0x01=待搬运, 0x00=搬运完成 */
    uint8_t  reserved[6];            /**< 预留，凑齐 FW_META_SIZE 字节        */
} fw_meta_t;

/* ================================================================
 *  升级上下文 —— 记录一次升级会话的状态
 *
 *  使用方式：
 *    1. 调用方预填 ctx.dev，ctx.part_addr，ctx.part_size
 *    2. upgrade_svc_begin() 初始化会话
 *    3. upgrade_svc_write() 循环写入
 *    4. upgrade_svc_verify() / upgrade_svc_commit() / upgrade_svc_abort()
 * ================================================================ */

typedef struct upgrade_ctx {
    flash_dev_t     *dev;       /**< Flash 设备指针（调用方预填）              */
    uint32_t         part_addr; /**< 目标分区起始地址（调用方预填）            */
    uint32_t         part_size; /**< 目标分区大小（调用方预填）                */
    uint32_t         fw_size;   /**< 固件总大小（upgrade_svc_begin 填充）          */
    int              active;    /**< 会话激活标志（upgrade_svc_begin 置 1，upgrade_svc_abort 清零） */
} upgrade_ctx_t;

/* ================================================================
 *  API
 * ================================================================ */

/**
 * @brief   开始升级会话 —— 擦除目标分区
 * @param   [in,out] ctx:    升级上下文（dev + part_addr + part_size 须已预填）
 * @param   [in]     fw_size: 固件总大小（字节）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    固件超出分区容量
 * @retval  ERR_IO       擦除失败
 */
int upgrade_svc_begin(upgrade_ctx_t *ctx, uint32_t fw_size);

/**
 * @brief   写入一段固件数据
 * @param   [in] ctx:   升级上下文
 * @param   [in] offset: 写入偏移（字节，相对于分区起始地址）
 * @param   [in] data:   数据指针
 * @param   [in] len:    数据长度（字节）
 * @retval  ERR_OK         成功
 * @retval  ERR_NOT_READY  会话未激活
 * @retval  ERR_RANGE      超出分区范围
 * @retval  ERR_IO         写入失败
 */
int upgrade_svc_write(upgrade_ctx_t *ctx, uint32_t offset,
                  const uint8_t *data, uint32_t len);

/**
 * @brief   校验已写入固件的 MD5
 * @param   [in] ctx:         升级上下文
 * @param   [in] expected_md5: 期望的 MD5 hex 字符串（32 字符 + '\0'）
 * @retval  ERR_OK       校验通过
 * @retval  ERR_CRC      MD5 不匹配
 * @retval  ERR_NOT_READY 会话未激活
 */
int upgrade_svc_verify(upgrade_ctx_t *ctx, const char *expected_md5);

/**
 * @brief   提交升级 —— 写 trailer 到分区尾部，通知 Bootloader
 * @param   [in] ctx:         升级上下文
 * @param   [in] expected_md5: 固件 MD5 hex 字符串
 * @param   [in] task_id:     升级任务 ID（新 App 启动后上报成功用）
 * @retval  ERR_OK       成功（trailer 已写入，可复位）
 * @retval  ERR_NOT_READY 会话未激活
 * @retval  ERR_IO       写入失败
 */
int upgrade_svc_commit(upgrade_ctx_t *ctx, const char *expected_md5, const char *task_id);

/**
 * @brief   中止升级会话 —— 清理状态（不擦除 Flash）
 * @param   [in,out] ctx: 升级上下文
 * @retval  ERR_OK 成功
 */
int upgrade_svc_abort(upgrade_ctx_t *ctx);

/**
 * @brief   清理下载区 —— 擦除整个分区（含 trailer）
 * @param   [in] ctx: 升级上下文（dev + part_id 须已预填）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数无效
 * @retval  ERR_IO       擦除失败
 * @note    用于升级成功后清除 trailer 防止重复上报，同时为下次 OTA 准备干净空间
 */
int upgrade_svc_cleanup(upgrade_ctx_t *ctx);

#endif /* UPGRADE_SVC_H */
