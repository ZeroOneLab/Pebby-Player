/**
 * @file    log.h
 * @brief   Bootloader log stub —— 满足 firmware 共享文件的编译依赖
 *
 * 若 bootloader 引用了 firmware 的驱动文件，这些文件依赖 LOG_TAG / log_i / log_e / log_w / ELOG_ASSERT。
 * bootloader 不需要完整日志系统，用 printf + 空宏替代即可。
 */

#ifndef LOG_H
#define LOG_H

#include <stdio.h>

#define log_i(fmt, ...)  /* no-op */
#define log_w(fmt, ...)  /* no-op */
#define log_e(fmt, ...)  printf("[E] " fmt "\r\n", ##__VA_ARGS__)

#define ELOG_ASSERT(x)  do { if (!(x)) { \
    printf("[ASSERT] failed: %s:%d\r\n", __FILE__, __LINE__); while (1) {} \
} } while (0)

#endif /* LOG_H */
