#ifndef _FDB_CFG_H_
#define _FDB_CFG_H_

#include "app_config.h" 
#include "board_config.h"      

/* using KVDB feature */
#define FDB_USING_KVDB

/* Using FAL storage mode */
#define FDB_USING_FAL_MODE

/* 写粒度（bit） */
#define FDB_WRITE_GRAN                 BOARD_FLASH_WRITE_GRAN

/* MCU Endian Configuration, default is Little Endian Order. */
/* #define FDB_BIG_ENDIAN */

/* log print macro — 重定向到项目日志系统 */
#include "log_svc.h"
#include "os_svc.h"

#define FAL_DEBUG                      0

#define FAL_PART_HAS_TABLE_CFG

#define FAL_PRINTF(...)                LOG_RAW(__VA_ARGS__)

#define FAL_MALLOC                     os_svc_malloc
#define FAL_FREE                       os_svc_free

#define FDB_PRINT(...)                 LOG_RAW(__VA_ARGS__)

#define log_d(...)                     LOG_TAG_D("fdb", __VA_ARGS__)
#define log_i(...)                     LOG_TAG_I("fdb", __VA_ARGS__)
#define log_e(...)                     LOG_TAG_E("fdb", __VA_ARGS__)

/* print debug information（量产关闭；调试时可临时打开） */
/* #define FDB_DEBUG_ENABLE */

#endif /* _FDB_CFG_H_ */
