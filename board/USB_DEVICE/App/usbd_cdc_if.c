/**
 * @file    usbd_cdc_if.c
 * @brief   CDC 有界收发队列及 ST 类回调。USB IRQ 与任务间以短临界区同步。
 */
#include "usbd_cdc_if.h"
#if APP_USB_VCP_EN
#include <limits.h>
#include <string.h>
#include "usb_device.h"
#include "os_svc.h"

#define CDC_TX_SIZE      USBD_CDC_TX_BUFFER_SIZE
#define CDC_RX_SIZE      USBD_CDC_RX_BUFFER_SIZE
#define CDC_PACKET_SIZE  CDC_DATA_FS_MAX_PACKET_SIZE

#if CDC_TX_SIZE < CDC_PACKET_SIZE || (CDC_TX_SIZE & (CDC_TX_SIZE - 1u)) != 0u || \
    CDC_RX_SIZE < CDC_PACKET_SIZE || (CDC_RX_SIZE & (CDC_RX_SIZE - 1u)) != 0u
#error "CDC ring sizes must be powers of two and hold at least one FS packet"
#endif

static os_mutex_handle_t s_tx_mutex;
static void (*volatile s_rx_notify)(void);
static volatile uint8_t s_initialized;
static volatile uint8_t s_active;
static volatile uint8_t s_enabled = APP_USB_CDC_DEFAULT;
static volatile uint8_t s_tx_inflight;
static volatile uint8_t s_rx_armed;
static volatile uint8_t s_control_lines;
static volatile uint32_t s_session;
static volatile uint32_t s_tx_write;
static volatile uint32_t s_tx_read;
static volatile uint32_t s_rx_write;
static volatile uint32_t s_rx_read;
static volatile uint32_t s_tx_rejected;
static volatile uint32_t s_tx_errors;
static volatile uint32_t s_rx_overflow;
static uint8_t s_tx_ring[CDC_TX_SIZE];
static uint8_t s_rx_ring[CDC_RX_SIZE];
/* 不使用 DMA；32 位对齐也兼容 HAL 的 FIFO 访问。 */
static uint32_t s_tx_packet[CDC_PACKET_SIZE / 4u];
static uint32_t s_rx_packet[CDC_PACKET_SIZE / 4u];
static uint8_t s_line_coding[7] = {0x00u, 0xc2u, 0x01u, 0x00u, 0u, 0u, 8u};

void usb_cdc_if_set_rx_notify(void (*notify)(void))
{
    s_rx_notify = notify;
}

static void cdc_notify_reader(void)
{
    void (*notify)(void) = s_rx_notify;
    if (notify) notify();
}

static int cdc_ready(void)
{
    return s_enabled && s_initialized && s_active && usb_device_ready();
}

static uint8_t cdc_class_id(void)
{
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) return USB_AUDIO_CDC_CLASS_ID;
#endif
    return USB_CDC_CLASS_ID;
}

