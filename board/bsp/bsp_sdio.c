/**
 * @file    bsp_sdio.c
 * @brief   BSP 层 SDIO 实现 —— SD 卡总线与卡对象
 *
 * 通道配置表 s_ch[] 是本文件核心：把逻辑通道号绑定到具体 SDIO 外设与六路信号
 * 引脚，上层通过逻辑通道号访问。
 *
 * 时钟模型：SDIOCLK 来自 PLL48CK 域，与 AHB 主频无关，SDIO_CK = SDIOCLK/(div+2)；
 *   卡识别与线宽切换保持低速，完成后应用通道目标时钟并同步 HAL 句柄分频。
 *
 * 数据搬运：任务块接口使用 DMA；独占访问时另提供无 OS 等待的轮询接口。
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

#define BSP_SDIO_READ_BATCH 8u /**< 对齐读每次 DMA 最多 4KiB，限制单次占用时长 */

/* ================================================================
 *  通道配置表（逻辑通道 → SDIO 外设 / 六路信号引脚 / 板级线宽）
 *  本表定义硬件绑定、目标线宽与传输时钟；外设时钟由 helper 按平台映射处理。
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
    uint32_t            bus_wide; /**< 通道目标线宽，不随降级改变 */
    uint32_t            run_clock_hz; /**< 传输阶段目标时钟（Hz） */
    /* ISR 只保存本次独占访问的首个故障，释放通道时由任务输出。 */
    volatile struct {
        uint32_t lba;
        uint32_t sd_error;
        int rc;
        uint8_t write;
        uint8_t hal_status;
    } poll_error;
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
        .bus_wide = SDIO_BUS_WIDE_4B,                /* 四根数据线全部引出 */
        .run_clock_hz = BOARD_SD_0_SDIO_CLK_RUN_HZ,
    },
};

#define SDIO_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* SDIOCLK 分频计算的兜底值（Hz），正常路径由 RCC 的 PLL 参数推导。
   PLL 未启用或参数无效时使用该值以避免除零，不代表实际时钟有效。 */
#define BSP_SDIO_SDIOCLK_FALLBACK_HZ   48000000u

/* HAL 轮询逐字搬运并采样时基；6MHz 四线约 3MB/s，84MHz 下每字仍有约 112 周期余量。
   实际取值还会被运行档位钳制，不会超过通道配置的时钟。 */
#define BSP_SDIO_POLL_MAX_CLOCK_HZ    10000000u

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

/* 初始化通道：卡识别 → 配置线宽 → 应用传输时钟 */
int bsp_sdio_init(uint8_t idx)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;

    sdio_ch_t *ch = &s_ch[idx];
    uint32_t sdioclk = bsp_sdio_sdioclk_hz();
    uint32_t div;
    int rc;

    if (ch->run_clock_hz == 0u ||
        (ch->bus_wide != SDIO_BUS_WIDE_1B && ch->bus_wide != SDIO_BUS_WIDE_4B))
        return ERR_PARAM;
    if ((uint64_t)ch->run_clock_hz * 257u < sdioclk) return ERR_RANGE;
    div = bsp_sdio_calc_div(sdioclk, ch->run_clock_hz);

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
    ch->hsd.Init = (SD_InitTypeDef){
        .ClockEdge = SDIO_CLOCK_EDGE_RISING,
        .ClockBypass = SDIO_CLOCK_BYPASS_DISABLE,
        .ClockPowerSave = SDIO_CLOCK_POWER_SAVE_DISABLE,
        .BusWide = SDIO_BUS_WIDE_1B,
        /* F401 ES0299：硬件流控可能产生时钟毛刺，保持关闭。 */
        .HardwareFlowControl = SDIO_HARDWARE_FLOW_CONTROL_DISABLE,
        .ClockDiv = SDIO_INIT_CLK_DIV,
    };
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

    if (ch->bus_wide == SDIO_BUS_WIDE_4B) {
        if (HAL_SD_ConfigWideBusOperation(&ch->hsd, SDIO_BUS_WIDE_4B) == HAL_OK) {
            ch->hsd.Init.BusWide = SDIO_BUS_WIDE_4B;
        } else {
            rc = bsp_sdio_map_error(&ch->hsd);
            LOG_W("[sdio%u] wide-bus switch failed (%d), retry 1-bit", idx, rc);
            /* 切宽错误可能发生在卡已切换后，须确认卡与控制器都回到 1-bit。 */
            ch->hsd.ErrorCode = HAL_SD_ERROR_NONE;
            if (HAL_SD_ConfigWideBusOperation(&ch->hsd, SDIO_BUS_WIDE_1B) != HAL_OK) {
                rc = bsp_sdio_map_error(&ch->hsd);
                goto failed;
            }
        }
    }

    /* 线宽配置完成后再提速；句柄与寄存器保持一致，避免后续 HAL 重配恢复旧分频。 */
    ch->sdio->CLKCR = (ch->sdio->CLKCR & ~(uint32_t)SDIO_CLKCR_CLKDIV) | div;
    ch->hsd.Init.ClockDiv = div;

    LOG_I("[sdio%u] init ok, %lu blocks x %luB (%s), rca=0x%04lx, clock=%lu Hz",
          idx,
          (unsigned long)ch->hsd.SdCard.LogBlockNbr,
          (unsigned long)ch->hsd.SdCard.LogBlockSize,
          (ch->hsd.SdCard.CardType == CARD_SDHC_SDXC) ? "SDHC/SDXC" : "SDSC",
          (unsigned long)ch->hsd.SdCard.RelCardAdd,
          (unsigned long)(sdioclk / (div + 2u)));
    os_svc_mutex_unlock(ch->io_mutex);
    return ERR_OK;

