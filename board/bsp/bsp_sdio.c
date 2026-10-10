/**
 * @file    bsp_sdio.c
 * @brief   BSP 层 SDIO 实现 —— SD 卡总线与卡对象
 *
 * 通道配置表 s_ch[] 是本文件核心：把逻辑通道号绑定到具体 SDIO 外设与六路信号
 * 引脚，上层只感知逻辑通道号。当前仅登记通道 0，新增通道只需追加表项。
 *
 * 时钟模型：SDIOCLK 来自 PLL48CK 域，与 AHB 主频无关，SDIO_CK = SDIOCLK/(2*div+2)；
 *   分频须同时写回 HAL 句柄的 Init.ClockDiv —— HAL_SD_InitCard() 会把外设重配为识别
 *   速率，HAL_SD_ConfigWideBusOperation() 又按句柄内的分频重配外设，两处都以本层写入
 *   的值为准，否则切换线宽会把总线时钟退回识别速率。
 *
 * 数据搬运：HAL 轮询循环靠 CPU 及时搬空 RX FIFO（仅 128 字节），传输窗口内关中断，
 *   防止 ISR 抢占导致 FIFO 溢出。
 */

#include "bsp_sdio.h"

#define LOG_TAG "bsp_sdio"
#include "log_svc.h"

#include "board_config.h"
#include "bsp_delay.h"
#include "common.h"
#include "error_code.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → SDIO 外设 / 六路信号引脚 / 板级线宽）
 *  硬件绑定集中在本表，改配置只改本表；外设时钟属死的硬件事实，由 helper 穷举。
 * ================================================================ */

