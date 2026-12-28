/**
 * @file    usbd_conf.c
 * @brief   ST USB Device 与 STM32F4 HAL PCD 的 LL/中断适配。
 * @note    不切系统时钟、不进睡眠、不在 ISR 输出日志。双功能 FS FIFO 使用 288 words。
 */
#include "app_config.h"
#if APP_USB_EN
#if APP_USB_AUDIO_EN
#include "usb_audio_svc.h"
#endif
#include "usb_device.h"
#include "usbd_cdc_if.h"
#include "bsp_usb.h"
#if APP_USB_AUDIO_EN
#include "usbd_audio.h"
#endif
#if APP_USB_MSC_EN
#include "usbd_msc.h"
#endif

static PCD_HandleTypeDef s_pcd;
static uint8_t s_hw_prepared;
static uint8_t s_pcd_initialized;
#if APP_USB_VCP_EN
static uint8_t s_cdc_pool_used;
static USBD_CDC_HandleTypeDef s_cdc_pool;
#endif
#if APP_USB_MSC_EN
static uint8_t s_msc_pool_used;
#endif
#if APP_USB_MSC_EN || APP_USB_AUDIO_EN
/* 端点和描述符的存储随 USB 配置使用，和耳机播放任务的生命周期独立。 */
static union {
#if APP_USB_MSC_EN
    USBD_MSC_BOT_HandleTypeDef msc;
#endif
#if APP_USB_AUDIO_EN
    struct {
        uint32_t packet[USB_AUDIO_MAX_PACKET / sizeof(uint32_t)];
#if APP_USB_VCP_EN
        uint8_t config[USB_AUDIO_CONFIG_BUF_SIZE];
#endif
    } audio;
#endif
} s_storage;
#endif
#if APP_USB_VCP_EN && APP_USB_MSC_EN
/* ST 分配回调只提供大小；升级类结构后仍须能区分两个静态池。 */
typedef char usb_class_pool_sizes_differ[
    sizeof(USBD_CDC_HandleTypeDef) != sizeof(USBD_MSC_BOT_HandleTypeDef) ? 1 : -1];
#endif

void *usb_device_static_alloc(uint32_t size)
{
#if APP_USB_VCP_EN
    if (size == sizeof(s_cdc_pool) && !s_cdc_pool_used) {
        s_cdc_pool_used = 1u;
        return &s_cdc_pool;
    }
#endif
#if APP_USB_MSC_EN
    if (size == sizeof(s_storage.msc) && !s_msc_pool_used &&
        usb_device_mode() == USB_DEVICE_MODE_READER) {
        s_msc_pool_used = 1u;
        return &s_storage.msc;
    }
#endif
    return NULL;
}

void usb_device_static_free(void *ptr)
{
#if APP_USB_VCP_EN
    if (ptr == &s_cdc_pool) s_cdc_pool_used = 0u;
#endif
#if APP_USB_MSC_EN
    if (ptr == &s_storage.msc) s_msc_pool_used = 0u;
#endif
}

#if APP_USB_AUDIO_EN && APP_USB_VCP_EN
uint8_t *usb_device_audio_config_buffer(void)
{
    return s_storage.audio.config;
}
#endif

#if APP_USB_AUDIO_EN
uint8_t *usb_device_audio_rx_buffer(void)
{
    return (uint8_t *)s_storage.audio.packet;
}
#endif

static USBD_StatusTypeDef usb_ll_result(HAL_StatusTypeDef ret)
{
    if (ret == HAL_OK) return USBD_OK;
    /* 上游若忽略 LL 返回值，服务仍不能把失败报告成可用。复位后再恢复。 */
    usb_device_record_error();
    return USBD_FAIL;
}

