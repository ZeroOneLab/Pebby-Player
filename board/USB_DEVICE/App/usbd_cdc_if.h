/**
 * @file    usbd_cdc_if.h
 * @brief   CDC 任务侧数据面；协议回调留在实现内，不绑定 UART、Shell 或日志。
 * @note    写成功表示进入有界队列，不保证电脑应用已经收取；不保存离线历史。
 */
#ifndef USBD_CDC_IF_H
#define USBD_CDC_IF_H
#include "app_config.h"
#if APP_USB_VCP_EN
#include <stdint.h>
#include "error_code.h"
#include "usbd_cdc.h"

/** 生命周期内累计计数，32 位自然回绕；拒收不等同于 USB 总线丢包。 */
typedef struct {
    uint32_t tx_rejected_bytes; /**< 写调用中未进入队列的字节数 */
    uint32_t tx_errors;         /**< 提交发送失败次数 */
    uint32_t rx_overflow_bytes; /**< 防御性接收越界计数；正常路径采用端点背压 */
} usb_cdc_if_stats_t;

/**
 * @brief   准备同步资源；由 usb_device_init 在启动设备栈前调用
 * @param   无
 * @retval  ERR_OK       成功或此前已准备
 * @retval  ERR_NO_MEM   互斥锁创建失败
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_cdc_if_init(void);

/** 注册常驻接收通知。回调可能在 USB 中断中运行，只用于唤醒读任务。 */
void usb_cdc_if_set_rx_notify(void (*notify)(void));

/**
 * @brief   查询是否已准备数据面（不表示已枚举）
 * @param   无
 * @retval  非 0 已准备
 * @retval  0    未准备
 */
int usb_cdc_if_is_initialized(void);

/**
 * @brief   切换应用通信；任务上下文，可在 USB 初始化前调用，默认开启
 * @param   [in] enabled: 0 关闭，1 开启
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    超出 0/1
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @note    丢弃软件收发队列；在途发送包仍可完成。已枚举的接口和其他 USB
 *          功能继续运行，关闭期间收到的 OUT 包直接丢弃；总线复位不改变开关。
 */
int usb_cdc_if_set_enabled(uint8_t enabled);

/**
 * @brief   查询应用通信开关，可在初始化前调用
 * @param   无
 * @retval  1 开启
 * @retval  0 关闭
 */
uint8_t usb_cdc_if_is_enabled(void);

/**
 * @brief   获取会话编号；连接复位及通信开关改变时递增，32 位自然回绕
 * @param   无
 * @retval  会话编号 单次原子快照；不表示设备已就绪
 */
uint32_t usb_cdc_if_get_session(void);

/**
 * @brief   查询是否通信开启、已配置且未挂起/故障；不以 DTR 作为收发硬条件
 * @param   无
 * @retval  非 0 可用
 * @retval  0    不可用或 ISR 调用
 */
int usb_cdc_if_is_ready(void);

/**
 * @brief   非阻塞发送；多任务串行，锁竞争或队满时立即返回
 * @param   [in] data: 输入数据；len 为 0 时允许为空
 * @param   [in] len: 请求字节数，最大 INT32_MAX
 * @retval  非负数 实际进入队列的字节数，可小于 len（与历史未实现契约不同）
 * @retval  ERR_BUSY       发送锁被占用
 * @retval  ERR_FULL       未接纳任何字节，队列已满
 * @retval  ERR_NOT_READY  通信关闭、未准备、未配置、挂起或会话已切换
 * @retval  ERR_HW         传输故障，等待 USB 复位恢复
 * @retval  ERR_PARAM      参数无效
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_cdc_if_write(const uint8_t *data, uint32_t len);

/**
 * @brief   有界等待发送，供交互输出使用；同样返回实际接纳量，不保证主机收取
 * @param   [in] data: 输入数据
 * @param   [in] len: 请求字节数，最大 INT32_MAX
 * @param   [in] timeout_ms: 等锁和等空间共用的有限毫秒预算；0 等同非阻塞
 * @retval  非负数 实际进入队列的字节数
 * @retval  ERR_TIMEOUT 未接纳任何字节且等待预算到期
 * @retval  其他错误码 与 usb_cdc_if_write 相同
 * @note    UINT32_MAX 仍为有限预算，不表示永久等待。
 */
int usb_cdc_if_write_timeout(const uint8_t *data, uint32_t len, uint32_t timeout_ms);

/**
 * @brief   非阻塞读取；单读者，释放空间后自动恢复 OUT 端点
 * @param   [out] data: 输出缓冲
 * @param   [in] max_len: 最大字节数，最大 INT32_MAX；0 时允许空指针
 * @retval  非负数 实际读取量，0 表示无数据
 * @retval  ERR_PARAM      参数无效
 * @retval  ERR_NOT_READY  当前不可通信
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_cdc_if_read(uint8_t *data, uint32_t max_len);

/**
 * @brief   等待已配置且主机置 DTR（打开意图），总预算到期仍允许应用继续启动
 * @param   [in] timeout_ms: 有限毫秒预算；0 仅查询，其他值均按所给预算等待
 * @retval  ERR_OK         已配置且 DTR 有效，不保证主机正在读取
 * @retval  ERR_TIMEOUT    到期（包括终端不使用 DTR 的情况）
 * @retval  ERR_NOT_READY  数据面未初始化或通信关闭（立即结束等待）
 * @retval  ERR_HW         传输故障
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 * @note    UINT32_MAX 仍为有限预算，不表示永久等待。
 */
int usb_cdc_if_wait_open(uint32_t timeout_ms);

/**
 * @brief   获取收发统计快照
 * @param   [out] out_stats: 统计信息
 * @retval  ERR_OK         成功
 * @retval  ERR_PARAM      输出指针为空
 * @retval  ERR_WRONG_CONTEXT  ISR 调用
 */
int usb_cdc_if_get_stats(usb_cdc_if_stats_t *out_stats);

/* ST 类接口及总线回调：由 USB ISR 或屏蔽 USB IRQ 的任务调用。 */
extern USBD_CDC_ItfTypeDef g_usb_cdc_fops;
void usb_cdc_if_bus_reset(void);
void usb_cdc_if_bus_resume(void);
#endif /* APP_USB_VCP_EN */
#endif /* USBD_CDC_IF_H */
