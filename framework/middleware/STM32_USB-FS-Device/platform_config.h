/**
 * @file    platform_config.h
 * @brief   芯片唯一 ID 寄存器地址 —— USB 设备序列号生成使用
 */

#ifndef PLATFORM_CONFIG_H
#define PLATFORM_CONFIG_H

#define ID1                             (0x1FFFF7E8u)    /**< @brief 唯一 ID 高字 */
#define ID2                             (0x1FFFF7ECu)    /**< @brief 唯一 ID 中字 */
#define ID3                             (0x1FFFF7F0u)    /**< @brief 唯一 ID 低字 */

#endif /* PLATFORM_CONFIG_H */
