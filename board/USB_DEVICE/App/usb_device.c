/**
 * @file    usb_device.c
 * @brief   设备栈生命周期与协议状态；无 VBUS 检测时不推断物理插拔。
 */
#include "app_config.h"
#if APP_USB_EN
#include "usb_device.h"
#include "usbd_desc.h"
#include "usbd_cdc_if.h"
#include "usbd_storage_if.h"
#if APP_USB_AUDIO_EN
#include "usbd_audio.h"
#endif
#ifdef USE_USBD_COMPOSITE
#include "usbd_composite_builder.h"
#endif
#include "os_svc.h"

USBD_HandleTypeDef g_usb_device;
static volatile uint8_t s_started;
static volatile uint8_t s_fault;
static volatile uint8_t s_disconnected;
static usb_device_mode_t s_mode;
#ifdef USE_USBD_COMPOSITE
static uint8_t s_cdc_endpoints[] = { CDC_IN_EP, CDC_OUT_EP, CDC_CMD_EP };
#if APP_USB_MSC_EN
static uint8_t s_msc_endpoints[] = { MSC_EPIN_ADDR, MSC_EPOUT_ADDR };
#endif
#endif

#if APP_USB_MSC_EN
void usb_device_msc_rearm(void)
{
    USBD_MSC_BOT_HandleTypeDef *msc;

    os_svc_enter_critical();
    msc = g_usb_device.pClassDataCmsit[USB_MSC_CLASS_ID];
    if (s_mode == USB_DEVICE_MODE_READER && msc && msc->scsi_medium_state == SCSI_MEDIUM_EJECTED)
        msc->scsi_medium_state = SCSI_MEDIUM_UNLOCKED;
    os_svc_exit_critical();
}

#if USBD_MSC_DEFER_FIRST_CBW
void usb_device_msc_poll(uint8_t expired)
{
    USBD_MSC_BOT_HandleTypeDef *msc;

    /* 每次都取当前类实例。断线、总线复位或 BOT Reset 后不重复提交旧接收。 */
    os_svc_enter_critical();
    msc = g_usb_device.pClassDataCmsit[USB_MSC_CLASS_ID];
    if (usb_device_ready() && usb_device_mode() == USB_DEVICE_MODE_READER && msc &&
        msc->bot_state == USBD_BOT_WAIT_MEDIA &&
        (expired || !USBD_MSC_MediaPreparing(0u))) {
        msc->bot_state = USBD_BOT_IDLE;
        (void)USBD_LL_PrepareReceive(&g_usb_device, MSC_EPOUT_ADDR,
                                     (uint8_t *)&msc->cbw, USBD_BOT_CBW_LENGTH);
    }
    os_svc_exit_critical();
}
#endif
#endif

usb_device_mode_t usb_device_mode(void)
{
    return s_mode;
}

