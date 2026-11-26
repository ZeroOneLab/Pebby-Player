/**
 * @file    usbd_audio.c
 * @brief   Audio Class 1.0 固定格式播放与显式反馈端点。
 */
#include "app_config.h"
#if APP_USB_AUDIO_EN
#include "usb_audio_svc.h"
#include "usbd_audio.h"
#include "usbd_core.h"
#include "usbd_ctlreq.h"
#if APP_USB_VCP_EN
#include "usbd_cdc_if.h"
#endif

#define UAC_CONTROL_INTERFACE    0u
#define UAC_STREAM_INTERFACE     1u
#define UAC_FEEDBACK_BYTES       3u
#define UAC_FEEDBACK_REFRESH     4u
#define UAC_FEEDBACK_PERIOD      (1u << UAC_FEEDBACK_REFRESH)
#define UAC_CONTROL_BYTES        30u
#if APP_USB_VCP_EN
#define AUDIO_CONFIG_BYTES       183u
#define AUDIO_NUM_INTERFACES     4u
#define CDC_CONTROL_INTERFACE    2u
#define CDC_DATA_INTERFACE       3u
#else
#define AUDIO_CONFIG_BYTES       109u
#define AUDIO_NUM_INTERFACES     2u
#endif

/* ST Device Core 会写回类型字节；OTG FIFO 按字读取，末尾留填充。 */
#if APP_USB_VCP_EN
static const uint8_t s_config_desc[] = {
#else
__ALIGN_BEGIN static uint8_t s_config_desc[] __ALIGN_END = {
#endif
    0x09u, USB_DESC_TYPE_CONFIGURATION, LOBYTE(AUDIO_CONFIG_BYTES), HIBYTE(AUDIO_CONFIG_BYTES),
    AUDIO_NUM_INTERFACES, 0x01u, 0x00u, 0xc0u, USBD_MAX_POWER,
#if APP_USB_VCP_EN
    0x08u, USB_DESC_TYPE_IAD, UAC_CONTROL_INTERFACE, 0x02u, 0x01u, 0x00u, 0x00u, 0x00u,
#endif
    /* AudioControl：USB Streaming 输入终端 1 连到 Headphones 输出终端 2。 */
    0x09u, USB_DESC_TYPE_INTERFACE, UAC_CONTROL_INTERFACE, 0x00u, 0x00u,
    0x01u, 0x01u, 0x00u, 0x00u,
    0x09u, 0x24u, 0x01u, 0x00u, 0x01u, LOBYTE(UAC_CONTROL_BYTES),
    HIBYTE(UAC_CONTROL_BYTES), 0x01u, UAC_STREAM_INTERFACE,
    0x0cu, 0x24u, 0x02u, 0x01u, 0x01u, 0x01u, 0x00u, 0x02u,
    0x03u, 0x00u, 0x00u, 0x00u,
    0x09u, 0x24u, 0x03u, 0x02u, 0x02u, 0x03u, 0x00u, 0x01u, 0x00u,
    /* AudioStreaming alt 0 空闲，alt 1 为 48 kHz、16-bit 双声道 PCM。 */
    0x09u, USB_DESC_TYPE_INTERFACE, UAC_STREAM_INTERFACE, 0x00u, 0x00u,
    0x01u, 0x02u, 0x00u, 0x00u,
    0x09u, USB_DESC_TYPE_INTERFACE, UAC_STREAM_INTERFACE, 0x01u, 0x02u,
    0x01u, 0x02u, 0x00u, 0x00u,
    0x07u, 0x24u, 0x01u, 0x01u, 0x01u, 0x01u, 0x00u,
    0x0bu, 0x24u, 0x02u, 0x01u, 0x02u, 0x02u, 0x10u, 0x01u,
    LOBYTE(USB_AUDIO_SAMPLE_RATE_HZ), HIBYTE(USB_AUDIO_SAMPLE_RATE_HZ),
    (uint8_t)(USB_AUDIO_SAMPLE_RATE_HZ >> 16),
    /* 异步数据 OUT，三字节 10.14 反馈 IN。 */
    0x09u, USB_DESC_TYPE_ENDPOINT, USB_AUDIO_DATA_EP, 0x05u, LOBYTE(USB_AUDIO_MAX_PACKET),
    HIBYTE(USB_AUDIO_MAX_PACKET), 0x01u, 0x00u, USB_AUDIO_FEEDBACK_EP,
    0x07u, 0x25u, 0x01u, 0x00u, 0x00u, 0x00u, 0x00u,
    0x09u, USB_DESC_TYPE_ENDPOINT, USB_AUDIO_FEEDBACK_EP, 0x11u, UAC_FEEDBACK_BYTES,
    0x00u, 0x01u, UAC_FEEDBACK_REFRESH, 0x00u,
#if APP_USB_VCP_EN
    /* CDC ACM：IAD、通信接口、类功能描述符、通知端点和数据接口。 */
    0x08u, USB_DESC_TYPE_IAD, CDC_CONTROL_INTERFACE, 0x02u, 0x02u, 0x02u, 0x01u, 0x00u,
    0x09u, USB_DESC_TYPE_INTERFACE, CDC_CONTROL_INTERFACE, 0x00u, 0x01u,
    0x02u, 0x02u, 0x01u, 0x00u,
    0x05u, 0x24u, 0x00u, 0x10u, 0x01u,
    0x05u, 0x24u, 0x01u, 0x00u, CDC_DATA_INTERFACE,
    0x04u, 0x24u, 0x02u, 0x02u,
    0x05u, 0x24u, 0x06u, CDC_CONTROL_INTERFACE, CDC_DATA_INTERFACE,
    0x07u, USB_DESC_TYPE_ENDPOINT, CDC_CMD_EP, USBD_EP_TYPE_INTR,
    CDC_CMD_PACKET_SIZE, 0x00u, CDC_FS_BINTERVAL,
    0x09u, USB_DESC_TYPE_INTERFACE, CDC_DATA_INTERFACE, 0x00u, 0x02u,
    0x0au, 0x00u, 0x00u, 0x00u,
    0x07u, USB_DESC_TYPE_ENDPOINT, CDC_OUT_EP, USBD_EP_TYPE_BULK,
    CDC_DATA_FS_MAX_PACKET_SIZE, 0x00u, 0x00u,
    0x07u, USB_DESC_TYPE_ENDPOINT, CDC_IN_EP, USBD_EP_TYPE_BULK,
    CDC_DATA_FS_MAX_PACKET_SIZE, 0x00u, 0x00u,
#endif
    0x00u, 0x00u, 0x00u
};
typedef char audio_config_length_check[sizeof(s_config_desc) - 3u == AUDIO_CONFIG_BYTES ? 1 : -1];
#if APP_USB_VCP_EN
typedef char audio_config_buffer_check[sizeof(s_config_desc) <= USB_AUDIO_CONFIG_BUF_SIZE ? 1 : -1];
#endif

static uint8_t s_alt;
static uint8_t s_feedback_wait;
static uint8_t s_feedback_pending;
/* OTG FIFO 按字访问；三个线上字节占一个对齐的字。 */
static uint32_t s_feedback_packet;
static uint32_t s_control_reply;

static USBD_StatusTypeDef prepare_receive(USBD_HandleTypeDef *pdev)
{
    return USBD_LL_PrepareReceive(pdev, USB_AUDIO_DATA_EP, usb_device_audio_rx_buffer(),
                                  USB_AUDIO_MAX_PACKET);
}

static void close_stream(USBD_HandleTypeDef *pdev)
{
    usb_audio_svc_set_active(0u);
    if (s_alt != 0u) {
        (void)USBD_LL_CloseEP(pdev, USB_AUDIO_DATA_EP);
        (void)USBD_LL_CloseEP(pdev, USB_AUDIO_FEEDBACK_EP);
        pdev->ep_out[USB_AUDIO_DATA_EP].is_used = 0u;
        pdev->ep_in[USB_AUDIO_FEEDBACK_EP & 0x7fu].is_used = 0u;
    }
    s_alt = 0u;
    s_feedback_pending = 0u;
}

static USBD_StatusTypeDef open_stream(USBD_HandleTypeDef *pdev)
{
    USBD_StatusTypeDef ret;

    if (s_alt != 0u) return USBD_OK;

    ret = USBD_LL_OpenEP(pdev, USB_AUDIO_DATA_EP, USBD_EP_TYPE_ISOC, USB_AUDIO_MAX_PACKET);
    if (ret != USBD_OK) return ret;
    ret = USBD_LL_OpenEP(pdev, USB_AUDIO_FEEDBACK_EP, USBD_EP_TYPE_ISOC, UAC_FEEDBACK_BYTES);
    if (ret != USBD_OK) {
        (void)USBD_LL_CloseEP(pdev, USB_AUDIO_DATA_EP);
        return ret;
    }

    pdev->ep_out[USB_AUDIO_DATA_EP].is_used = 1u;
    pdev->ep_in[USB_AUDIO_FEEDBACK_EP & 0x7fu].is_used = 1u;
    s_alt = 1u;
    s_feedback_wait = 0u;
    ret = prepare_receive(pdev);
    if (ret != USBD_OK) close_stream(pdev);
    else usb_audio_svc_set_active(1u);
    return ret;
}

static uint8_t audio_init(USBD_HandleTypeDef *pdev, uint8_t config)
{
    (void)pdev;
    (void)config;
    s_alt = 0u;
    s_feedback_pending = 0u;
    return USBD_OK;
}

static uint8_t audio_deinit(USBD_HandleTypeDef *pdev, uint8_t config)
{
    (void)config;
    close_stream(pdev);
    return USBD_OK;
}

static uint8_t audio_setup(USBD_HandleTypeDef *pdev, USBD_SetupReqTypedef *req)
{
    uint16_t interface = req->wIndex;

    if ((req->bmRequest & USB_REQ_TYPE_MASK) == USB_REQ_TYPE_STANDARD &&
        (req->bmRequest & USB_REQ_RECIPIENT_MASK) == USB_REQ_RECIPIENT_INTERFACE &&
        (interface == UAC_CONTROL_INTERFACE || interface == UAC_STREAM_INTERFACE)) {
        switch (req->bRequest) {
        case USB_REQ_GET_INTERFACE:
            if ((req->bmRequest & 0x80u) == 0u || req->wValue != 0u || req->wLength != 1u) break;
            s_control_reply = interface == UAC_STREAM_INTERFACE ? s_alt : 0u;
            return (uint8_t)USBD_CtlSendData(pdev, (uint8_t *)&s_control_reply, 1u);
        case USB_REQ_SET_INTERFACE:
            if ((req->bmRequest & 0x80u) != 0u || req->wLength != 0u || req->wValue > 1u) break;
            if (interface == UAC_CONTROL_INTERFACE && req->wValue != 0u) break;
            if (interface == UAC_STREAM_INTERFACE) {
                if (req->wValue == 0u) close_stream(pdev);
                else if (open_stream(pdev) != USBD_OK) break;
            }
            return USBD_OK;
        case USB_REQ_GET_STATUS:
            if ((req->bmRequest & 0x80u) == 0u || req->wValue != 0u || req->wLength != 2u) break;
            s_control_reply = 0u;
            return (uint8_t)USBD_CtlSendData(pdev, (uint8_t *)&s_control_reply, 2u);
        default:
            break;
        }
    }
    USBD_CtlError(pdev, req);
    return USBD_FAIL;
}

static uint8_t audio_out(USBD_HandleTypeDef *pdev, uint8_t ep)
{
    if (s_alt == 0u || ep != USB_AUDIO_DATA_EP) return USBD_OK;
    usb_audio_svc_received(usb_device_audio_rx_buffer(),
                           (uint16_t)USBD_LL_GetRxDataSize(pdev, ep));
    return (uint8_t)prepare_receive(pdev);
}

static uint8_t audio_out_incomplete(USBD_HandleTypeDef *pdev, uint8_t ep)
{
    if (s_alt == 0u || ep != USB_AUDIO_DATA_EP) return USBD_OK;
    usb_audio_svc_out_incomplete();
    return (uint8_t)prepare_receive(pdev);
}

static uint8_t audio_feedback_done(USBD_HandleTypeDef *pdev, uint8_t ep)
{
    (void)pdev;
    if (ep == (USB_AUDIO_FEEDBACK_EP & 0x7fu) && s_feedback_pending) {
        s_feedback_pending = 0u;
        usb_audio_svc_feedback_result(1u);
    }
    return USBD_OK;
}

static uint8_t audio_feedback_incomplete(USBD_HandleTypeDef *pdev, uint8_t ep)
{
    (void)pdev;
    if (ep == (USB_AUDIO_FEEDBACK_EP & 0x7fu) && s_feedback_pending) {
        s_feedback_pending = 0u;
        /* 错过主机轮询后将下一次发送推迟一帧，逐帧寻找新的轮询相位。 */
        s_feedback_wait++;
        usb_audio_svc_feedback_result(0u);
    }
    return USBD_OK;
}

static uint8_t audio_sof(USBD_HandleTypeDef *pdev)
{
    if (s_alt == 0u) return USBD_OK;
    if (s_feedback_wait != 0u) {
        s_feedback_wait--;
        return USBD_OK;
    }
    if (s_feedback_pending) return USBD_OK;

    s_feedback_packet = usb_audio_svc_feedback();
    if (USBD_LL_Transmit(pdev, USB_AUDIO_FEEDBACK_EP, (uint8_t *)&s_feedback_packet,
                         UAC_FEEDBACK_BYTES) == USBD_OK) {
        s_feedback_pending = 1u;
        s_feedback_wait = UAC_FEEDBACK_PERIOD - 1u;
        usb_audio_svc_feedback_sent(s_feedback_packet);
    }
    return USBD_OK;
}

static uint8_t *audio_config_desc(uint16_t *len)
{
#if APP_USB_VCP_EN
    uint8_t *desc = usb_device_audio_config_buffer();
    memcpy(desc, s_config_desc, sizeof(s_config_desc));
#else
    uint8_t *desc = s_config_desc;
#endif
    *len = AUDIO_CONFIG_BYTES;
    return desc;
}

void usbd_audio_bus_stopped(void)
{
    usb_audio_svc_set_active(0u);
}

void usbd_audio_bus_resumed(void)
{
    if (s_alt != 0u) {
        s_feedback_pending = 0u;
        s_feedback_wait = 0u;
        usb_audio_svc_set_active(1u);
    }
}

static USBD_ClassTypeDef s_audio_class = {
    .Init = audio_init,
    .DeInit = audio_deinit,
    .Setup = audio_setup,
    .DataIn = audio_feedback_done,
    .DataOut = audio_out,
    .SOF = audio_sof,
    .IsoINIncomplete = audio_feedback_incomplete,
    .IsoOUTIncomplete = audio_out_incomplete,
    .GetFSConfigDescriptor = audio_config_desc
};

USBD_StatusTypeDef usbd_audio_register(USBD_HandleTypeDef *pdev)
{
    USBD_StatusTypeDef ret = USBD_RegisterClass(pdev, &s_audio_class);

#if APP_USB_VCP_EN
    if (ret == USBD_OK) {
        USBD_CompositeElementTypeDef *audio = &pdev->tclasslist[USB_AUDIO_CLASS_ID];
        USBD_CompositeElementTypeDef *cdc = &pdev->tclasslist[USB_AUDIO_CDC_CLASS_ID];

        /* 回调按活动类表分派。NumClasses 为 0 让 EP0 使用类 0 提供的完整
           配置描述符，保留 UAC 异步反馈端点和交替设置。 */
        audio->ClassType = CLASS_TYPE_AUDIO;
        audio->ClassId = USB_AUDIO_CLASS_ID;
        audio->Active = 1u;
        audio->NumIf = 2u;
        audio->Ifs[0] = UAC_CONTROL_INTERFACE;
        audio->Ifs[1] = UAC_STREAM_INTERFACE;
        audio->NumEps = 2u;
        audio->Eps[0].add = USB_AUDIO_DATA_EP;
        audio->Eps[1].add = USB_AUDIO_FEEDBACK_EP;

        pdev->pClass[USB_AUDIO_CDC_CLASS_ID] = USBD_CDC_CLASS;
        cdc->ClassType = CLASS_TYPE_CDC;
        cdc->ClassId = USB_AUDIO_CDC_CLASS_ID;
        cdc->Active = 1u;
        cdc->NumIf = 2u;
        cdc->Ifs[0] = CDC_CONTROL_INTERFACE;
        cdc->Ifs[1] = CDC_DATA_INTERFACE;
        cdc->NumEps = 3u;
        cdc->Eps[0] = (USBD_EPTypeDef) { .add = CDC_IN_EP, .type = USBD_EP_TYPE_BULK, .is_used = 1u };
        cdc->Eps[1] = (USBD_EPTypeDef) { .add = CDC_OUT_EP, .type = USBD_EP_TYPE_BULK, .is_used = 1u };
        cdc->Eps[2] = (USBD_EPTypeDef) { .add = CDC_CMD_EP, .type = USBD_EP_TYPE_INTR, .is_used = 1u };
        pdev->classId = USB_AUDIO_CDC_CLASS_ID;
        ret = (USBD_StatusTypeDef)USBD_CDC_RegisterInterface(pdev, &g_usb_cdc_fops);
        pdev->classId = USB_AUDIO_CLASS_ID;
        pdev->NumClasses = 0u;
    }
#endif
    return ret;
}
#endif /* APP_USB_AUDIO_EN */
