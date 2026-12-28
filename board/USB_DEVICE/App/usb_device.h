/**
 * @file    usb_device.h
 * @brief   USB 设备生命周期及协议状态；不推断物理线缆或存储所有权。
 * @note    usb_device_init 按模式准备数据面并接入总线。
 */
#ifndef USB_DEVICE_H
#define USB_DEVICE_H
#include <stdint.h>
#include "error_code.h"
#include "usbd_core.h"

/** 协议状态，不代表 VBUS 检测结果；保留原查询接口的状态数值。 */
typedef enum {
    USB_DEVICE_STATE_DISCONNECTED = 0, /**< 设备未启动或收到断开事件 */
    USB_DEVICE_STATE_ATTACHED     = 1, /**< 预留的总线连接状态 */
    USB_DEVICE_STATE_POWERED      = 2, /**< 已启动，尚未完成地址分配 */
    USB_DEVICE_STATE_SUSPENDED    = 3, /**< 总线挂起，不等于物理拔线 */
    USB_DEVICE_STATE_ADDRESSED    = 4, /**< 已分配地址 */
    USB_DEVICE_STATE_CONFIGURED   = 5, /**< 已配置且未挂起 */
} usb_device_state_t;

typedef enum {
    USB_DEVICE_MODE_READER = 0, /**< 读卡器独占 USB，向手机提供单一 MSC 接口 */
    USB_DEVICE_MODE_AUDIO,      /**< UAC 播放及编译启用的 CDC */
    USB_DEVICE_MODE_CONSOLE,    /**< 单独使用 CDC 虚拟串口 */
} usb_device_mode_t;

/**
 * @brief   初始化设备栈并接入总线
 * @param   [in] mode: 本次 USB 会话的功能
 * @retval  ERR_OK         成功
 * @retval  ERR_BUSY       已启动
 * @retval  ERR_NO_MEM     CDC 同步资源创建失败
 * @retval  ERR_HW         控制器、时钟或协议栈启动失败，已回收硬件资源
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @note    不依赖日志已初始化；失败由应用决定何时报告。
 */
int usb_device_init(usb_device_mode_t mode);

/**
 * @brief   软件断开并释放 USB 硬件/类资源；不切换板上供电
 * @param   无
 * @retval  ERR_OK       成功或未启动
 * @retval  ERR_HW       控制器释放失败，服务仍标记为停止
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @note    生命周期由一个应用任务串行管理；可用 init 重新接入，CDC 同步资源保留。
 */
int usb_device_deinit(void);

/**
 * @brief   等待枚举完成，使用 OS 延时让出 CPU
 * @param   [in] timeout_ms: 有限毫秒预算；0 仅查询，其他值均按所给预算等待
 * @retval  ERR_OK         主机已配置（不表示串口工具已经打开）
 * @retval  ERR_TIMEOUT    预算到期
 * @retval  ERR_NOT_READY  服务未启动
 * @retval  ERR_HW         数据通路发生错误，等待总线复位恢复
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @note    UINT32_MAX 仍为有限预算，不表示永久等待。
 */
int usb_device_wait_ready(uint32_t timeout_ms);

/**
 * @brief   获取协议状态
 * @param   [out] out_state: usb_device_state_t 的数值
 * @retval  ERR_OK     查询成功
 * @retval  ERR_PARAM  输出指针为空
 * @retval  ERR_HW     数据通路错误
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_device_get_state(uint8_t *out_state);

/**
 * @brief   查询是否已配置且未挂起（不是物理插拔检测）
 * @param   无
 * @retval  ERR_OK         当前可通信
 * @retval  ERR_NOT_READY  未配置、未启动或挂起
 * @retval  ERR_HW         数据通路错误
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_device_host_on_bus(void);

/** @brief 查询主机配置是否仍有效，包含完成枚举后的 USB 挂起状态。 */
int usb_device_host_configured(void);

#if APP_USB_MSC_EN
/** @brief 重新导出介质前清除 MSC 类的弹出状态，保留当前 USB 会话。 */
void usb_device_msc_rearm(void);
#if USBD_MSC_DEFER_FIRST_CBW
/** 仅在首次接收仍待启动且配置有效时，按介质状态或时限放行。 */
void usb_device_msc_poll(uint8_t expired);
#endif
#endif

/* ST 类和 HAL 回调共享的设备实例；业务通过上面的接口查询状态。 */
extern USBD_HandleTypeDef g_usb_device;

/* USB_DEVICE 内部回调契约：由 USB ISR 或屏蔽 USB IRQ 的任务调用。 */
int usb_device_ready(void);
usb_device_mode_t usb_device_mode(void);
int usb_device_faulted(void);
void usb_device_record_error(void);
void usb_device_bus_reset(void);
void usb_device_disconnected(void);
#endif /* USB_DEVICE_H */