/* 只在 USB ISR 或屏蔽该 IRQ 的任务临界区内调用。每次最多复制 64 字节。 */
static void cdc_tx_kick(void)
{
    uint32_t count;
    uint8_t *packet = (uint8_t *)s_tx_packet;

    if (!cdc_ready() || s_tx_inflight) return;
    count = s_tx_write - s_tx_read;
    if (count == 0u) return;
    if (count > CDC_PACKET_SIZE) count = CDC_PACKET_SIZE;
    for (uint32_t i = 0u; i < count; i++)
        packet[i] = s_tx_ring[(s_tx_read + i) & (CDC_TX_SIZE - 1u)];

    s_tx_inflight = 1u;
#ifdef USE_USBD_COMPOSITE
    uint8_t class_id = cdc_class_id();
    if (USBD_CDC_SetTxBuffer(&g_usb_device, packet, count, class_id) != USBD_OK ||
        USBD_CDC_TransmitPacket(&g_usb_device, class_id) != USBD_OK ||
#else
    if (USBD_CDC_SetTxBuffer(&g_usb_device, packet, count) != USBD_OK ||
        USBD_CDC_TransmitPacket(&g_usb_device) != USBD_OK ||
#endif
        usb_device_faulted()) {
        s_tx_inflight = 0u;
        s_tx_errors++;
        usb_device_record_error();
        return;
    }
    /* packet 在完成回调（含必要的 ZLP）前保持不变，队列可继续接受新数据。 */
    s_tx_read += count;
}

static void cdc_rx_rearm(void)
{
    uint8_t class_id;
    /* 通信关闭后继续接收并丢弃 OUT 包，避免主机旧命令积压到下次开启。 */
    if (!s_initialized || !s_active || !usb_device_ready() || s_rx_armed ||
        CDC_RX_SIZE - (s_rx_write - s_rx_read) < CDC_PACKET_SIZE) return;
    class_id = g_usb_device.classId;
    g_usb_device.classId = cdc_class_id();
    if (USBD_CDC_ReceivePacket(&g_usb_device) == USBD_OK &&
        !usb_device_faulted())
        s_rx_armed = 1u;
    g_usb_device.classId = class_id;
}

void usb_cdc_if_bus_reset(void)
{
    s_session++;
    s_active = 0u;
    s_control_lines = 0u;
    s_tx_inflight = 0u;
    s_rx_armed = 0u;
    s_tx_read = s_tx_write = 0u;
    s_rx_read = s_rx_write = 0u;
}

void usb_cdc_if_bus_resume(void)
{
    cdc_rx_rearm();
    cdc_tx_kick();
    if (s_rx_write != s_rx_read) cdc_notify_reader();
}

static int8_t cdc_class_init(void)
{
    usb_cdc_if_bus_reset();
    if (!s_initialized) return (int8_t)USBD_FAIL;
    (void)USBD_CDC_SetRxBuffer(&g_usb_device, (uint8_t *)s_rx_packet);
#ifdef USE_USBD_COMPOSITE
    (void)USBD_CDC_SetTxBuffer(&g_usb_device, (uint8_t *)s_tx_packet, 0u, g_usb_device.classId);
#else
    (void)USBD_CDC_SetTxBuffer(&g_usb_device, (uint8_t *)s_tx_packet, 0u);
#endif
    s_active = 1u;
    /* 上游在 Init 回调返回后首次准备 OUT 端点。 */
    s_rx_armed = 1u;
    return (int8_t)USBD_OK;
}

static int8_t cdc_class_deinit(void)
{
    usb_cdc_if_bus_reset();
    return (int8_t)USBD_OK;
}

static int8_t cdc_control(uint8_t cmd, uint8_t *buf, uint16_t len)
{
    if (buf == NULL) return (int8_t)USBD_FAIL;
    switch (cmd) {
    case CDC_SET_LINE_CODING:
        if (len != sizeof(s_line_coding)) return (int8_t)USBD_FAIL;
        memcpy(s_line_coding, buf, sizeof(s_line_coding));
        break;
    case CDC_GET_LINE_CODING:
        if (len != sizeof(s_line_coding)) return (int8_t)USBD_FAIL;
        memcpy(buf, s_line_coding, sizeof(s_line_coding));
        break;
    case CDC_SET_CONTROL_LINE_STATE:
        /* 无数据阶段时 ST 将 Setup request 传到 Control，而不是 7 字节数据。 */
        s_control_lines = (uint8_t)(((USBD_SetupReqTypedef *)buf)->wValue & 3u);
        break;
    default:
        /* BREAK 等控制请求不驱动 UART，也不解释成复位/升级指令。 */
        break;
    }
    return (int8_t)USBD_OK;
}

static int8_t cdc_receive(uint8_t *buf, uint32_t *len)
{
    s_rx_armed = 0u;
    if (buf == NULL || len == NULL || !s_active) return (int8_t)USBD_FAIL;
    if (*len > CDC_PACKET_SIZE || *len > CDC_RX_SIZE - (s_rx_write - s_rx_read)) {
        s_rx_overflow += *len;
        usb_device_record_error();
        return (int8_t)USBD_FAIL;
    }
    if (s_enabled) {
        for (uint32_t i = 0u; i < *len; i++)
            s_rx_ring[(s_rx_write + i) & (CDC_RX_SIZE - 1u)] = buf[i];
        s_rx_write += *len;
        if (*len) cdc_notify_reader();
    }
    /* 空间不足一个包时不再装填 OUT，主机收到 NAK；任务读出后恢复。 */
    cdc_rx_rearm();
    return (int8_t)USBD_OK;
}

static int8_t cdc_transmit_complete(uint8_t *buf, uint32_t *len, uint8_t epnum)
{
    (void)buf;
    (void)len;
    if (epnum == (CDC_IN_EP & 0x7fu)) {
        s_tx_inflight = 0u;
        cdc_tx_kick();
    }
    return (int8_t)USBD_OK;
}

USBD_CDC_ItfTypeDef g_usb_cdc_fops = {
    cdc_class_init, cdc_class_deinit, cdc_control, cdc_receive, cdc_transmit_complete
};

int usb_cdc_if_init(void)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (s_initialized) return ERR_OK;
    s_tx_mutex = os_svc_mutex_create();
    if (!s_tx_mutex) return ERR_NO_MEM;
    usb_cdc_if_bus_reset();
    s_initialized = 1u;
    return ERR_OK;
}

