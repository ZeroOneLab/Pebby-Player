/**
 * @file    bsp_sdio.c
 * @brief   BSP 层 SDIO 实现 —— SD 卡总线与卡对象
 *
 * 通道配置表 s_ch[] 是本文件核心：把逻辑通道号绑定到具体 SDIO 外设与六路信号
 * 引脚，上层只感知逻辑通道号。当前仅登记通道 0，新增通道只需追加表项。
 *
 * 时钟模型：SDIOCLK 来自 PLL48CK 域，与 AHB 主频无关，SDIO_CK = SDIOCLK/(div+2)；
 *   分频须同时写回 HAL 句柄的 Init.ClockDiv —— HAL_SD_InitCard() 会把外设重配为识别
 *   速率，HAL_SD_ConfigWideBusOperation() 又按句柄内的分频重配外设，两处都以本层写入
 *   的值为准，否则切换线宽会把总线时钟退回识别速率。
 *
 * 数据搬运：DMA 负责 FIFO 与内存之间的数据传输，任务通过信号量等待完成。
 */

#include "bsp_sdio.h"

#define LOG_TAG "bsp_sdio"
#include "log_svc.h"

#include "board_config.h"
#include "bsp_delay.h"
#include "common.h"
#include "error_code.h"
#include "os_svc.h"

#include <string.h>

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → SDIO 外设 / 六路信号引脚 / 板级线宽）
 *  硬件绑定集中在本表，改配置只改本表；外设时钟属死的硬件事实，由 helper 穷举。
 * ================================================================ */

typedef struct {
    SDIO_TypeDef       *sdio;     /**< SDIO 外设                            */
    DMA_HandleTypeDef   hdma;     /**< SDIO 共用收发 DMA 流 */
    DMA_Stream_TypeDef *dma;
    IRQn_Type           dma_irqn;
    os_mutex_handle_t   io_mutex;
    os_semaphore_handle_t done;
    volatile int       result;
    uint32_t           bounce[128]; /**< 非字对齐数据的单扇区中转 */
    SD_HandleTypeDef    hsd;      /**< HAL 句柄（卡信息 / 状态随表常驻）      */
    GPIO_TypeDef       *d0_port;  /**< DAT0 端口                            */
    uint16_t            d0_pin;   /**< DAT0 引脚                            */
    GPIO_TypeDef       *d1_port;  /**< DAT1 端口                            */
    uint16_t            d1_pin;   /**< DAT1 引脚                            */
    GPIO_TypeDef       *d2_port;  /**< DAT2 端口                            */
    uint16_t            d2_pin;   /**< DAT2 引脚                            */
    GPIO_TypeDef       *d3_port;  /**< DAT3 端口                            */
    uint16_t            d3_pin;   /**< DAT3 引脚                            */
    GPIO_TypeDef       *ck_port;  /**< CLK 端口                             */
    uint16_t            ck_pin;   /**< CLK 引脚                             */
    GPIO_TypeDef       *cmd_port; /**< CMD 端口                             */
    uint16_t            cmd_pin;  /**< CMD 引脚                             */
    uint8_t             bus_wide; /**< 板级支持的线宽                       */
} sdio_ch_t;

static sdio_ch_t s_ch[] = {
    [BOARD_SD_0_SDIO_CH] = {
        .sdio     = SDIO,
        .dma      = DMA2_Stream3, .dma_irqn = DMA2_Stream3_IRQn,
        .d0_port  = GPIOC, .d0_pin  = GPIO_PIN_8,   /* SDIO_D0  */
        .d1_port  = GPIOC, .d1_pin  = GPIO_PIN_9,   /* SDIO_D1  */
        .d2_port  = GPIOC, .d2_pin  = GPIO_PIN_10,  /* SDIO_D2  */
        .d3_port  = GPIOC, .d3_pin  = GPIO_PIN_11,  /* SDIO_D3  */
        .ck_port  = GPIOC, .ck_pin  = GPIO_PIN_12,  /* SDIO_CK  */
        .cmd_port = GPIOD, .cmd_pin = GPIO_PIN_2,   /* SDIO_CMD */
        .bus_wide = BSP_SDIO_BUS_4B,                /* 四根数据线全部引出 */
    },
};

