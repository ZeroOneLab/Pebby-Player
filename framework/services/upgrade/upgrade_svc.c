#include "upgrade_svc.h"

#define LOG_TAG "upgrade_svc"
#include "log_svc.h"
#include "error_code.h"

#include <string.h>

/* 开始升级会话：擦除目标分区 */
int upgrade_svc_begin(upgrade_ctx_t *ctx, uint32_t fw_size)
{
    int ret;

    if (!ctx || !ctx->dev)
        return ERR_PARAM;
    if (ctx->part_addr == 0) {
        LOG_E("partition not set");
        return ERR_NOT_READY;
    }

    /* 尾部 FW_META_SIZE 字节预留给 trailer，固件本体不得侵占 */
    if (fw_size > ctx->part_size - FW_META_SIZE) {
        LOG_E("firmware too big: %lu > %lu",
              (unsigned long)fw_size,
              (unsigned long)(ctx->part_size - FW_META_SIZE));
        return ERR_PARAM;
    }

    ret = flash_dev_erase(ctx->dev, ctx->part_addr, ctx->part_size);
    if (ret != ERR_OK) {
        LOG_E("erase failed: %d", ret);
        return ret;
    }

    ctx->fw_size = fw_size;
    ctx->active  = 1;
    LOG_I("begin: size=%luKB", (unsigned long)(fw_size / 1024u));
    return ERR_OK;
}

/* 写入一段固件数据 */
int upgrade_svc_write(upgrade_ctx_t *ctx, uint32_t offset,
                  const uint8_t *data, uint32_t len)
{
    if (!ctx || !ctx->active)
        return ERR_NOT_READY;
    if (!data || len == 0)
        return ERR_PARAM;

    if (offset + len > ctx->fw_size)
        return ERR_RANGE;

    if (offset + len > ctx->part_size - FW_META_SIZE)
        return ERR_RANGE;

    return flash_dev_write(ctx->dev, ctx->part_addr + offset, data, len);
}

/* MD5 校验已写入固件 */
int upgrade_svc_verify(upgrade_ctx_t *ctx, const char *expected_md5)
{
    if (!ctx || !ctx->active)
        return ERR_NOT_READY;
    if (!expected_md5)
        return ERR_PARAM;

    int ret = flash_dev_md5_verify(ctx->dev, ctx->part_addr,
                                   ctx->fw_size, expected_md5);
    if (ret != ERR_OK) {
        LOG_E("md5 mismatch! expect=%s", expected_md5);
        return ret;
    }

    LOG_I("verify pass: md5 OK");
    return ERR_OK;
}

/* 提交升级：写 trailer 到分区尾部 */
int upgrade_svc_commit(upgrade_ctx_t *ctx, const char *expected_md5, const char *task_id)
{
    fw_meta_t         meta;
    uint32_t          trailer_addr;
    int               ret;

    if (!ctx || !ctx->active)
        return ERR_NOT_READY;
    if (!expected_md5)
        return ERR_PARAM;

    /* 构造 trailer */
    memset(&meta, 0xFF, sizeof(meta));
    meta.magic   = FW_META_MAGIC;
    meta.fw_size = ctx->fw_size;
    strncpy(meta.fw_md5, expected_md5, sizeof(meta.fw_md5) - 1);
    meta.fw_md5[sizeof(meta.fw_md5) - 1] = '\0';
    if (task_id) {
        strncpy(meta.task_id, task_id, sizeof(meta.task_id) - 1);
        meta.task_id[sizeof(meta.task_id) - 1] = '\0';
    }
    meta.active  = 0x01;  /* 标记待搬运 */

    /* trailer 位于分区尾部；begin 已擦除整个分区，直接写入 */
    trailer_addr = ctx->part_addr + ctx->part_size - FW_META_SIZE;
    ret = flash_dev_write(ctx->dev, trailer_addr,
                          (const uint8_t *)&meta, sizeof(meta));
    if (ret != ERR_OK) {
        LOG_E("trailer write failed: %d", ret);
        return ret;
    }

    ctx->active = 0;
    LOG_I("commit: size=%luKB [trailer written, rebooting]",
          (unsigned long)(ctx->fw_size / 1024u));
    return ERR_OK;
}

/* 中止升级会话 */
int upgrade_svc_abort(upgrade_ctx_t *ctx)
{
    if (!ctx)
        return ERR_PARAM;

    ctx->active  = 0;
    ctx->fw_size = 0;
    LOG_I("abort: session cleared");
    return ERR_OK;
}

/* 清理下载区：擦除整个分区（含 trailer），用于升级成功后清除标志 */
int upgrade_svc_cleanup(upgrade_ctx_t *ctx)
{
    int ret;

    if (!ctx || !ctx->dev)
        return ERR_PARAM;
    if (ctx->part_addr == 0) {
        LOG_E("partition not set");
        return ERR_NOT_READY;
    }

    ret = flash_dev_erase(ctx->dev, ctx->part_addr, ctx->part_size);
    if (ret != ERR_OK) {
        LOG_E("cleanup: erase failed: %d", ret);
        return ret;
    }

    LOG_I("cleanup: erased (%luKB)", (unsigned long)(ctx->part_size / 1024u));
    return ERR_OK;
}