int usb_cdc_if_is_initialized(void)
{
    return s_initialized != 0u;
}

/* 仅切换应用通信，保留枚举、端点及已经交给硬件的发送包。 */
int usb_cdc_if_set_enabled(uint8_t enabled)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (enabled > 1u) return ERR_PARAM;
    os_svc_enter_critical();
    if (s_enabled != enabled) {
        s_enabled = enabled;
        s_session++;
        s_tx_read = s_tx_write = 0u;
        s_rx_read = s_rx_write = 0u;
        cdc_rx_rearm();
    }
    os_svc_exit_critical();
    return ERR_OK;
}

/* 单字节快照可在 USB 初始化前读取。 */
uint8_t usb_cdc_if_is_enabled(void)
{
    return s_enabled;
}

/* 会话编号用于读者丢弃跨连接或开关切换的未完成输入。 */
uint32_t usb_cdc_if_get_session(void)
{
    return s_session;
}

int usb_cdc_if_is_ready(void)
{
    int ready;
    if (os_svc_in_isr()) return 0;
    os_svc_enter_critical();
    ready = cdc_ready();
    os_svc_exit_critical();
    return ready;
}

/* 每次只扣除相邻采样的无符号差值；大预算也能跨毫秒计数回绕。 */
static uint32_t cdc_remaining_ms(uint32_t *previous, uint32_t remaining)
{
    uint32_t now = os_svc_get_tick_ms();
    uint32_t elapsed = now - *previous;
    *previous = now;
    return elapsed >= remaining ? 0u : remaining - elapsed;
}