#define SDIO_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* SDIOCLK 兜底值（Hz）：仅用于 PLL 参数非法时的降级，**不属于可调参数**。
   正常路径由 RCC 的 PLL 参数推导（改晶振 / 改 PLL 只改 bsp_clock.c 的配置表）；
   取该值仅为避免除零，此时算出的分频远低于规范上限，属安全降级。 */
#define BSP_SDIO_SDIOCLK_FALLBACK_HZ   48000000u

/* 读 RCC 推导 SDIOCLK：SDIOCLK = (HSE / PLLM) × PLLN / PLLQ */
static uint32_t bsp_sdio_sdioclk_hz(void)
{
    uint32_t pllcfgr = RCC->PLLCFGR;
    uint32_t pllm    = pllcfgr & RCC_PLLCFGR_PLLM;
    uint32_t plln    = (pllcfgr & RCC_PLLCFGR_PLLN) >> RCC_PLLCFGR_PLLN_Pos;
    uint32_t pllq    = (pllcfgr & RCC_PLLCFGR_PLLQ) >> RCC_PLLCFGR_PLLQ_Pos;

    if ((RCC->CR & RCC_CR_PLLON) == 0u)         return BSP_SDIO_SDIOCLK_FALLBACK_HZ;
    if (pllm == 0u || plln == 0u || pllq == 0u) return BSP_SDIO_SDIOCLK_FALLBACK_HZ;

    return (uint32_t)(((uint64_t)BOARD_HSE_HZ * plln) / ((uint64_t)pllm * pllq));
}

/* 使能 GPIO 端口时钟：本芯片可用的端口（A/B/C/D/H）均在 AHB1 */
static void bsp_sdio_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOD) __HAL_RCC_GPIOD_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/* 六路信号统一配为 AF12 复用推挽 */
static void bsp_sdio_gpio_config(const sdio_ch_t *ch)
{
    GPIO_InitTypeDef gpio = {
        .Mode      = GPIO_MODE_AF_PP,
        .Pull      = GPIO_NOPULL,
        .Speed     = GPIO_SPEED_FREQ_VERY_HIGH,
        .Alternate = GPIO_AF12_SDIO,
    };

    gpio.Pin = ch->d0_pin;  HAL_GPIO_Init(ch->d0_port,  &gpio);
    gpio.Pin = ch->d1_pin;  HAL_GPIO_Init(ch->d1_port,  &gpio);
    gpio.Pin = ch->d2_pin;  HAL_GPIO_Init(ch->d2_port,  &gpio);
    gpio.Pin = ch->d3_pin;  HAL_GPIO_Init(ch->d3_port,  &gpio);
    gpio.Pin = ch->ck_pin;  HAL_GPIO_Init(ch->ck_port,  &gpio);
    gpio.Pin = ch->cmd_pin; HAL_GPIO_Init(ch->cmd_port, &gpio);
}

/* 由目标频率反推分频：向上取整保证不超频 */
static uint32_t bsp_sdio_calc_div(uint32_t sdioclk_hz, uint32_t freq_hz)
{
    uint32_t div;

    if (freq_hz >= sdioclk_hz / 2u) return 0u;        /* 已达最高档 */

    div = (sdioclk_hz + freq_hz - 1u) / freq_hz - 2u;
    if (div > 255u) div = 255u;                       /* CLKDIV 为 8 位 */
    return div;
}

/* HAL 错误位翻译为项目错误码；多个错误位并存时按致命程度取其一 */
static int bsp_sdio_map_error(const SD_HandleTypeDef *hsd)
{
    uint32_t e = hsd->ErrorCode;

    if (e & (HAL_SD_ERROR_CMD_RSP_TIMEOUT | HAL_SD_ERROR_DATA_TIMEOUT |
             HAL_SD_ERROR_TIMEOUT))                                                return ERR_TIMEOUT;
    if (e & (HAL_SD_ERROR_CMD_CRC_FAIL | HAL_SD_ERROR_DATA_CRC_FAIL))    return ERR_CRC;
    if (e & (HAL_SD_ERROR_RX_OVERRUN | HAL_SD_ERROR_TX_UNDERRUN))        return ERR_OVERFLOW;
    if (e & HAL_SD_ERROR_ADDR_MISALIGNED)                                return ERR_RANGE;
    if (e & HAL_SD_ERROR_PARAM)                                          return ERR_PARAM;
    return ERR_IO;
}

