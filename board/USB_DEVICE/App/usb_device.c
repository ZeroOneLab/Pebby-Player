/**
 * @file    usb_device.c
 * @brief   设备栈生命周期与协议状态；无 VBUS 检测时不推断物理插拔。
 */
#include "app_config.h"
#if APP_USB_EN
#include "usb_device.h"
#include "usbd_desc.h"
#include "usbd_cdc_if.h"
#include "os_svc.h"

USBD_HandleTypeDef g_usb_device;
static volatile uint8_t s_started;
static volatile uint8_t s_fault;
static volatile uint8_t s_disconnected;

int usb_device_init(void)
{
    USBD_StatusTypeDef ret;
    int cdc_ret;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (s_started) return ERR_BUSY;
    /* 数据面先准备，随后枚举 ISR 才能安全访问回调和缓冲。 */
    cdc_ret = usb_cdc_if_init();
    if (cdc_ret != ERR_OK) return cdc_ret;
    s_fault = 0u;
    s_disconnected = 0u;
    ret = USBD_Init(&g_usb_device, &g_usb_descriptors, 0u);
    if (ret == USBD_OK)
        ret = USBD_RegisterClass(&g_usb_device, USBD_CDC_CLASS);
    if (ret == USBD_OK)
        ret = (USBD_StatusTypeDef)USBD_CDC_RegisterInterface(&g_usb_device, &g_usb_cdc_fops);
    if (ret == USBD_OK) {
        /* HAL 初始化保持软断开；给主机一个可见的重新枚举窗口。 */
        os_svc_task_delay(20u);
        /* IRQ 可能在 Start 返回前触发；发布运行状态须先于连接。 */
        s_started = 1u;
        ret = USBD_Start(&g_usb_device);
    }
    if (ret != USBD_OK || s_fault) {
        s_started = 0u;
        (void)USBD_DeInit(&g_usb_device);
        usb_cdc_if_bus_reset();
        return ERR_HW;
    }
    return ERR_OK;
}

int usb_device_deinit(void)
{
    USBD_StatusTypeDef ret;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_started) return ERR_OK;
    /* 先禁止任务侧继续提交；DeInit 首先停止控制器，再释放类与硬件。 */
    s_started = 0u;
    ret = USBD_DeInit(&g_usb_device);
    usb_cdc_if_bus_reset();
    s_disconnected = 1u;
    return ret == USBD_OK ? ERR_OK : ERR_HW;
}

int usb_device_faulted(void)
{
    return s_fault != 0u;
}

void usb_device_record_error(void)
{
    s_fault = 1u;
}

void usb_device_bus_reset(void)
{
    s_fault = 0u;
    s_disconnected = 0u;
    usb_cdc_if_bus_reset();
}

void usb_device_disconnected(void)
{
    s_disconnected = 1u;
    usb_cdc_if_bus_reset();
}

int usb_device_ready(void)
{
    return s_started && !s_fault && !s_disconnected &&
           g_usb_device.dev_state == USBD_STATE_CONFIGURED;
}

int usb_device_get_state(uint8_t *out_state)
{
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!out_state) return ERR_PARAM;
    os_svc_enter_critical();
    if (!s_started || s_disconnected) {
        *out_state = USB_DEVICE_STATE_DISCONNECTED;
        os_svc_exit_critical();
        return ERR_OK;
    }
    if (s_fault) {
        os_svc_exit_critical();
        return ERR_HW;
    }
    switch (g_usb_device.dev_state) {
    case USBD_STATE_CONFIGURED: *out_state = USB_DEVICE_STATE_CONFIGURED; break;
    case USBD_STATE_SUSPENDED:  *out_state = USB_DEVICE_STATE_SUSPENDED; break;
    case USBD_STATE_ADDRESSED:  *out_state = USB_DEVICE_STATE_ADDRESSED; break;
    default:                   *out_state = USB_DEVICE_STATE_POWERED; break;
    }
    os_svc_exit_critical();
    return ERR_OK;
}

int usb_device_host_on_bus(void)
{
    uint8_t state;
    int ret = usb_device_get_state(&state);
    if (ret != ERR_OK) return ret;
    return state == USB_DEVICE_STATE_CONFIGURED ? ERR_OK : ERR_NOT_READY;
}

int usb_device_wait_ready(uint32_t timeout_ms)
{
    uint32_t previous;
    uint32_t remaining = timeout_ms;
    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (!s_started) return ERR_NOT_READY;
    previous = os_svc_get_tick_ms();
    for (;;) {
        uint32_t now;
        uint32_t elapsed;
        int ret = usb_device_host_on_bus();
        if (ret == ERR_OK || ret == ERR_HW) return ret;
        now = os_svc_get_tick_ms();
        elapsed = now - previous;
        previous = now;
        if (elapsed >= remaining) return ERR_TIMEOUT;
        remaining -= elapsed;
        os_svc_task_delay(remaining < 10u ? remaining : 10u);
    }
}
#endif /* APP_USB_EN */
