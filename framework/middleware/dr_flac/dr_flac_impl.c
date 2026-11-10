/**
 * @file    dr_flac_impl.c
 * @brief   dr_flac 实现入口与内存分配约束
 */

/* 必须由适配层传入分配回调；禁用默认 C 堆，避免与 RTOS 堆混用。 */
#define DRFLAC_MALLOC(sz) ((void)(sz), (void*)0)
#define DRFLAC_REALLOC(p, sz) ((void)(p), (void)(sz), (void*)0)
#define DRFLAC_FREE(p) ((void)(p))

/* AC5 通过内建函数绑定 M4 CLZ；32 位缓存全零时返回 32。 */
#if defined(__CC_ARM)
#define DRFLAC_CLZ(x) ((drflac_uint32)__clz(x))
#endif

#define DR_FLAC_IMPLEMENTATION
#include "dr_flac_config.h"
