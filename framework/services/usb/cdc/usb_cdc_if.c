/**
 * @file    usb_cdc_if.c
 * @brief   USB CDC（虚拟串口）适配层 —— CDC 数据通路实现
 *
 * 数据通路：
 *   - 接收：EP4 中断（USB_CDC_Data_Out）→ 接收环形缓冲 → 任务读取（usb_cdc_if_read）
 *   - 发送：任务写入（usb_cdc_if_write）→ 发送环形缓冲 → EP5 分片发送
 *     （首包由写入方在关中断临界区触发，后续包由发送完成中断续发）
 *
 * 并发约定（USB 中断优先级高于内核可屏蔽阈值，中断内不得调用 RTOS API）：
 *   - 发送缓冲：多任务写入（互斥锁串行化）；USB 中断消费（tail 仅中断侧更新）；
 *     写指针发布与首包启动在关中断临界区内完成，与发送完成中断互斥
 *   - 接收缓冲：仅 USB 中断写入（head）、仅单读者任务消费（tail），无锁
 *   - 主机未配置（枚举未完成）时收发一律丢弃
 */

#include "usb_cdc_if.h"

#include "app_config.h"

#if APP_USB_VCP_EN

#include <string.h>

#include "error_code.h"
#include "os_svc.h"

#include "usb_lib.h"
#include "usb_pwr.h"

#define USB_CDC_TX_BUF_SIZE     1024u   /**< 发送环形缓冲（字节） */
#define USB_CDC_RX_BUF_SIZE     256u    /**< 接收环形缓冲（字节） */
#define USB_CDC_PKT_MAX         64u     /**< 端点最大包长（字节） */

/* ================================================================
 *  静态变量（单实例）
 * ================================================================ */

static uint8_t  s_tx_buf[USB_CDC_TX_BUF_SIZE];
static volatile uint32_t s_tx_head;     /**< 写入位置（字节计数，uint32 自然回绕） */
static volatile uint32_t s_tx_tail;     /**< 发送位置（仅 USB 中断更新） */
static volatile uint8_t  s_tx_busy;     /**< EP5 有数据在发送 */

static uint8_t  s_rx_buf[USB_CDC_RX_BUF_SIZE];
static volatile uint32_t s_rx_head;     /**< 写入位置（仅 USB 中断更新） */
static volatile uint32_t s_rx_tail;     /**< 读出位置（仅任务侧更新） */

static uint8_t  s_pkt[USB_CDC_PKT_MAX]; /**< PMA 与环形缓冲间的中转包（仅中断内使用） */

static os_mutex_handle_t s_tx_lock;     /**< 多任务写发送缓冲的互斥 */
static uint8_t  s_inited;

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 取一包数据发往 EP5（关中断临界区或 USB 中断内调用） */
static void usb_cdc_tx_kick(void)
{
    uint32_t t = s_tx_tail;
    uint32_t used = s_tx_head - t;
    uint32_t n, first;

    if (used == 0u) {
        s_tx_busy = 0u;
        return;
    }

    n     = (used > USB_CDC_PKT_MAX) ? USB_CDC_PKT_MAX : used;
    first = t % USB_CDC_TX_BUF_SIZE;
    if (first + n <= USB_CDC_TX_BUF_SIZE) {
        USB_SIL_Write(ENDP5, &s_tx_buf[first], n);
    } else {
        uint32_t seg = USB_CDC_TX_BUF_SIZE - first;
        memcpy(&s_pkt[0], &s_tx_buf[first], seg);
        memcpy(&s_pkt[seg], &s_tx_buf[0], n - seg);
        USB_SIL_Write(ENDP5, s_pkt, n);
    }

    s_tx_tail = t + n;
    SetEPTxValid(ENDP5);
    s_tx_busy = 1u;
}

/* ================================================================
 *  服务接口（任务上下文）
 * ================================================================ */

int usb_cdc_if_init(void)
{
    if (s_inited) return ERR_BUSY;

    s_tx_lock = os_svc_mutex_create();
    if (!s_tx_lock) return ERR_NO_MEM;

    s_inited = 1u;
    return ERR_OK;
}

