/**
 * @file app_image.h
 * @brief ST-Link 直烧镜像的版本标记，App 和 Bootloader 共用。
 */
#ifndef PEBBY_APP_IMAGE_H
#define PEBBY_APP_IMAGE_H

/* App 使用 AC5 的 at 属性放置版本标记。两个工程必须按同一工具链构建。 */
#if !defined(__CC_ARM) || !defined(__ARMCC_VERSION) || \
    __ARMCC_VERSION < 5000000 || __ARMCC_VERSION >= 6000000
#error "Pebby App and Bootloader require Arm Compiler 5 (AC5). Check Options for Target > Target > ARM Compiler."
#endif

#include <stdint.h>

/* STM32F401xE 向量表共 101 项，标记紧跟 __Vectors_End。
 * 打包脚本也读取以下常量，须保留整数常量形式。 */
#define APP_IMAGE_VERSION_OFFSET      0x194u
#define APP_IMAGE_VERSION_MAGIC       0x31564250u  /* 小端 "PBV1" */
#define APP_IMAGE_VERSION_TEXT_BYTES  12u          /* 最大 255.255.255，含结尾 NUL */

typedef struct {
    uint32_t magic;
    char text[APP_IMAGE_VERSION_TEXT_BYTES];
} app_image_version_t;

#endif
