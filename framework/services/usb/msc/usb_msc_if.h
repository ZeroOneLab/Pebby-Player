/**
 * @file    usb_msc_if.h
 * @brief   USB MSC 介质适配层 —— 内部接口（仅供 usb_msc_svc.c 包含）
 *
 * 职责：
 *   - 对 USB port（中断上下文）：实现 BOT/MSC 几何与弹出回调（具体原型由 F4 port 定义）
 *   - 对服务（任务上下文）：LUN 介质表查询 + 弹出状态（下列 4 个函数）
 *
 * 约定：
 *   - 本文件属 MSC 功能模块：整体由 APP_USB_MSC_EN 裁剪（=0 时编译为空单元）
 *   - 换介质 / 加 LUN / 换板 → 由 F4 port 实现，不改 service 编排
 *   - 介质读写运行在 USB 中断上下文（BOT 数据通道），
 *     介质实现必须支持 ISR 调用（或被包一层同步机制）
 */

#ifndef USB_MSC_IF_H
#define USB_MSC_IF_H

#include "app_config.h"

#if APP_USB_MSC_EN

#include <stddef.h>
#include <stdint.h>

#include "error_code.h"

/* ================================================================
 *  介质适配块 —— 一种介质 = 一组函数 + LUN 表一行
 * ================================================================ */

typedef struct usb_medium {
    const char *name;       /**< 诊断名                       */
    const char *fs_drive;   /**< 与板端共享的 FS 盘符（如 "0:"）；NULL=USB 独占 */
    int  (*ready)(void);    /**< 在位探测（无副作用，任务上下文）              */
    int  (*attach)(void);   /**< 识别 + 填充几何（FS 让出后调用）              */
    void (*detach)(void);   /**< 释放介质资源                                  */
    int  (*read)(uint8_t *buf, uint32_t lba, uint32_t blocks);        /**< ISR 上下文 */
    int  (*write)(const uint8_t *buf, uint32_t lba, uint32_t blocks); /**< ISR 上下文 */
} usb_medium_t;

/* ================================================================
 *  服务接口（任务上下文，usb_msc_svc 调用）
 * ================================================================ */

/**
 * @brief   查询 LUN 总数（= 表项数量）
 * @param   无
 * @retval  LUN 总数
 */
uint8_t usb_msc_if_lun_count(void);

/**
 * @brief   按 LUN 查询介质
 * @param   [in] lun: LUN 编号（0 起）
 * @retval  NULL:     该 LUN 未使用
 * @retval  非 NULL:  介质适配块
 */
const usb_medium_t *usb_msc_if_lun(uint8_t lun);

/**
 * @brief   查询“主机已弹出介质”标志（SCSI 中断上下文置位）
 * @param   无
 * @retval  非 0 表示主机已弹出介质，0 表示未弹出
 */
int usb_msc_if_is_ejected(void);

/**
 * @brief   总线断开：本次会话结束，清除弹出标志（下次接入重新接管）
 * @param   无
 * @retval  无
 */
void usb_msc_if_reset_eject(void);

#endif /* APP_USB_MSC_EN */

#endif /* USB_MSC_IF_H */