int usb_cdc_if_is_ready(void)
{
    return (bDeviceState == (uint32_t)CONFIGURED) ? 1 : 0;
}

int usb_cdc_if_write(const uint8_t *data, uint32_t len)
{
    uint32_t h, t, space, n, first;
    int rc = ERR_OK;

    if (!data || len == 0u) return ERR_PARAM;

    /* 未初始化或主机未配置：丢弃 */
    if (!s_inited || !usb_cdc_if_is_ready()) return ERR_NOT_READY;

    os_svc_mutex_lock(s_tx_lock, OS_WAIT_FOREVER);

    /* 预留空间：读取消费位置需与发送完成中断串行 */
    __disable_irq();
    h     = s_tx_head;
    t     = s_tx_tail;
    space = USB_CDC_TX_BUF_SIZE - (h - t);
    n     = (len <= space) ? len : space;
    __enable_irq();

    if (n < len) rc = ERR_FULL;

    if (n != 0u) {
        /* 拷贝到预留区：消费侧只会读更早的数据，与本次拷贝互不重叠 */
        first = h % USB_CDC_TX_BUF_SIZE;
        if (first + n <= USB_CDC_TX_BUF_SIZE) {
            memcpy(&s_tx_buf[first], data, n);
        } else {
            uint32_t seg = USB_CDC_TX_BUF_SIZE - first;
            memcpy(&s_tx_buf[first], data, seg);
            memcpy(&s_tx_buf[0], &data[seg], n - seg);
        }

        /* 发布写指针并启动首包发送（与发送完成中断串行） */
        __disable_irq();
        s_tx_head = h + n;
        if (!s_tx_busy) {
            usb_cdc_tx_kick();
        }
        __enable_irq();
    }

    os_svc_mutex_unlock(s_tx_lock);
    return rc;
}

int usb_cdc_if_read(uint8_t *data, uint32_t max_len)
{
    uint32_t h, t, n, first;

    if (!data || max_len == 0u) return 0;

    h = s_rx_head;
    t = s_rx_tail;
    n = h - t;
    if (n == 0u) return 0;
    if (n > max_len) n = max_len;

    first = t % USB_CDC_RX_BUF_SIZE;
    if (first + n <= USB_CDC_RX_BUF_SIZE) {
        memcpy(data, &s_rx_buf[first], n);
    } else {
        uint32_t seg = USB_CDC_RX_BUF_SIZE - first;
        memcpy(data, &s_rx_buf[first], seg);
        memcpy(&data[seg], &s_rx_buf[0], n - seg);
    }

    s_rx_tail = t + n;
    return (int)n;
}

/* ================================================================
 *  CDC 端点数据处理契约（USB 中断上下文，usb_endp.c 调用）
 * ================================================================ */

/* EP4 数据到达：读入接收缓冲（空间不足丢弃本包） */
void USB_CDC_Data_Out(void)
{
    uint32_t len = GetEPRxCount(ENDP4);
    uint32_t h, t, space;

    if (len > USB_CDC_PKT_MAX) len = USB_CDC_PKT_MAX;

    PMAToUserBufferCopy(s_pkt, GetEPRxAddr(ENDP4), len);
    SetEPRxValid(ENDP4);

    h     = s_rx_head;
    t     = s_rx_tail;
    space = USB_CDC_RX_BUF_SIZE - (h - t);
    if (len <= space) {
        uint32_t first = h % USB_CDC_RX_BUF_SIZE;
        if (first + len <= USB_CDC_RX_BUF_SIZE) {
            memcpy(&s_rx_buf[first], s_pkt, len);
        } else {
            uint32_t seg = USB_CDC_RX_BUF_SIZE - first;
            memcpy(&s_rx_buf[first], s_pkt, seg);
            memcpy(&s_rx_buf[0], &s_pkt[seg], len - seg);
        }
        s_rx_head = h + len;
    }
}

/* EP5 发送完成：续发缓冲中的下一包 */
void USB_CDC_Data_In(void)
{
    usb_cdc_tx_kick();
}

#endif /* APP_USB_VCP_EN */