USBD_StatusTypeDef USBD_LL_Init(USBD_HandleTypeDef *pdev)
{
    int ret;
    memset(&s_pcd, 0, sizeof(s_pcd));
    s_pcd.Instance = USB_OTG_FS;
    s_pcd.Init.dev_endpoints = 4u;
    s_pcd.Init.speed = PCD_SPEED_FULL;
    s_pcd.Init.dma_enable = DISABLE;
    s_pcd.Init.phy_itface = PCD_PHY_EMBEDDED;
    s_pcd.Init.Sof_enable = usb_device_mode() == USB_DEVICE_MODE_AUDIO ? ENABLE : DISABLE;
    s_pcd.Init.low_power_enable = DISABLE;
    s_pcd.Init.lpm_enable = DISABLE;
    s_pcd.Init.vbus_sensing_enable = DISABLE;
    s_pcd.Init.use_dedicated_ep1 = DISABLE;
    s_pcd.pData = pdev;
    pdev->pData = &s_pcd;

    ret = bsp_usb_init();
    if (ret != ERR_OK && ret != ERR_BUSY) return USBD_FAIL;
    s_hw_prepared = 1u;
    if (HAL_PCD_Init(&s_pcd) != HAL_OK) return USBD_FAIL;
    s_pcd_initialized = 1u;
    if (HAL_PCDEx_SetRxFiFo(&s_pcd, 128u) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&s_pcd, 0u, 64u) != HAL_OK)
        return USBD_FAIL;
#if APP_USB_AUDIO_EN && !APP_USB_VCP_EN
    /* 声卡只需要 EP1 IN 反馈；RX FIFO 可容纳两个最大 196 B 音频包。 */
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO)
        return HAL_PCDEx_SetTxFiFo(&s_pcd, 1u, 32u) == HAL_OK ? USBD_OK : USBD_FAIL;
#endif
    if (HAL_PCDEx_SetTxFiFo(&s_pcd, 1u, 48u) != HAL_OK ||
        HAL_PCDEx_SetTxFiFo(&s_pcd, 2u, 16u) != HAL_OK)
        return USBD_FAIL;
#if APP_USB_AUDIO_EN && APP_USB_VCP_EN
    /* 复合声卡的反馈端点。 */
    if (HAL_PCDEx_SetTxFiFo(&s_pcd, 3u, 32u) != HAL_OK) return USBD_FAIL;
#endif
    return USBD_OK;
}

USBD_StatusTypeDef USBD_LL_DeInit(USBD_HandleTypeDef *pdev)
{
    HAL_StatusTypeDef ret = HAL_OK;
    (void)pdev;
    if (s_hw_prepared) {
        HAL_NVIC_DisableIRQ(OTG_FS_IRQn);
        /* Init 失败也可能留下使能的控制器，不能只释放引脚。 */
        if (s_pcd.Instance != NULL) ret = HAL_PCD_DeInit(&s_pcd);
        bsp_usb_deinit();
    }
    s_pcd_initialized = 0u;
    s_hw_prepared = 0u;
#if APP_USB_VCP_EN
    s_cdc_pool_used = 0u;
#endif
#if APP_USB_MSC_EN
    s_msc_pool_used = 0u;
#endif
    return ret == HAL_OK ? USBD_OK : USBD_FAIL;
}

USBD_StatusTypeDef USBD_LL_Start(USBD_HandleTypeDef *pdev)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_Start(&s_pcd));
}
USBD_StatusTypeDef USBD_LL_Stop(USBD_HandleTypeDef *pdev)
{
    (void)pdev;
    return s_pcd_initialized ? usb_ll_result(HAL_PCD_Stop(&s_pcd)) : USBD_OK;
}
USBD_StatusTypeDef USBD_LL_OpenEP(USBD_HandleTypeDef *pdev, uint8_t addr, uint8_t type, uint16_t mps)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_EP_Open(&s_pcd, addr, mps, type));
}
USBD_StatusTypeDef USBD_LL_CloseEP(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return s_pcd_initialized ? usb_ll_result(HAL_PCD_EP_Close(&s_pcd, addr)) : USBD_OK;
}
USBD_StatusTypeDef USBD_LL_FlushEP(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
#ifdef USE_USBD_COMPOSITE
    /* 仅复合声卡需要保护共享的 RX FIFO。独立 MSC 可以完整清除 halt。 */
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO && (addr & 0x80u) == 0u) return USBD_OK;
#endif
    return usb_ll_result(HAL_PCD_EP_Flush(&s_pcd, addr));
}
USBD_StatusTypeDef USBD_LL_StallEP(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_EP_SetStall(&s_pcd, addr));
}
USBD_StatusTypeDef USBD_LL_ClearStallEP(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_EP_ClrStall(&s_pcd, addr));
}
uint8_t USBD_LL_IsStallEP(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return (addr & 0x80u) ? s_pcd.IN_ep[addr & 0x7fu].is_stall :
                            s_pcd.OUT_ep[addr & 0x7fu].is_stall;
}
USBD_StatusTypeDef USBD_LL_SetUSBAddress(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_SetAddress(&s_pcd, addr));
}
USBD_StatusTypeDef USBD_LL_Transmit(USBD_HandleTypeDef *pdev, uint8_t addr, uint8_t *buf, uint32_t size)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_EP_Transmit(&s_pcd, addr, buf, size));
}
USBD_StatusTypeDef USBD_LL_PrepareReceive(USBD_HandleTypeDef *pdev, uint8_t addr, uint8_t *buf, uint32_t size)
{
    (void)pdev;
    return usb_ll_result(HAL_PCD_EP_Receive(&s_pcd, addr, buf, size));
}
uint32_t USBD_LL_GetRxDataSize(USBD_HandleTypeDef *pdev, uint8_t addr)
{
    (void)pdev;
    return HAL_PCD_EP_GetRxCount(&s_pcd, addr);
}
void USBD_LL_Delay(uint32_t ms)
{
    HAL_Delay(ms);
}