/* 卡是否处于 Transfer 态：HAL 状态机与卡侧状态都就绪才算可用 */
static int bsp_sdio_card_ready(uint8_t idx)
{
    if (s_ch[idx].hsd.State != HAL_SD_STATE_READY) return 0;
    if (s_ch[idx].hsd.SdCard.LogBlockNbr == 0u)    return 0;
    return (HAL_SD_GetCardState(&s_ch[idx].hsd) == HAL_SD_CARD_TRANSFER) ? 1 : 0;
}

/* ================================================================
 *  HAL 回调（中断入口按项目惯例定义在 bsp 模块内）
 * ================================================================ */

/* 引脚、时钟与 DMA 由 bsp_sdio_init 配置。 */
void HAL_SD_MspInit(SD_HandleTypeDef *hsd)
{
    UNUSED(hsd);
}

void HAL_SD_MspDeInit(SD_HandleTypeDef *hsd)
{
    UNUSED(hsd);
}

/* 收发共用一条 DMA 流，由 io_mutex 保证同一时间只有一次传输。 */
void HAL_SD_RxCpltCallback(SD_HandleTypeDef *hsd)
{
    for (uint32_t i = 0u; i < SDIO_CH_MAX; i++) {
        if (&s_ch[i].hsd != hsd) continue;
        s_ch[i].result = hsd->ErrorCode ? bsp_sdio_map_error(hsd) : ERR_OK;
        os_svc_semaphore_give_isr(s_ch[i].done);
        break;
    }
}

void HAL_SD_TxCpltCallback(SD_HandleTypeDef *hsd)
{
    HAL_SD_RxCpltCallback(hsd);
}

void HAL_SD_ErrorCallback(SD_HandleTypeDef *hsd)
{
    for (uint32_t i = 0u; i < SDIO_CH_MAX; i++) {
        if (&s_ch[i].hsd != hsd) continue;
        s_ch[i].result = bsp_sdio_map_error(hsd);
        os_svc_semaphore_give_isr(s_ch[i].done);
        break;
    }
}

void SDIO_IRQHandler(void)
{
    for (uint32_t i = 0u; i < SDIO_CH_MAX; i++) {
        if (s_ch[i].sdio == SDIO) HAL_SD_IRQHandler(&s_ch[i].hsd);
    }
}