/* 每次启动只注册当前会话所需的类。读卡器不带 CDC 接口或 IAD。 */
static USBD_StatusTypeDef usb_device_register(USBD_HandleTypeDef *dev)
{
#if APP_USB_VCP_EN || APP_USB_MSC_EN
    USBD_StatusTypeDef ret;
#endif
    switch (s_mode) {
#if APP_USB_AUDIO_EN
    case USB_DEVICE_MODE_AUDIO:
        return usbd_audio_register(dev);
#endif
#if APP_USB_VCP_EN
    case USB_DEVICE_MODE_CONSOLE:
#ifdef USE_USBD_COMPOSITE
        ret = USBD_RegisterClassComposite(dev, USBD_CDC_CLASS, CLASS_TYPE_CDC, s_cdc_endpoints);
#else
        ret = USBD_RegisterClass(dev, USBD_CDC_CLASS);
#endif
        if (ret != USBD_OK) return ret;
        dev->classId = USB_CDC_CLASS_ID;
        return (USBD_StatusTypeDef)USBD_CDC_RegisterInterface(dev, &g_usb_cdc_fops);
#endif
#if APP_USB_MSC_EN
    case USB_DEVICE_MODE_READER:
#ifdef USE_USBD_COMPOSITE
        ret = USBD_RegisterClassComposite(dev, &USBD_MSC, CLASS_TYPE_MSC, s_msc_endpoints);
        if (ret != USBD_OK || !dev->pConfDesc) return USBD_FAIL;
        /* 构建器默认省略接口字符串，保持与独立 MSC 的描述符一致。 */
        ((USBD_IfDescTypeDef *)((uint8_t *)dev->pConfDesc + USB_LEN_CFG_DESC))->iInterface =
            USBD_IDX_INTERFACE_STR;
#else
        ret = USBD_RegisterClass(dev, &USBD_MSC);
        if (ret != USBD_OK) return ret;
#endif
        dev->classId = USB_MSC_CLASS_ID;
        return (USBD_StatusTypeDef)USBD_MSC_RegisterStorage(dev, &USBD_Storage_Interface_fops_FS);
#endif
    default:
        return USBD_FAIL;
    }
}

int usb_device_init(usb_device_mode_t mode)
{
    USBD_StatusTypeDef ret;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    if (s_started) return ERR_BUSY;
#if !APP_USB_AUDIO_EN
    if (mode == USB_DEVICE_MODE_AUDIO) return ERR_NOT_SUPPORT;
#endif
#if !APP_USB_VCP_EN
    if (mode == USB_DEVICE_MODE_CONSOLE) return ERR_NOT_SUPPORT;
#endif
#if !APP_USB_MSC_EN
    if (mode == USB_DEVICE_MODE_READER) return ERR_NOT_SUPPORT;
#endif
    /* CDC 缓冲和同步对象在主机枚举前准备好。 */
#if APP_USB_VCP_EN
    if (mode != USB_DEVICE_MODE_READER) {
        int port_ret = usb_cdc_if_init();
        if (port_ret != ERR_OK) return port_ret;
    }
#endif
    /* 新会话同时清空设备句柄和复合描述符的写入位置。 */
    memset(&g_usb_device, 0, sizeof(g_usb_device));
#ifdef USE_USBD_COMPOSITE
    (void)USBD_CMPST_ClearConfDesc(&g_usb_device);
#endif
    s_mode = mode;
    s_fault = 0u;
    s_disconnected = 0u;
    ret = USBD_Init(&g_usb_device, &g_usb_descriptors, 0u);
    if (ret == USBD_OK) ret = usb_device_register(&g_usb_device);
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
        usb_device_disconnected();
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
    os_svc_enter_critical();
    usb_device_disconnected();
    ret = USBD_DeInit(&g_usb_device);
    os_svc_exit_critical();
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
#if APP_USB_VCP_EN
    usb_cdc_if_bus_reset();
#endif
}

void usb_device_disconnected(void)
{
    s_disconnected = 1u;
#if APP_USB_AUDIO_EN
    if (s_mode == USB_DEVICE_MODE_AUDIO) usbd_audio_bus_stopped();
#endif
#if APP_USB_VCP_EN
    usb_cdc_if_bus_reset();
#endif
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

int usb_device_host_configured(void)
{
    int ret = ERR_NOT_READY;

    if (os_svc_in_isr()) return ERR_WRONG_CONTEXT;
    os_svc_enter_critical();
    if (s_started && !s_disconnected) {
        /* 已配置的主机挂起后，读卡器仍可在任务中准备介质。 */
        if (s_fault) ret = ERR_HW;
        else if (g_usb_device.dev_state == USBD_STATE_CONFIGURED ||
                 (g_usb_device.dev_state == USBD_STATE_SUSPENDED &&
                  g_usb_device.dev_old_state == USBD_STATE_CONFIGURED))
            ret = ERR_OK;
    }
    os_svc_exit_critical();
    return ret;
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
