/**
 * @file    bsp_usb.h
 * @brief   USB 控制器的板级硬件准备；协议栈与枚举状态归 USB_DEVICE。
 */
#ifndef BSP_USB_H
#define BSP_USB_H

#include "error_code.h"

/**
 * @brief   校验 USB 时钟并配置 GPIO、外设时钟和 IRQ
 * @param   无
 * @retval  ERR_OK         成功
 * @retval  ERR_BUSY       已准备
 * @retval  ERR_NOT_READY  未提供所需的 48MHz 时钟
 * @note    不启动设备栈，不切换板上供电；由 USB LL 初始化调用。
 */
int bsp_usb_init(void);

/**
 * @brief   禁用 USB IRQ、外设时钟并释放 USB 数据引脚
 * @param   无
 * @retval  无
 */
void bsp_usb_deinit(void);

#endif /* BSP_USB_H */
