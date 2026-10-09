/**
 * @file    log_svc.h
 * @brief   日志服务——统一日志 API
 *
 * 对底层日志引擎（当前为 EasyLogger）做薄封装，对外不暴露任何第三方类型。
 *
 * 使用方式：
 *   1. 在 .c 文件中定义 LOG_TAG 后包含本头文件
 *      #define LOG_TAG "my_module"
 *      #include "log_svc.h"
 *
 *   2. 使用大写日志宏
 *      LOG_A() / LOG_E() / LOG_W() / LOG_I() / LOG_D() / LOG_V()
 *      RAW 输出: LOG_RAW()
 *      十六进制: LOG_HEXDUMP()
 *      断言:     LOG_ASSERT()
 *
 *   3. 运行时控制
 *      log_svc_set_level() / log_svc_set_tag_level()
 *      log_svc_set_fmt() / log_svc_set_output_enabled()
 *
 * 引擎切换：
 *   当前引擎: log_svc_elog.c (EasyLogger)
 *   替换引擎: 新建 log_svc_xxx.c 实现本头文件声明的函数，屏蔽 log_svc_elog.c 即可。
 */

#ifndef LOG_SVC_H
#define LOG_SVC_H

#include <stdint.h>

/* ================================================================
 *  日志级别（项目统一定义，不依赖任何第三方）
 * ================================================================ */

#define LOG_LVL_ASSERT  0  /**< 断言 */
#define LOG_LVL_ERROR   1  /**< 错误 */
#define LOG_LVL_WARN    2  /**< 警告 */
#define LOG_LVL_INFO    3  /**< 信息 */
#define LOG_LVL_DEBUG   4  /**< 调试 */
#define LOG_LVL_VERBOSE 5  /**< 详细 */

/* ================================================================
 *  输出格式标志（可按位组合）
 * ================================================================ */

#define LOG_FMT_LVL     (1 << 0)  /**< 级别    */
#define LOG_FMT_TAG     (1 << 1)  /**< 标签    */
#define LOG_FMT_TIME    (1 << 2)  /**< 时间    */
#define LOG_FMT_P_INFO  (1 << 3)  /**< 进程信息 */
#define LOG_FMT_T_INFO  (1 << 4)  /**< 线程信息 */
#define LOG_FMT_DIR     (1 << 5)  /**< 文件路径 */
#define LOG_FMT_FUNC    (1 << 6)  /**< 函数名   */
#define LOG_FMT_LINE    (1 << 7)  /**< 行号     */

#define LOG_FMT_ALL     0xFF  /**< 全部格式 */

/* ================================================================
 *  服务生命周期
 * ================================================================ */

/**
 * @brief   初始化日志服务
 * @param   无
 * @retval  ERR_OK    初始化成功
 * @retval  ERR_FAIL  初始化失败
 */
int  log_svc_init(void);

/**
 * @brief   反初始化日志服务
 * @param   无
 */
void log_svc_deinit(void);

/* ================================================================
 *  运行时控制
 * ================================================================ */

/**
 * @brief   设置全局日志过滤级别
 * @param   [in] level: 日志级别（LOG_LVL_ASSERT ~ LOG_LVL_VERBOSE）
 * @note    运行时过滤器抑制低于指定级别的日志输出，
 *          配合编译期宏可进一步裁剪（详见引擎配置文件）。
 */
void log_svc_set_level(uint8_t level);

/**
 * @brief   获取当前全局日志过滤级别
 * @param   [out] out_level: 当前级别（LOG_LVL_ASSERT ~ LOG_LVL_VERBOSE）
 * @retval  ERR_OK    成功
 * @retval  ERR_PARAM 参数非法
 */
int log_svc_get_level(uint8_t *out_level);

/**
 * @brief   设置指定 TAG 的日志过滤级别
 * @param   [in] tag:   标签名称
 * @param   [in] level: 日志级别（LOG_LVL_xxx）
 */
void log_svc_set_tag_level(const char *tag, uint8_t level);

/**
 * @brief   设置指定级别的输出格式
 * @param   [in] level: 日志级别（LOG_LVL_xxx）
 * @param   [in] fmt:   格式标志组合（LOG_FMT_xxx 按位 OR）
 */
void log_svc_set_fmt(uint8_t level, uint32_t fmt);

/**
 * @brief   开启/关闭日志输出
 * @param   [in] enabled: 1 = 开启输出，0 = 关闭输出
 */
void log_svc_set_output_enabled(int enabled);

