/**
 * @file    log_svc_elog.c
 * @brief   日志服务——EasyLogger 引擎实现
 *
 * 将 log_svc.h 声明的 API 映射到 EasyLogger。
 * 替换引擎时：新增 log_svc_xxx.c 实现相同接口，屏蔽本文件即可。
 */

#include "log_svc.h"

#include "elog.h"

#include "error_code.h"

/* 当前过滤级别（elog_init 默认 VERBOSE；仅经本模块修改） */
static uint8_t s_filter_lvl = LOG_LVL_VERBOSE;

/* ================================================================
 *  生命周期
 * ================================================================ */

int log_svc_init(void)
{
    if (elog_init() != 0) return ERR_FAIL;

    /* 项目默认输出格式 */
    elog_set_fmt(ELOG_LVL_ASSERT,  ELOG_FMT_ALL);
    elog_set_fmt(ELOG_LVL_ERROR,   ELOG_FMT_LVL | ELOG_FMT_TAG | ELOG_FMT_TIME);
    elog_set_fmt(ELOG_LVL_WARN,    ELOG_FMT_LVL | ELOG_FMT_TAG | ELOG_FMT_TIME);
    elog_set_fmt(ELOG_LVL_INFO,    ELOG_FMT_LVL | ELOG_FMT_TAG | ELOG_FMT_TIME);
    elog_set_fmt(ELOG_LVL_DEBUG,   ELOG_FMT_LVL | ELOG_FMT_TAG | ELOG_FMT_TIME);
    elog_set_fmt(ELOG_LVL_VERBOSE, ELOG_FMT_ALL & ~ELOG_FMT_FUNC);

    /* 启用输出锁 —— 由 elog_port_output_lock/unlock 保护每行日志的完整性 */
    elog_output_lock_enabled(true);

    elog_start();
    return ERR_OK;
}

void log_svc_deinit(void)
{
    elog_deinit();
}

/* ================================================================
 *  运行时控制
 * ================================================================ */

void log_svc_set_level(uint8_t level)
{
    s_filter_lvl = level;
    elog_set_filter_lvl(level);
}

/* 获取当前全局日志过滤级别 */
int log_svc_get_level(uint8_t *out_level)
{
    if (!out_level) return ERR_PARAM;

    *out_level = s_filter_lvl;
    return ERR_OK;
}

void log_svc_set_tag_level(const char *tag, uint8_t level)
{
    elog_set_filter_tag_lvl(tag, level);
}

void log_svc_set_fmt(uint8_t level, uint32_t fmt)
{
    elog_set_fmt(level, (size_t)fmt);
}

void log_svc_set_output_enabled(int enabled)
{
    elog_set_output_enabled((bool)enabled);
}

void log_svc_set_output_lock(int enabled)
{
    elog_output_lock_enabled((bool)enabled);
}