typedef struct {
    SDIO_TypeDef       *sdio;     /**< SDIO 外设                            */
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
#define BSP_SDIO_SDIOCLK_FALLBACK_HZ   24000000u

/* 读 RCC 推导 SDIOCLK：SDIOCLK = (HSE / PLLM) × PLLN / PLLQ ÷ 2 */
static uint32_t bsp_sdio_sdioclk_hz(void)
{
    uint32_t pllcfgr = RCC->PLLCFGR;
    uint32_t pllm    = pllcfgr & RCC_PLLCFGR_PLLM;
    uint32_t plln    = (pllcfgr & RCC_PLLCFGR_PLLN) >> RCC_PLLCFGR_PLLN_Pos;
    uint32_t pllq    = (pllcfgr & RCC_PLLCFGR_PLLQ) >> RCC_PLLCFGR_PLLQ_Pos;

    if ((RCC->CR & RCC_CR_PLLON) == 0u)         return BSP_SDIO_SDIOCLK_FALLBACK_HZ;
    if (pllm == 0u || plln == 0u || pllq == 0u) return BSP_SDIO_SDIOCLK_FALLBACK_HZ;

    return (uint32_t)(((uint64_t)BOARD_HSE_HZ * plln) / ((uint64_t)pllm * pllq * 2u));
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

    div = (sdioclk_hz + 2u * freq_hz - 1u) / (2u * freq_hz) - 1u;
    if (div > 255u) div = 255u;                       /* CLKDIV 为 8 位 */
    return div;
}

/* HAL 错误位翻译为项目错误码；多个错误位并存时按致命程度取其一 */
static int bsp_sdio_map_error(const SD_HandleTypeDef *hsd)
{
    uint32_t e = hsd->ErrorCode;

    if (e & (HAL_SD_ERROR_CMD_RSP_TIMEOUT | HAL_SD_ERROR_DATA_TIMEOUT))   return ERR_TIMEOUT;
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

/* 引脚与时钟由 bsp_sdio_init 自行完成，且数据传输走轮询、不注册中断，此处无需动作 */
void HAL_SD_MspInit(SD_HandleTypeDef *hsd)
{
    UNUSED(hsd);
}

void HAL_SD_MspDeInit(SD_HandleTypeDef *hsd)
{
    UNUSED(hsd);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道：外设与引脚时钟 → 引脚复用 → 卡识别 */
int bsp_sdio_init(uint8_t idx)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;

    sdio_ch_t *ch = &s_ch[idx];

    bsp_sdio_gpio_clock_enable(ch->d0_port);
    bsp_sdio_gpio_clock_enable(ch->d1_port);
    bsp_sdio_gpio_clock_enable(ch->d2_port);
    bsp_sdio_gpio_clock_enable(ch->d3_port);
    bsp_sdio_gpio_clock_enable(ch->ck_port);
    bsp_sdio_gpio_clock_enable(ch->cmd_port);
    __HAL_RCC_SDIO_CLK_ENABLE();

    /* HAL_SD_Init 仅在句柄为复位态时才做 MSP 与上电，重复初始化须先收尾 */
    if (ch->hsd.State != HAL_SD_STATE_RESET) {
        (void)HAL_SD_DeInit(&ch->hsd);
    }

    bsp_sdio_gpio_config(ch);

    /* 复位 → 上电 → 卡识别（CMD0~CMD16 与 CSD 解析均在 HAL 内部完成） */
    ch->hsd.Instance = ch->sdio;
    if (HAL_SD_Init(&ch->hsd) != HAL_OK) {
        return ERR_NOT_READY;      /* 无卡 / 卡无响应 / 电压不匹配 */
    }

    /* 块长须为文件系统支持的档位 */
    if (ch->hsd.SdCard.LogBlockSize != 512u) {
        LOG_E("[sdio%u] unsupported block size %lu", idx,
              (unsigned long)ch->hsd.SdCard.LogBlockSize);
        (void)HAL_SD_DeInit(&ch->hsd);
        return ERR_NOT_SUPPORT;
    }

    /* 卡识别走的是 HAL 内置的低速分频，这里按板级参数落一次识别速率 */
    (void)bsp_sdio_set_clock(idx, BOARD_SD_0_SDIO_CLK_INIT_HZ, NULL);

    LOG_I("[sdio%u] init ok, %lu blocks x %luB (%s), rca=0x%04lx",
          idx,
          (unsigned long)ch->hsd.SdCard.LogBlockNbr,
          (unsigned long)ch->hsd.SdCard.LogBlockSize,
          (ch->hsd.SdCard.CardType == CARD_SDHC_SDXC) ? "SDHC/SDXC" : "SDSC",
          (unsigned long)ch->hsd.SdCard.RelCardAdd);
    return ERR_OK;
}

/* 去初始化：关 SDIO 电源与总线时钟（引脚交由 GPIO 复位态） */
int bsp_sdio_deinit(uint8_t idx)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;

    if (s_ch[idx].hsd.State != HAL_SD_STATE_RESET) {
        (void)HAL_SD_DeInit(&s_ch[idx].hsd);
    }

    __HAL_RCC_SDIO_CLK_DISABLE();
    return ERR_OK;
}

/* 设置总线时钟：只改分频位，不动线宽 / 旁路 / 掉电等位 */
int bsp_sdio_set_clock(uint8_t idx, uint32_t freq_hz, uint32_t *actual_hz)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL) return ERR_PARAM;
    if (freq_hz == 0u) return ERR_PARAM;

    uint32_t sdioclk = bsp_sdio_sdioclk_hz();
    uint32_t div     = bsp_sdio_calc_div(sdioclk, freq_hz);

    s_ch[idx].sdio->CLKCR = (s_ch[idx].sdio->CLKCR & ~(uint32_t)SDIO_CLKCR_CLKDIV) | div;

    /* 同步句柄：HAL 后续重配外设时按此值恢复分频 */
    s_ch[idx].hsd.Init.ClockDiv = (uint8_t)div;

    if (actual_hz) {
        *actual_hz = sdioclk / (2u * div + 2u);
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

/* 读数据块：搬运期间关中断，防止 ISR 抢占导致 RX FIFO 溢出 */
int bsp_sdio_read_blocks(uint8_t idx, uint8_t *buf, uint32_t lba,
                         uint32_t block_cnt, uint32_t timeout_ms)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL || buf == NULL) return ERR_PARAM;
    if (block_cnt == 0u) return ERR_OK;
    if (!bsp_sdio_card_ready(idx)) return ERR_BUSY;
    if (lba + block_cnt > s_ch[idx].hsd.SdCard.LogBlockNbr) return ERR_RANGE;

    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    HAL_StatusTypeDef status =
        HAL_SD_ReadBlocks(&s_ch[idx].hsd, buf, lba, block_cnt, timeout_ms);

    __set_PRIMASK(primask);         /* 恢复调用前的中断状态，不无条件开中断 */

    if (status != HAL_OK) {
        return bsp_sdio_map_error(&s_ch[idx].hsd);
    }
    return ERR_OK;
}

/* 写数据块：返回时卡已完成编程；同样关中断防止 TX FIFO 被 ISR 拖到欠载 */
int bsp_sdio_write_blocks(uint8_t idx, const uint8_t *buf, uint32_t lba,
                          uint32_t block_cnt, uint32_t timeout_ms)
{
    if (idx >= SDIO_CH_MAX || s_ch[idx].sdio == NULL || buf == NULL) return ERR_PARAM;
    if (block_cnt == 0u) return ERR_OK;
    if (!bsp_sdio_card_ready(idx)) return ERR_BUSY;
    if (lba + block_cnt > s_ch[idx].hsd.SdCard.LogBlockNbr) return ERR_RANGE;

    uint32_t primask = __get_PRIMASK();
    __disable_irq();

    HAL_StatusTypeDef status = HAL_SD_WriteBlocks(&s_ch[idx].hsd, (uint8_t *)buf,
                                                  lba, block_cnt, timeout_ms);

    __set_PRIMASK(primask);

    if (status != HAL_OK) {
        return bsp_sdio_map_error(&s_ch[idx].hsd);
    }
    return ERR_OK;
}
