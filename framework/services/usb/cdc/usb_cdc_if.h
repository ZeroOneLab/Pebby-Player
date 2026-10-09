/**
 * @file    usb_cdc_if.h
 * @brief   USB CDC（虚拟串口）适配层接口
 *
 * 职责：
 *   - 对 USB 库（中断上下文）：实现端点数据处理契约（USB_CDC_Data_Out /
 *     USB_CDC_Data_In，原型见 hw_config.h，由 usb_endp.c 调用）
 *   - 对服务（任务上下文）：提供非阻塞收发接口（shell 控制台 / 日志输出共用）
 *
 * 约定：
 *   - 发送：非阻塞环形缓冲；主机未配置或缓冲空间不足时按“能放多少放多少”丢弃，
 *     调用方不得依赖送达
 *   - 接收：单读者（shell 控制台任务）；多读者需自行串行化
 *   - 未初始化或未枚举完成时收发一律安全丢弃
 *
 * 裁剪：本文件属 CDC 功能模块，整体由 APP_USB_VCP_EN 包裹（=0 时编译为空单元），
 * 使用方（shell / 日志 / 命令）自行按宏裁剪引用。
 *
 * 使用示例：
 *   usb_cdc_if_init();                          // 开机初始化一次（应用层组装）
 *   usb_cdc_if_write(buf, len);                 // 非阻塞发送（未就绪自动丢弃）
 *   int n = usb_cdc_if_read(buf, sizeof(buf));  // 单读者收取已接收数据
 */

#ifndef USB_CDC_IF_H
#define USB_CDC_IF_H

#include "app_config.h"

#if APP_USB_VCP_EN

#include <stdint.h>

#include "error_code.h"

/**
 * @brief   初始化适配层（创建发送互斥锁）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_BUSY     已初始化
 * @retval  ERR_NO_MEM   互斥锁创建失败
 * @note    由应用层组装初始化时调用一次（先于收发使用）
 */
int usb_cdc_if_init(void);

/**
 * @brief   查询 CDC 是否可用（主机已完成枚举配置）
 * @param   无
 * @retval  非 0   可用
 * @retval  0      不可用
 */
int usb_cdc_if_is_ready(void);

/**
 * @brief   非阻塞发送（shell 输出 / 日志输出共用）
 * @param   [in] data: 数据缓冲
 * @param   [in] len:  数据长度（字节）
 * @retval  ERR_OK         已全部进入发送缓冲
 * @retval  ERR_FULL       发送缓冲空间不足，仅部分进入（其余丢弃）
 * @retval  ERR_NOT_READY  未初始化或主机未配置，全部丢弃
 * @retval  ERR_PARAM      参数无效
 * @note    多任务可并发调用（内部互斥）；首包发送在关中断临界区触发
 */
int usb_cdc_if_write(const uint8_t *data, uint32_t len);

/**
 * @brief   读取已接收数据（非阻塞）
 * @param   [out] data:    输出缓冲
 * @param   [in]  max_len: 最多读取字节数
 * @retval  实际读到的字节数（0 = 当前无数据）
 * @note    单读者约束：仅允许一个任务调用
 */
int usb_cdc_if_read(uint8_t *data, uint32_t max_len);

#endif /* APP_USB_VCP_EN */

#endif /* USB_CDC_IF_H */