void DMA2_Stream3_IRQHandler(void)
{
    for (uint32_t i = 0u; i < SDIO_CH_MAX; i++) {
        if (s_ch[i].dma == DMA2_Stream3) HAL_DMA_IRQHandler(&s_ch[i].hdma);
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道：外设与引脚时钟 → 引脚复用 → 卡识别 */
int bsp_sdio_init(uint8_t idx)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;

    sdio_ch_t *ch = &s_ch[idx];
    int rc;

    if (!ch->io_mutex) ch->io_mutex = os_svc_mutex_create();
    if (!ch->done) ch->done = os_svc_semaphore_create(1u, 0u);
    if (!ch->io_mutex || !ch->done) return ERR_NO_MEM;
    os_svc_mutex_lock(ch->io_mutex, OS_WAIT_FOREVER);

    bsp_sdio_gpio_clock_enable(ch->d0_port);
    bsp_sdio_gpio_clock_enable(ch->d1_port);
    bsp_sdio_gpio_clock_enable(ch->d2_port);
    bsp_sdio_gpio_clock_enable(ch->d3_port);
    bsp_sdio_gpio_clock_enable(ch->ck_port);
    bsp_sdio_gpio_clock_enable(ch->cmd_port);
    __HAL_RCC_SDIO_CLK_ENABLE();
    __HAL_RCC_DMA2_CLK_ENABLE();

    ch->hdma.Instance = ch->dma;
    ch->hdma.Init.Channel = DMA_CHANNEL_4;
    ch->hdma.Init.Direction = DMA_PERIPH_TO_MEMORY;
    ch->hdma.Init.PeriphInc = DMA_PINC_DISABLE;
    ch->hdma.Init.MemInc = DMA_MINC_ENABLE;
    ch->hdma.Init.PeriphDataAlignment = DMA_PDATAALIGN_WORD;
    ch->hdma.Init.MemDataAlignment = DMA_MDATAALIGN_WORD;
    ch->hdma.Init.Mode = DMA_PFCTRL;
    ch->hdma.Init.Priority = DMA_PRIORITY_HIGH;
    ch->hdma.Init.FIFOMode = DMA_FIFOMODE_ENABLE;
    ch->hdma.Init.FIFOThreshold = DMA_FIFO_THRESHOLD_FULL;
    ch->hdma.Init.MemBurst = DMA_MBURST_INC4;
    ch->hdma.Init.PeriphBurst = DMA_PBURST_INC4;
    if (HAL_DMA_Init(&ch->hdma) != HAL_OK) { rc = ERR_IO; goto failed; }
    __HAL_LINKDMA(&ch->hsd, hdmarx, ch->hdma);
    __HAL_LINKDMA(&ch->hsd, hdmatx, ch->hdma);
    /* HAL 要求 DMA 中断优先于 SDIO，二者均使用可调用 OS 的优先级。 */
    HAL_NVIC_SetPriority(ch->dma_irqn, 9u, 0u);
    HAL_NVIC_EnableIRQ(ch->dma_irqn);
    HAL_NVIC_SetPriority(SDIO_IRQn, 10u, 0u);
    HAL_NVIC_EnableIRQ(SDIO_IRQn);

    /* HAL_SD_Init 仅在句柄为复位态时才做 MSP 与上电，重复初始化须先收尾 */
    if (ch->hsd.State != HAL_SD_STATE_RESET) {
        (void)HAL_SD_DeInit(&ch->hsd);
    }

    bsp_sdio_gpio_config(ch);

    /* 复位 → 上电 → 卡识别（CMD0~CMD16 与 CSD 解析均在 HAL 内部完成） */
    ch->hsd.Instance = ch->sdio;
    if (HAL_SD_Init(&ch->hsd) != HAL_OK) {
        rc = ERR_NOT_READY;
        goto failed;
    }

    /* 块长须为文件系统支持的档位 */
    if (ch->hsd.SdCard.LogBlockSize != 512u) {
        LOG_E("[sdio%u] unsupported block size %lu", idx,
              (unsigned long)ch->hsd.SdCard.LogBlockSize);
        rc = ERR_NOT_SUPPORT;
        goto failed;
    }

    /* 卡识别走的是 HAL 内置的低速分频，这里按板级参数落一次识别速率 */
    (void)bsp_sdio_set_clock(idx, BOARD_SD_0_SDIO_CLK_INIT_HZ, NULL);

    LOG_I("[sdio%u] init ok, %lu blocks x %luB (%s), rca=0x%04lx",
          idx,
          (unsigned long)ch->hsd.SdCard.LogBlockNbr,
          (unsigned long)ch->hsd.SdCard.LogBlockSize,
          (ch->hsd.SdCard.CardType == CARD_SDHC_SDXC) ? "SDHC/SDXC" : "SDSC",
          (unsigned long)ch->hsd.SdCard.RelCardAdd);
    os_svc_mutex_unlock(ch->io_mutex);
    return ERR_OK;

failed:
    HAL_NVIC_DisableIRQ(ch->dma_irqn);
    HAL_NVIC_DisableIRQ(SDIO_IRQn);
    if (ch->hdma.Instance) HAL_DMA_DeInit(&ch->hdma);
    if (ch->hsd.State != HAL_SD_STATE_RESET) HAL_SD_DeInit(&ch->hsd);
    os_svc_mutex_unlock(ch->io_mutex);
    return rc;
}

/* 去初始化：关 SDIO 电源与总线时钟（引脚交由 GPIO 复位态） */
int bsp_sdio_deinit(uint8_t idx)
{
    sdio_ch_t *ch;

    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    ch = &s_ch[idx];
    if (ch->io_mutex) os_svc_mutex_lock(ch->io_mutex, OS_WAIT_FOREVER);
    HAL_NVIC_DisableIRQ(ch->dma_irqn);
    HAL_NVIC_DisableIRQ(SDIO_IRQn);
    if (ch->hsd.State != HAL_SD_STATE_RESET) HAL_SD_DeInit(&ch->hsd);
    if (ch->hdma.Instance) HAL_DMA_DeInit(&ch->hdma);
    HAL_NVIC_ClearPendingIRQ(ch->dma_irqn);
    HAL_NVIC_ClearPendingIRQ(SDIO_IRQn);
    __HAL_RCC_SDIO_CLK_DISABLE();
    if (ch->io_mutex) os_svc_mutex_unlock(ch->io_mutex);
    return ERR_OK;
}

/* 设置总线时钟：只改分频位，不动线宽 / 旁路 / 掉电等位 */
int bsp_sdio_set_clock(uint8_t idx, uint32_t freq_hz, uint32_t *actual_hz)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    if (freq_hz == 0u) return ERR_PARAM;

    uint32_t sdioclk = bsp_sdio_sdioclk_hz();
    if ((uint64_t)freq_hz * 257u < sdioclk) return ERR_RANGE;
    uint32_t div     = bsp_sdio_calc_div(sdioclk, freq_hz);

    s_ch[idx].sdio->CLKCR = (s_ch[idx].sdio->CLKCR & ~(uint32_t)SDIO_CLKCR_CLKDIV) | div;

    /* 同步句柄：HAL 后续重配外设时按此值恢复分频 */
    s_ch[idx].hsd.Init.ClockDiv = (uint8_t)div;

    if (actual_hz) {
        *actual_hz = sdioclk / (div + 2u);
    }
    return ERR_OK;
}