failed:
    HAL_NVIC_DisableIRQ(ch->dma_irqn);
    HAL_NVIC_DisableIRQ(SDIO_IRQn);
    if (ch->hdma.Instance) HAL_DMA_DeInit(&ch->hdma);
    if (ch->hsd.State != HAL_SD_STATE_RESET) HAL_SD_DeInit(&ch->hsd);
    memset(&ch->hsd.SdCard, 0, sizeof(ch->hsd.SdCard));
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
    if (ch->poll_error.rc != ERR_OK) {
        LOG_E("[sdio%u] poll %s lba=%lu rc=%d hal=%u sd=%08lx",
              idx, ch->poll_error.write ? "write" : "read",
              (unsigned long)ch->poll_error.lba, ch->poll_error.rc,
              ch->poll_error.hal_status, (unsigned long)ch->poll_error.sd_error);
        ch->poll_error.rc = ERR_OK;
    }
    HAL_NVIC_DisableIRQ(ch->dma_irqn);
    HAL_NVIC_DisableIRQ(SDIO_IRQn);
    if (ch->hsd.State != HAL_SD_STATE_RESET) HAL_SD_DeInit(&ch->hsd);
    if (ch->hdma.Instance) HAL_DMA_DeInit(&ch->hdma);
    HAL_NVIC_ClearPendingIRQ(ch->dma_irqn);
    HAL_NVIC_ClearPendingIRQ(SDIO_IRQn);
    __HAL_RCC_SDIO_CLK_DISABLE();
    memset(&ch->hsd.SdCard, 0, sizeof(ch->hsd.SdCard));
    if (ch->io_mutex) os_svc_mutex_unlock(ch->io_mutex);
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

    while (block_cnt) {
        uint32_t blocks = 1u;
        data = ((uintptr_t)buf & 3u) ? (uint8_t *)ch->bounce : buf;
        /* 对齐读合并连续扇区；写入与非对齐中转保持单扇区事务。 */
        if (!write && data == buf)
            blocks = block_cnt < BSP_SDIO_READ_BATCH ? block_cnt : BSP_SDIO_READ_BATCH;
        if (write && data != buf) memcpy(data, buf, 512u);
        os_svc_semaphore_take(ch->done, 0u);
        ch->result = ERR_BUSY;
        start = HAL_GetTick();
        status = write ? HAL_SD_WriteBlocks_DMA(&ch->hsd, data, lba, 1u) :
                         HAL_SD_ReadBlocks_DMA(&ch->hsd, data, lba, blocks);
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
        block_cnt -= blocks;
        lba += blocks;
        buf += blocks * 512u;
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

/* 调用者独占通道，不拿任务锁、不等待中断，也不在 ISR 输出普通日志。 */
static int bsp_sdio_transfer_polling(uint8_t idx, uint8_t *buf, uint32_t lba,
                                      uint32_t block_cnt, uint32_t timeout_ms, uint8_t write)
{
    sdio_ch_t *ch;
    HAL_StatusTypeDef status;
    uint32_t start;
    uint32_t saved_clock;
    uint32_t div;
    int rc;

    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL || !buf) return ERR_PARAM;
    if (!block_cnt) return ERR_OK;
    ch = &s_ch[idx];
    if (!ch->hsd.SdCard.LogBlockNbr) return ERR_NOT_READY;
    if (ch->hsd.State != HAL_SD_STATE_READY) return ERR_BUSY;
    if (lba >= ch->hsd.SdCard.LogBlockNbr ||
        block_cnt > ch->hsd.SdCard.LogBlockNbr - lba ||
        block_cnt > UINT32_MAX / 512u) return ERR_RANGE;

    /* 仅在空闲时临时降速；原配置更慢时不提速，HAL Init 保留正常档位。 */
    saved_clock = ch->sdio->CLKCR;
    div = bsp_sdio_calc_div(bsp_sdio_sdioclk_hz(), BSP_SDIO_POLL_MAX_CLOCK_HZ);
    if (!(saved_clock & SDIO_CLKCR_BYPASS) && div < (saved_clock & SDIO_CLKCR_CLKDIV))
        div = saved_clock & SDIO_CLKCR_CLKDIV;
    MODIFY_REG(ch->sdio->CLKCR, SDIO_CLKCR_CLKDIV | SDIO_CLKCR_BYPASS, div);

    start = HAL_GetTick();
    status = write ? HAL_SD_WriteBlocks(&ch->hsd, buf, lba, block_cnt, timeout_ms) :
                     HAL_SD_ReadBlocks(&ch->hsd, buf, lba, block_cnt, timeout_ms);
    if (status != HAL_OK) {
        rc = status == HAL_TIMEOUT ? ERR_TIMEOUT : bsp_sdio_map_error(&ch->hsd);
        goto failed;
    }
    while (!bsp_sdio_card_ready(idx)) {
        if (HAL_GetTick() - start >= timeout_ms) {
            rc = ERR_TIMEOUT;
            goto failed;
        }
    }
    rc = ERR_OK;
    goto done;

failed:
    /* Abort 可能改写 ErrorCode；先保留原始错误，避免主机重试覆盖首因。 */
    if (ch->poll_error.rc == ERR_OK) {
        ch->poll_error.lba = lba;
        ch->poll_error.sd_error = ch->hsd.ErrorCode;
        ch->poll_error.write = write;
        ch->poll_error.hal_status = (uint8_t)status;
        ch->poll_error.rc = rc;
    }
    if (status != HAL_BUSY) (void)HAL_SD_Abort(&ch->hsd);
done:
    /* 成功或 Abort 完成后才恢复分频，后续 DMA 继续使用原时钟。 */
    MODIFY_REG(ch->sdio->CLKCR, SDIO_CLKCR_CLKDIV | SDIO_CLKCR_BYPASS,
               saved_clock & (SDIO_CLKCR_CLKDIV | SDIO_CLKCR_BYPASS));
    return rc;
}

int bsp_sdio_read_blocks_polling(uint8_t idx, uint8_t *buf, uint32_t lba,
                                 uint32_t block_cnt, uint32_t timeout_ms)
{
    return bsp_sdio_transfer_polling(idx, buf, lba, block_cnt, timeout_ms, 0u);
}

int bsp_sdio_write_blocks_polling(uint8_t idx, const uint8_t *buf, uint32_t lba,
                                  uint32_t block_cnt, uint32_t timeout_ms)
{
    return bsp_sdio_transfer_polling(idx, (uint8_t *)buf, lba, block_cnt, timeout_ms, 1u);
}