void OTG_FS_IRQHandler(void)
{
    HAL_PCD_IRQHandler(&s_pcd);
}
void HAL_PCD_SetupStageCallback(PCD_HandleTypeDef *hpcd)
{
    (void)USBD_LL_SetupStage(hpcd->pData, (uint8_t *)hpcd->Setup);
}
void HAL_PCD_DataOutStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    (void)USBD_LL_DataOutStage(hpcd->pData, epnum, hpcd->OUT_ep[epnum].xfer_buff);
}
void HAL_PCD_DataInStageCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    (void)USBD_LL_DataInStage(hpcd->pData, epnum, hpcd->IN_ep[epnum].xfer_buff);
}
#if APP_USB_AUDIO_EN
void HAL_PCD_SOFCallback(PCD_HandleTypeDef *hpcd)
{
    (void)USBD_LL_SOF(hpcd->pData);
}
void HAL_PCD_ISOINIncompleteCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    USBD_HandleTypeDef *dev = hpcd->pData;
    uint32_t class_id = dev->classId;

    /* ST Core 的 incomplete 回调使用当前类，CDC 刚处理完时也须送给音频类。 */
    if (usb_device_mode() != USB_DEVICE_MODE_AUDIO) return;
    dev->classId = USB_AUDIO_CLASS_ID;
    (void)USBD_LL_IsoINIncomplete(dev, epnum);
    dev->classId = class_id;
}
void HAL_PCD_ISOOUTIncompleteCallback(PCD_HandleTypeDef *hpcd, uint8_t epnum)
{
    USBD_HandleTypeDef *dev = hpcd->pData;
    uint32_t class_id = dev->classId;

    if (usb_device_mode() != USB_DEVICE_MODE_AUDIO) return;
    dev->classId = USB_AUDIO_CLASS_ID;
    (void)USBD_LL_IsoOUTIncomplete(dev, epnum);
    dev->classId = class_id;
}
#endif
void HAL_PCD_ResetCallback(PCD_HandleTypeDef *hpcd)
{
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) usbd_audio_bus_stopped();
#endif
    usb_device_bus_reset();
    (void)USBD_LL_SetSpeed(hpcd->pData, USBD_SPEED_FULL);
    (void)USBD_LL_Reset(hpcd->pData);
}
void HAL_PCD_SuspendCallback(PCD_HandleTypeDef *hpcd)
{
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) usbd_audio_bus_stopped();
#endif
    /* 挂起不是拔线：保留配置/传输状态，不切系统时钟或启用低功耗。 */
    (void)USBD_LL_Suspend(hpcd->pData);
}
void HAL_PCD_ResumeCallback(PCD_HandleTypeDef *hpcd)
{
    (void)USBD_LL_Resume(hpcd->pData);
#if APP_USB_AUDIO_EN
    if (usb_device_mode() == USB_DEVICE_MODE_AUDIO) usbd_audio_bus_resumed();
#endif
#if APP_USB_VCP_EN
    usb_cdc_if_bus_resume();
#endif
}
void HAL_PCD_ConnectCallback(PCD_HandleTypeDef *hpcd)
{
    (void)USBD_LL_DevConnected(hpcd->pData);
}
void HAL_PCD_DisconnectCallback(PCD_HandleTypeDef *hpcd)
{
    usb_device_disconnected();
    (void)USBD_LL_DevDisconnected(hpcd->pData);
}
#endif /* APP_USB_EN */