int usb_cdc_if_write_timeout(const uint8_t *data, uint32_t len, uint32_t timeout_ms)
{
    uint32_t previous;
    uint32_t remaining = timeout_ms;
    uint32_t lock_wait = 0u;
    uint32_t session;
    uint32_t sent = 0u;
    int error = ERR_FULL;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if ((data == NULL && len != 0u) || len > INT32_MAX)
        return ERR_PARAM;
    if (len == 0u) return 0;
    if (!s_initialized || !s_enabled) return ERR_NOT_READY;
    session = s_session;
    previous = os_svc_get_tick_ms();
    for (;;) {
        os_svc_enter_critical();
        if (!cdc_ready() || s_session != session) {
            error = usb_device_faulted() ? ERR_HW : ERR_NOT_READY;
            s_tx_rejected += len;
            os_svc_exit_critical();
            return error;
        }
        os_svc_exit_critical();
        /* 分段拿锁，避免把 UINT32_MAX 的有限预算解释为 OS_WAIT_FOREVER。 */
        if (os_svc_mutex_lock(s_tx_mutex, lock_wait) == ERR_OK) break;
        remaining = cdc_remaining_ms(&previous, remaining);
        if (remaining == 0u) {
            os_svc_enter_critical();
            s_tx_rejected += len;
            os_svc_exit_critical();
            return timeout_ms ? ERR_TIMEOUT : ERR_BUSY;
        }
        lock_wait = remaining < 10u ? remaining : 10u;
    }
    while (sent < len) {
        uint32_t chunk;
        remaining = cdc_remaining_ms(&previous, remaining);
        if (timeout_ms != 0u && remaining == 0u) {
            error = ERR_TIMEOUT;
            break;
        }
        os_svc_enter_critical();
        if (!cdc_ready() || s_session != session) {
            error = usb_device_faulted() ? ERR_HW : ERR_NOT_READY;
            os_svc_exit_critical();
            break;
        }
        chunk = CDC_TX_SIZE - (s_tx_write - s_tx_read);
        if (chunk > len - sent) chunk = len - sent;
        if (chunk > CDC_PACKET_SIZE) chunk = CDC_PACKET_SIZE;
        for (uint32_t i = 0u; i < chunk; i++)
            s_tx_ring[(s_tx_write + i) & (CDC_TX_SIZE - 1u)] = data[sent + i];
        s_tx_write += chunk;
        sent += chunk;
        cdc_tx_kick();
        os_svc_exit_critical();
        if (sent == len) break;
        if (chunk == 0u) {
            if (timeout_ms == 0u) break;
            os_svc_task_delay(1u);
        }
    }
    os_svc_enter_critical();
    s_tx_rejected += len - sent;
    os_svc_exit_critical();
    (void)os_svc_mutex_unlock(s_tx_mutex);
    return sent ? (int)sent : error;
}

int usb_cdc_if_write(const uint8_t *data, uint32_t len)
{
    return usb_cdc_if_write_timeout(data, len, 0u);
}

int usb_cdc_if_read(uint8_t *data, uint32_t max_len)
{
    uint32_t got = 0u;
    uint32_t session = s_session;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if ((data == NULL && max_len != 0u) || max_len > INT32_MAX) return ERR_PARAM;
    if (max_len == 0u) return 0;
    while (got < max_len) {
        uint32_t count;
        os_svc_enter_critical();
        if (!cdc_ready() || s_session != session) {
            os_svc_exit_critical();
            return got ? (int)got : ERR_NOT_READY;
        }
        count = s_rx_write - s_rx_read;
        if (count > max_len - got) count = max_len - got;
        if (count > CDC_PACKET_SIZE) count = CDC_PACKET_SIZE;
        for (uint32_t i = 0u; i < count; i++)
            data[got + i] = s_rx_ring[(s_rx_read + i) & (CDC_RX_SIZE - 1u)];
        s_rx_read += count;
        cdc_rx_rearm();
        os_svc_exit_critical();
        got += count;
        if (count == 0u) break;
    }
    return (int)got;
}

int usb_cdc_if_wait_open(uint32_t timeout_ms)
{
    uint32_t previous;
    uint32_t remaining = timeout_ms;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_initialized || !s_enabled) return ERR_NOT_READY;
    previous = os_svc_get_tick_ms();
    for (;;) {
        int opened;
        int fault;
        if (!s_enabled) return ERR_NOT_READY;
        os_svc_enter_critical();
        opened = cdc_ready() && (s_control_lines & 1u);
        fault = usb_device_faulted();
        os_svc_exit_critical();
        if (fault) return ERR_HW;
        if (opened) return ERR_OK;
        remaining = cdc_remaining_ms(&previous, remaining);
        if (remaining == 0u) return ERR_TIMEOUT;
        os_svc_task_delay(remaining < 10u ? remaining : 10u);
    }
}

int usb_cdc_if_get_stats(usb_cdc_if_stats_t *out_stats)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!out_stats) return ERR_PARAM;
    os_svc_enter_critical();
    out_stats->tx_rejected_bytes = s_tx_rejected;
    out_stats->tx_errors = s_tx_errors;
    out_stats->rx_overflow_bytes = s_rx_overflow;
    os_svc_exit_critical();
    return ERR_OK;
}
#endif /* APP_USB_VCP_EN */