/**
 * @brief   开启/关闭输出锁（防止多任务日志行交错）
 * @param   [in] enabled: 1 = 开启，0 = 关闭
 */
void log_svc_set_output_lock(int enabled);

/* ================================================================
 *  日志宏
 *
 *  约定：每个 .c 文件在使用日志宏前，必须先定义 LOG_TAG：
 *      #define LOG_TAG "my_module"
 *      #include "log_svc.h"
 *  未定义 LOG_TAG 时默认使用 "NO_TAG"。
 * ================================================================ */

#ifndef LOG_TAG
#define LOG_TAG "NO_TAG"
#endif

/*
 * 以下宏直接展开为引擎函数调用（不经过第三方宏中转）。
 * 引擎函数由 log_svc_xxx.c 链接提供。
 *
 * 前置声明（仅声明，不暴露类型）：
 *   - elog_output()      格式化 + 输出一行日志
 *   - elog_raw_output()  原始输出（无格式）
 *   - elog_hexdump()     十六进制 dump
 * 这些函数名是实现细节，换引擎时替换 .c 文件即可，用户代码只使用 LOG_* 宏。
 */

/* ---- 引擎输出函数前置声明（实现于 log_svc_elog.c）---- */

/**
 * @private 引擎内部：格式化并输出一行日志
 */
void elog_output(uint8_t level, const char *tag, const char *file,
                 const char *func, long line, const char *format, ...);

/**
 * @private 引擎内部：原始输出（不附加格式）
 */
void elog_raw_output(const char *format, ...);

/**
 * @private 引擎内部：十六进制 dump
 */
void elog_hexdump(const char *name, uint8_t width, const void *buf, uint16_t size);

/* ---- 项目日志宏 ---- */

/** @brief 断言日志（条件为假时打印并挂起） */
#define LOG_A(...) \
    elog_output(LOG_LVL_ASSERT, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 错误日志 */
#define LOG_E(...) \
    elog_output(LOG_LVL_ERROR, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 警告日志 */
#define LOG_W(...) \
    elog_output(LOG_LVL_WARN, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 信息日志 */
#define LOG_I(...) \
    elog_output(LOG_LVL_INFO, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 调试日志 */
#define LOG_D(...) \
    elog_output(LOG_LVL_DEBUG, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 详细日志 */
#define LOG_V(...) \
    elog_output(LOG_LVL_VERBOSE, LOG_TAG, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/*
 * 显式 TAG 版本 —— 用于中间件 port 层封装自己的日志宏时指定固定标签
 *
 * 使用示例（在中间件 port 头文件中）：
 *   #define AT_LOG_E(...) LOG_TAG_E("at_port", __VA_ARGS__)
 *   #define AT_LOG_W(...) LOG_TAG_W("at_port", __VA_ARGS__)
 *   #define AT_LOG_I(...) LOG_TAG_I("at_port", __VA_ARGS__)
 */

/** @brief 断言日志（显式 TAG） */
#define LOG_TAG_A(tag, ...) \
    elog_output(LOG_LVL_ASSERT, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 错误日志（显式 TAG） */
#define LOG_TAG_E(tag, ...) \
    elog_output(LOG_LVL_ERROR, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 警告日志（显式 TAG） */
#define LOG_TAG_W(tag, ...) \
    elog_output(LOG_LVL_WARN, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 信息日志（显式 TAG） */
#define LOG_TAG_I(tag, ...) \
    elog_output(LOG_LVL_INFO, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 调试日志（显式 TAG） */
#define LOG_TAG_D(tag, ...) \
    elog_output(LOG_LVL_DEBUG, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 详细日志（显式 TAG） */
#define LOG_TAG_V(tag, ...) \
    elog_output(LOG_LVL_VERBOSE, tag, __FILE__, __FUNCTION__, __LINE__, __VA_ARGS__)

/** @brief 原始输出（不带级别/标签/时间等格式） */
#define LOG_RAW(...) elog_raw_output(__VA_ARGS__)

/** @brief 断言：条件为假时打印并死循环 */
#define LOG_ASSERT(EXPR)                                                      \
    do {                                                                      \
        if (!(EXPR)) {                                                        \
            elog_output(LOG_LVL_ASSERT, LOG_TAG, __FILE__, __FUNCTION__,      \
                        __LINE__, "(%s) has assert failed.", #EXPR);          \
            while (1);                                                        \
        }                                                                     \
    } while (0)

/** @brief 十六进制 dump 输出 */
#define LOG_HEXDUMP(name, width, buf, size) \
    elog_hexdump(name, width, buf, size)

#endif /* LOG_SVC_H */
