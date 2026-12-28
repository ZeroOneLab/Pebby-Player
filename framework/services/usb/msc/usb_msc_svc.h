/**
 * @file    usb_msc_svc.h
 * @brief   USB MSC 介质服务 —— 读卡器模式状态机与介质交接
 *
 * 职责：
 *  - 唯一的读卡器模式入口：enable/disable，暂停/恢复本地文件系统卷
 *  - 管理介质生命周期：初始化、容量缓存、卡插拔、主机弹出
 *  - USB 中断查询就绪/容量、提交请求；工作任务执行块读写
 *
 * 分层约定：
 *  - app_usb 通过 usb_msc_media_t 绑定 SD 块设备
 *  - 本服务不引用 BSP、不直接操作 USB 端点；只依赖通用卷服务和注入的介质回调
 *  - fs_vol_svc 的 media_changed 回调转到本服务；该回调在卷任务中、
 *    持有卷表锁时执行，回调内不得再调用 fs_vol_svc_suspend/resume
 *
 * 使用示例：
 *   usb_msc_svc_init(&s_sd_usb_media);   // 卷服务初始化后调用一次
 *   usb_msc_svc_set_enabled(1u);         // UI 打开读卡器
 *   usb_msc_svc_set_enabled(0u);         // UI 关闭读卡器
 */

#ifndef USB_MSC_SVC_H
#define USB_MSC_SVC_H

#include "app_config.h"

#if APP_USB_MSC_EN

#include <stdint.h>

#include "error_code.h"

/* ================================================================
 *  介质适配块 —— 由 app_usb 实例化并注入
 * ================================================================ */

typedef struct usb_msc_media {
    const char *fs_drive;       /**< 与本地文件系统共享的盘符（如 "0:"）      */
    int  (*init)(void);         /**< 识别介质并填充容量；任务上下文            */
    void (*deinit)(void);       /**< 释放介质；任务上下文，须可重复调用        */
    int  (*capacity)(uint32_t *blocks, uint16_t *block_size);
                                /**< init 成功后读取几何；任务上下文          */
    int  (*read)(uint8_t *buf, uint32_t lba, uint32_t blocks);
                                /**< 块读；任务上下文 */
    int  (*write)(const uint8_t *buf, uint32_t lba, uint32_t blocks);
                                /**< 块写；任务上下文，成功须等卡就绪 */
    /** 可选。请求已受理、尚未交接时返回非零。USB 中断调用，不得阻塞。 */
    uint8_t (*handoff_pending)(void);
} usb_msc_media_t;

/* ================================================================
 *  生命周期与模式
 * ================================================================ */

/**
 * @brief   初始化 MSC 服务并绑定介质
 * @param   [in] media: 介质适配块（静态持有，服务仅引用）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    参数或回调为空
 * @retval  ERR_BUSY     已初始化
 * @retval  ERR_WRONG_CONTEXT 中断上下文调用
 * @note    在 fs_vol_svc_init 之后、UI 可操作之前调用一次；不识别卡。
 */
int usb_msc_svc_init(const usb_msc_media_t *media);

/**
 * @brief   打开/关闭读卡器模式
 * @param   [in] enabled: 0=关闭（本地卷恢复），非 0=打开（本地卷暂停）
 * @retval  ERR_OK         成功（无卡也返回成功，插卡后由卷回调识别）
 * @retval  ERR_NOT_READY  服务未初始化
 * @retval  ERR_WRONG_CONTEXT 中断上下文调用
 * @retval  其他           卷暂停/恢复失败
 * @note    幂等；打开时先暂停本地卷，再由卷监测回调识别并发布介质。
 *          关闭时先撤销 USB 可访问状态，再恢复本地卷。
 */
int usb_msc_svc_set_enabled(uint8_t enabled);

/**
 * @brief   查询读卡器模式实际状态
 * @param   [out] enabled: 非 0=已打开
 * @retval  ERR_OK    成功
 * @retval  ERR_PARAM 输出指针为空
 */
int usb_msc_svc_get_enabled(uint8_t *enabled);

/**
 * @brief   查询主机是否已弹出介质
 * @retval  非 0 已弹出；0 未弹出
 * @note    可在任务/中断上下文调用；弹出状态保持到读卡器模式关闭。
 */
int usb_msc_svc_is_ejected(void);

/**
 * @brief   卷服务介质状态回调（注册到 fs_vol_dev_t.media_changed）
 * @param   [in] present:   卡在位
 * @param   [in] suspended: 本地卷已暂停
 * @note    仅在卷任务中调用；内部完成介质 init/deinit 与 USB 就绪发布。
 *          不得在本函数内调用 fs_vol_svc_suspend/resume，避免卷锁重入。
 */
void usb_msc_svc_on_media_changed(uint8_t present, uint8_t suspended);

/* ================================================================
 *  USB 存储适配层查询（usbd_storage_if 调用）
 * ================================================================ */

/**
 * @brief   介质是否可被 USB 主机访问（USB 中断上下文）
 * @retval  1 可访问；0 不可访问
 */
int usb_msc_svc_media_ready(void);

/* 本次读卡会话中，主机曾成功触发的最远一步。不能据此判断文件系统已挂载。 */
typedef enum {
    USB_MSC_HOST_WAIT,
    USB_MSC_HOST_CAPACITY,
    USB_MSC_HOST_READ,
    USB_MSC_HOST_WRITE
} usb_msc_host_progress_t;

usb_msc_host_progress_t usb_msc_svc_host_progress(void);

/**
 * @brief   读取缓存的介质几何（USB 中断上下文）
 * @param   [out] blocks:     总块数
 * @param   [out] block_size: 块大小
 * @retval  0 成功；-1 介质未就绪
 */
int usb_msc_svc_media_capacity(uint32_t *blocks, uint16_t *block_size);

/* USB ISR 提交单批请求。返回 0 表示已接收；完成回调在屏蔽 USB IRQ 的
   短临界区运行。BOT 复位/释放须先 cancel，随后可立即复用 USB 缓冲。 */
int usb_msc_svc_submit(uint8_t write, uint8_t *buf, uint32_t lba, uint16_t blocks,
                       void (*complete)(int result));
void usb_msc_svc_cancel(void);

#endif /* APP_USB_MSC_EN */

#endif /* USB_MSC_SVC_H */