/* 设置总线宽度：HAL 内部先通知卡侧再改控制器线宽 */
int bsp_sdio_set_bus_wide(uint8_t idx, uint8_t mode)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    if (mode > BSP_SDIO_BUS_4B) return ERR_PARAM;
    if (!bsp_sdio_card_ready(idx)) return ERR_PARAM;

    uint32_t wide = (mode == BSP_SDIO_BUS_4B) ? SDIO_BUS_WIDE_4B : SDIO_BUS_WIDE_1B;

    if (HAL_SD_ConfigWideBusOperation(&s_ch[idx].hsd, wide) != HAL_OK) {
        return bsp_sdio_map_error(&s_ch[idx].hsd);
    }

    s_ch[idx].bus_wide = mode;
    return ERR_OK;
}

/* 查询板级支持的总线宽度 */
int bsp_sdio_get_bus_wide(uint8_t idx, uint8_t *mode)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    if (mode == NULL) return ERR_PARAM;

    *mode = s_ch[idx].bus_wide;
    return ERR_OK;
}

/* 查询卡容量：块数 + 块大小 */
int bsp_sdio_get_info(uint8_t idx, uint32_t *block_count, uint32_t *block_size)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    if (block_count == NULL && block_size == NULL) return ERR_PARAM;
    if (s_ch[idx].hsd.SdCard.LogBlockNbr == 0u) return ERR_NOT_READY;

    if (block_count) *block_count = s_ch[idx].hsd.SdCard.LogBlockNbr;
    if (block_size)  *block_size  = s_ch[idx].hsd.SdCard.LogBlockSize;
    return ERR_OK;
}

