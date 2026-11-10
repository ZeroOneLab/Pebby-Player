/**
 * @file    dr_flac_config.h
 * @brief   dr_flac 统一编译配置与公共声明入口
 */

#ifndef PEBBY_DR_FLAC_CONFIG_H
#define PEBBY_DR_FLAC_CONFIG_H

/* 配置影响 drflac 结构体布局，调用方与实现单元必须统一包含本文件。 */
#define DR_FLAC_NO_STDIO
#define DR_FLAC_NO_OGG
#define DR_FLAC_NO_SIMD
#define DR_FLAC_BUFFER_SIZE 512   /**< 内部读取缓存（字节），同时影响堆与初始化栈 */

#ifdef DR_FLAC_NO_CRC
#error "PEBBY FLAC playback requires CRC verification"
#endif

#include "dr_flac.h"

#endif
