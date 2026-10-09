/**
 * @file    usb_svc.h
 * @brief   USB 设备服务接口（设备级）—— 上电待命 / 枚举状态查询
 *
 * USB 设备常驻上电：主机接入随时可枚举。各功能模块（MSC 策略 usb_msc_svc、
 * CDC 数据面 usb_cdc_if）由应用层按功能宏组装，本服务不感知。
 *
 * 使用示例：
 *   usb_svc_init();              // 设备上电待命（先于各功能模块）
 *   usb_msc_svc_init();          // MSC 功能（按 APP_USB_MSC_EN 裁剪）
 *   usb_cdc_if_init();           // CDC 功能（按 APP_USB_VCP_EN 裁剪）
 *   usb_svc_wait_ready(1000u);   // 可选：等主机枚举完成
 */

#ifndef USB_SVC_H
#define USB_SVC_H

#include <stdint.h>

#include "error_code.h"

/**
 * @brief   初始化 USB 设备（外设初始化 + 上电待命）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_BUSY     已初始化
 * @retval  ERR_HW       USB 外设初始化失败
 * @note    设备常驻上电；功能模块由应用层组装（usb_msc_svc_init / usb_cdc_if_init）
 */
int usb_svc_init(void);

/**
 * @brief   等待主机完成枚举配置（就绪即返回）
 * @param   [in] timeout_ms: 最长等待（ms）
 * @retval  ERR_OK        主机已配置
 * @retval  ERR_TIMEOUT   未等到（无总线活动时提前返回）
 * @retval  ERR_NOT_READY 服务未初始化
 * @note    阻塞当前任务（每 10ms 让出）；未接线时在短窗口内提前返回，
 *          避免固定长阻塞；用于开机等 USB 枚举完成后再输出日志
 */
int usb_svc_wait_ready(uint32_t timeout_ms);

/**
 * @brief   查询 USB 设备协议状态（诊断用）
 * @param   [out] out_state: 设备协议状态（取值语义见 bsp_usb_state_t）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 * @retval  ERR_FAIL     状态不可查询
 */
int usb_svc_get_device_state(uint8_t *out_state);

#endif /* USB_SVC_H */
