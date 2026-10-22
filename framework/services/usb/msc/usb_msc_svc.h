/**
 * @file    usb_msc_svc.h
 * @brief   USB MSC 服务接口（策略层）—— 主机接入自动接管 / 拔出自动归还
 *
 * 功能模块（由应用层按 APP_USB_MSC_EN 组装）：USB 设备常驻上电由 usb_device 完成，
 * 本服务在其上管理 MSC 介质归属——主机枚举（总线复位）后自动让出板端卷、
 * 由 USB 主机独占介质；总线挂起（拔线）后自动归还并恢复板端文件系统挂载。
 * 主机弹出介质（SCSI 弹出）后立即归还，并对该次连接保持“无介质”应答，
 * 重新插入后恢复接入。
 * MSC 自动接管默认关闭（安全默认：不抢占板端卷），usb_msc_svc_start 开启。
 *
 * 裁剪：本文件属 MSC 功能模块，整体由 APP_USB_MSC_EN 包裹（=0 时编译为空单元）。
 *
 * 使用示例：
 *   usb_msc_svc_init();          // 设备（usb_device）上电后初始化
 *   usb_msc_svc_start();         // U 盘模式开：允许主机接管介质
 *   usb_msc_svc_stop();          // U 盘模式关：归还介质
 */

#ifndef USB_MSC_SVC_H
#define USB_MSC_SVC_H

#include "app_config.h"

#if APP_USB_MSC_EN

#include <stdint.h>

#include "error_code.h"

/**
 * @brief   初始化 MSC 服务（启动主机接入监测任务）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_BUSY     已初始化
 * @retval  ERR_NO_MEM   监测任务创建失败
 */
int usb_msc_svc_init(void);

/**
 * @brief   恢复 MSC 自动接管（USB 连接常驻，主机无需重新枚举）
 * @param   无
 * @retval  ERR_OK        成功
 * @retval  ERR_BUSY      已处于自动模式
 * @retval  ERR_NOT_READY 服务未初始化
 */
int usb_msc_svc_start(void);

/**
 * @brief   关闭 MSC 自动接管：归还介质（USB 连接保持可用）
 * @param   无
 * @retval  ERR_OK        成功
 * @retval  ERR_BUSY      已处于关闭状态
 * @retval  ERR_NOT_READY 服务未初始化
 */
int usb_msc_svc_stop(void);

/**
 * @brief   查询自动模式是否开启
 * @param   [out] out_enabled: 非 0=开启 / 0=关闭
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 */
int usb_msc_svc_get_enabled(uint8_t *out_enabled);

/**
 * @brief   查询 USB MSC 是否处于独占存储状态
 * @param   [out] out_active: 非 0=USB 主机已独占介质 / 0=未独占
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    输出指针为空
 */
int usb_msc_svc_get_active(uint8_t *out_active);

#endif /* APP_USB_MSC_EN */

#endif /* USB_MSC_SVC_H */