/* 保留同步接口，DMA 工作期间任务阻塞，中断和其他任务可正常响应。 */
static int bsp_sdio_transfer(uint8_t idx, uint8_t *buf, uint32_t lba,
                              uint32_t block_cnt, uint32_t timeout_ms, uint8_t write)
{
    sdio_ch_t *ch;
    uint8_t *data;
    uint32_t start;
    HAL_StatusTypeDef status;
    int rc;

    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL || !buf) return ERR_PARAM;
    if (!block_cnt) return ERR_OK;
    ch = &s_ch[idx];
    if (!ch->io_mutex || !ch->done) return ERR_NOT_READY;
    rc = os_svc_mutex_lock(ch->io_mutex, timeout_ms);
    if (rc != ERR_OK) return rc;
    rc = ERR_BUSY;
    if (!bsp_sdio_card_ready(idx)) goto done;
    rc = ERR_RANGE;
    if (lba >= ch->hsd.SdCard.LogBlockNbr ||
        block_cnt > ch->hsd.SdCard.LogBlockNbr - lba) goto done;

    for (uint32_t block = 0u; block < block_cnt; block++, lba++, buf += 512u) {
        data = ((uintptr_t)buf & 3u) ? (uint8_t *)ch->bounce : buf;
        if (write && data != buf) memcpy(data, buf, 512u);
        os_svc_semaphore_take(ch->done, 0u);
        ch->result = ERR_BUSY;
        start = HAL_GetTick();
        status = write ? HAL_SD_WriteBlocks_DMA(&ch->hsd, data, lba, 1u) :
                         HAL_SD_ReadBlocks_DMA(&ch->hsd, data, lba, 1u);
        if (status != HAL_OK) {
            rc = status == HAL_BUSY ? ERR_BUSY : bsp_sdio_map_error(&ch->hsd);
            goto abort;
        }
        rc = os_svc_semaphore_take(ch->done, timeout_ms);
        if (rc != ERR_OK) goto abort;
        rc = ch->result;
        if (rc != ERR_OK) goto abort;
        while (!bsp_sdio_card_ready(idx)) {
            if (HAL_GetTick() - start >= timeout_ms) {
                rc = ERR_TIMEOUT;
                goto abort;
            }
            os_svc_task_delay(1u);
        }
        if (!write && data != buf) memcpy(buf, data, 512u);
    }
    rc = ERR_OK;
    goto done;

abort: {
    uint32_t sd_error = ch->hsd.ErrorCode;
    uint32_t dma_error = ch->hdma.ErrorCode;
    uint32_t sd_status = ch->sdio->STA;
    uint32_t remaining = ch->dma->NDTR;
    /* 启动失败和超时均停止 DMA，返回前不再访问调用方的缓冲区。 */
    __HAL_SD_DISABLE_IT(&ch->hsd, SDIO_IT_DATAEND | SDIO_IT_DCRCFAIL |
                        SDIO_IT_DTIMEOUT | SDIO_IT_TXUNDERR | SDIO_IT_RXOVERR);
    __HAL_SD_DMA_DISABLE(&ch->hsd);
    HAL_DMA_Abort(&ch->hdma);
    HAL_SD_Abort(&ch->hsd);
    HAL_NVIC_ClearPendingIRQ(ch->dma_irqn);
    HAL_NVIC_ClearPendingIRQ(SDIO_IRQn);
    LOG_E("[sdio%u] %s lba=%lu rc=%d sd=%08lx dma=%08lx sta=%08lx ndtr=%lu",
          idx, write ? "write" : "read", (unsigned long)lba, rc,
          (unsigned long)sd_error, (unsigned long)dma_error,
          (unsigned long)sd_status, (unsigned long)remaining);
}
done:
    os_svc_mutex_unlock(ch->io_mutex);
    return rc;
}

int bsp_sdio_read_blocks(uint8_t idx, uint8_t *buf, uint32_t lba,
                         uint32_t block_cnt, uint32_t timeout_ms)
{
    return bsp_sdio_transfer(idx, buf, lba, block_cnt, timeout_ms, 0u);
}

int bsp_sdio_write_blocks(uint8_t idx, const uint8_t *buf, uint32_t lba,
                          uint32_t block_cnt, uint32_t timeout_ms)
{
    return bsp_sdio_transfer(idx, (uint8_t *)buf, lba, block_cnt, timeout_ms, 1u);
}
