/**
 * @file    bsp_i2s.c
 * @brief   BSP 层 I2S 实现（STM32F401RE / HAL）—— 多通道 DMA 播放
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 I2S 外设 / 引脚 / DMA 流。
 * 上层只感知逻辑通道号（如 BOARD_I2S_0_IDX），不感知硬件细节。
 *
 * 时钟模型：PLLI2S 输出（I2SxCLK）经 I2SPR 线性分频得到音频帧率，
 *   启用 MCLK 输出，时钟关系见采样率分频表。
 *   支持的采样率由预计算分频表定义，不支持表外采样率。
 *
 * 当前 HAL 的 F401 分支不配置 PLLI2S 的 N/R 参数，本实现直接设置对应寄存器。
 */

#include "bsp_i2s.h"

#include <string.h>

#define LOG_TAG "bsp_i2s"
#include "log_svc.h"

#include "board_config.h"
#include "bsp_clock.h"
#include "bsp_system.h"
#include "common.h"
#include "error_code.h"
#include "os_svc.h"

#include "stm32f4xx_hal.h"

/* DMA 半块回调优先于 USB（6），且须允许调用 FreeRTOS ISR API。 */
#define BSP_I2S_DMA_IRQ_PRIORITY  5u
#define BSP_I2S_DMA_HALF_WORDS    256u
#define BSP_I2S_DMA_WORDS         (2u * BSP_I2S_DMA_HALF_WORDS)
#define BSP_I2S_DMA_HALF_BYTES    (BSP_I2S_DMA_HALF_WORDS * sizeof(uint16_t))
#define BSP_I2S_DMA_REFILL_GUARD  32u  /**< 离 DMA 切回目标半区过近时跳过本次填充 */
#define BSP_I2S_DMA_START_MS      5u

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 I2S / 引脚 / DMA 流）
 *  本表定义硬件绑定与通道级配置，初始化时应用配置。
 *  GPIO 复用与 DMA stream/channel/IRQ 在表中明确绑定；
 *  表含运行时状态（HAL 句柄 / DMA 句柄 / 信号量），存放于 RAM。
 * ================================================================ */

typedef struct {
    SPI_TypeDef          *spi;      /**< I2S 外设（I2S 复用 SPI）        */
    I2S_HandleTypeDef     hdl;      /**< I2S HAL 句柄（状态随表常驻）     */
    DMA_HandleTypeDef     hdma;     /**< TX DMA HAL 句柄                 */
    DMA_Stream_TypeDef   *dma;      /**< TX DMA 流                       */
    uint32_t              dma_ch;   /**< DMA 请求通道号                  */
    IRQn_Type             dma_irqn; /**< DMA 流中断号                    */
    GPIO_TypeDef         *mck_port; /**< MCLK 端口                       */
    uint16_t              mck_pin;  /**< MCLK 引脚                       */
    uint8_t               mck_af;   /**< MCLK 复用功能号                 */
    GPIO_TypeDef         *ws_port;  /**< LRCK/WS 端口                    */
    uint16_t              ws_pin;   /**< LRCK/WS 引脚                    */
    uint8_t               ws_af;    /**< LRCK/WS 复用功能号              */
    GPIO_TypeDef         *ck_port;  /**< SCLK/CK 端口                    */
    uint16_t              ck_pin;   /**< SCLK/CK 引脚                    */
    uint8_t               ck_af;    /**< SCLK/CK 复用功能号              */
    GPIO_TypeDef         *sd_port;  /**< SDIN/SD 端口                    */
    uint16_t              sd_pin;   /**< SDIN/SD 引脚                    */
    uint8_t               sd_af;    /**< SDIN/SD 复用功能号              */
    /* ── 运行时状态（信号量与 ISR 共享，声明 volatile） ── */
    os_semaphore_handle_t volatile dma_done;    /**< DMA 传输完成信号量   */
    uint16_t              *dma_pcm;             /**< 循环 DMA 的两个固定半区 */
    const uint8_t * volatile queue_pcm[2];      /**< 等待复制进 DMA 的 PCM */
    volatile uint32_t     queue_len[2];         /**< 各块尚未复制的字节数 */
    volatile uint8_t      queue_count;
    volatile uint8_t      queue_head;
    volatile int          queue_error;
    volatile uint32_t     queue_empty_ms;
    volatile uint32_t     queue_gaps;
    volatile uint32_t     queue_max_gap_ms;
    volatile uint32_t     queue_completed;
    /* ── 时钟状态：采样率/位宽未变时复用，避免重启 PLL ── */
    uint32_t              run_rate;             /**< 当前音频率（Hz）     */
    uint8_t               run_bits;             /**< 当前位宽             */
    volatile uint8_t      running;              /**< 循环 DMA 正在供数 */
    volatile uint8_t      pcm_halves;           /**< 含待播 PCM 的 DMA 半区位图 */
    uint8_t               holding_mclk;         /**< 静音空闲时 PC7 保持高电平 */
} i2s_ch_t;

static i2s_ch_t s_ch[] = {
    [BOARD_I2S_0_IDX] = {
        .spi = SPI3,
        .dma = DMA1_Stream5, .dma_ch = DMA_CHANNEL_0, .dma_irqn = DMA1_Stream5_IRQn,
        .mck_port = GPIOC, .mck_pin = GPIO_PIN_7,  .mck_af = GPIO_AF6_SPI3,  /* I2S3_MCK */
        .ws_port  = GPIOA, .ws_pin  = GPIO_PIN_15, .ws_af  = GPIO_AF6_SPI3,  /* I2S3_WS  */
        .ck_port  = GPIOB, .ck_pin  = GPIO_PIN_3,  .ck_af  = GPIO_AF6_SPI3,  /* I2S3_CK  */
        .sd_port  = GPIOB, .sd_pin  = GPIO_PIN_5,  .sd_af  = GPIO_AF6_SPI3,  /* I2S3_SD  */
    },
};

#define I2S_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  预计算分频表
 *
 *  时钟链路：HSE ─÷PLLM→ VCO_in ─×PLLI2SN→ VCO_out ─÷PLLI2SR→ I2SxCLK
 *            Fs = I2SxCLK / (256 × (2×I2SDIV + ODD))   （16bit 立体声，MCLK=256×Fs）
 *
 *  换晶振 / 换 PLLM 时只需重算本表，无需改代码逻辑。
 * ================================================================ */

typedef struct {
    uint32_t target_rate;  /**< 目标采样率（Hz），查表键     */
    uint16_t plli2sn;      /**< PLLI2SN 倍频系数（50~432）   */
    uint8_t  plli2sr;      /**< PLLI2SR 分频系数（2~7）      */
    uint8_t  i2sdiv;       /**< I2SDIV 线性分频系数（2~255） */
    uint8_t  odd;          /**< ODD 奇数分频因子（0/1）      */
} i2s_clk_cfg_t;

static const i2s_clk_cfg_t s_clk[] = {
    /* 目标采样率 | PLLI2SN | PLLI2SR | I2SDIV | ODD */
    {     8000u,    256u,      5u,      12u,   1u },   /* 精确 8000 Hz  */
    {    11025u,    429u,      4u,      19u,   0u },   /* 误差 <0.02%   */
    {    16000u,    213u,      2u,      13u,   0u },   /* 误差 <0.02%   */
    {    22050u,    429u,      4u,       9u,   1u },   /* 误差 <0.02%   */
    {    32000u,    213u,      2u,       6u,   1u },   /* 误差 <0.02%   */
    {    44100u,    271u,      2u,       6u,   0u },   /* 误差 0.018%   */
    {    48000u,    258u,      3u,       3u,   1u },   /* 误差 0.019%   */
    {    88200u,    316u,      2u,       3u,   1u },   /* 误差 0.034%   */
    {    96000u,    344u,      2u,       3u,   1u },   /* 误差 <0.02%   */
    {   176400u,    361u,      2u,       2u,   0u },   /* 误差 <0.02%   */
    {   192000u,    393u,      2u,       2u,   0u },   /* 误差 <0.02%   */
};

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 GPIO 端口时钟：F4 存在的 GPIO 口（A/B/C/H）均在 AHB1 */
static void bsp_i2s_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/* 使能 I2S 外设时钟：I2S 复用 SPI，I2S2→SPI2(APB1) / I2S3→SPI3(APB1) */
static void bsp_i2s_periph_clock_enable(SPI_TypeDef *spi)
{
    if      (spi == SPI2) __HAL_RCC_SPI2_CLK_ENABLE();
    else if (spi == SPI3) __HAL_RCC_SPI3_CLK_ENABLE();
}

/* 换钟、长时间空闲及整机休眠时关闭 PLLI2S。 */
static int bsp_i2s_pll_disable(void)
{
    uint32_t start_ms;

    RCC->CR &= ~RCC_CR_PLLI2SON;
    start_ms = bsp_system_get_tick_ms();
    while (RCC->CR & RCC_CR_PLLI2SRDY) {
        if ((int32_t)(bsp_system_get_tick_ms() - start_ms) >= 10) return ERR_TIMEOUT;
    }
    return ERR_OK;
}

/* 配 PLLI2S 并等待锁定；失败返回错误码 */
static int bsp_i2s_pll_config(uint16_t plli2sn, uint8_t plli2sr)
{
    uint32_t start_ms;

    if (plli2sn < 50u || plli2sn > 432u) return ERR_RANGE;
    if (plli2sr < 2u  || plli2sr > 7u)   return ERR_RANGE;

    /* 改分频系数前必须关闭 PLLI2S */
    int ret = bsp_i2s_pll_disable();
    if (ret != ERR_OK) return ret;

    /* F401 的 PLLI2SCFGR 无 PLLI2SM（VCO 输入与主 PLL 共用 HSE/PLLM） */
    RCC->PLLI2SCFGR = ((uint32_t)plli2sn << RCC_PLLI2SCFGR_PLLI2SN_Pos) |
                      ((uint32_t)plli2sr << RCC_PLLI2SCFGR_PLLI2SR_Pos);

    RCC->CR |= RCC_CR_PLLI2SON;
    start_ms = bsp_system_get_tick_ms();
    while ((RCC->CR & RCC_CR_PLLI2SRDY) == 0u) {
        if ((int32_t)(bsp_system_get_tick_ms() - start_ms) >= 10) return ERR_TIMEOUT;
    }
    return ERR_OK;
}

/* 把目标 PCM 位宽映射为 I2S 数据格式枚举 */
static uint32_t bsp_i2s_data_format(uint8_t bits)
{
    if (bits <= 16u) return I2S_DATAFORMAT_16B;
    if (bits <= 24u) return I2S_DATAFORMAT_24B;
    return I2S_DATAFORMAT_32B;
}

/* 按句柄反查逻辑通道号；未登记返回 I2S_CH_MAX */
static uint8_t bsp_i2s_index_of(I2S_HandleTypeDef *hdl)
{
    for (uint8_t i = 0; i < I2S_CH_MAX; i++) {
        if (hdl == &s_ch[i].hdl) return i;
    }
    return (uint8_t)I2S_CH_MAX;
}

/* DMA1 在此板只供 I2S3 使用。关钟前必须已同步停流。 */
static void bsp_i2s_gate_clocks(i2s_ch_t *ch)
{
    if (ch->spi != SPI3 || ch->hdma.State != HAL_DMA_STATE_READY) return;
    os_svc_enter_critical();
    if (!((DMA1_Stream0->CR | DMA1_Stream1->CR | DMA1_Stream2->CR | DMA1_Stream3->CR |
           DMA1_Stream4->CR | DMA1_Stream5->CR | DMA1_Stream6->CR | DMA1_Stream7->CR) & DMA_SxCR_EN)) {
        HAL_NVIC_DisableIRQ(ch->dma_irqn);
        HAL_NVIC_ClearPendingIRQ(ch->dma_irqn);
        __DSB();
        __HAL_RCC_SPI3_CLK_DISABLE();
        __HAL_RCC_DMA1_CLK_DISABLE();
    }
    os_svc_exit_critical();
}

/* 先禁止回调读队列；硬件只引用常驻 DMA 缓冲。 */
static void bsp_i2s_queue_reset(i2s_ch_t *ch)
{
    os_svc_enter_critical();
    ch->running = 0u;
    ch->queue_count = 0u;
    ch->queue_head = 0u;
    ch->queue_pcm[0] = NULL;
    ch->queue_pcm[1] = NULL;
    ch->queue_error = ERR_OK;
    ch->queue_empty_ms = 0u;
    ch->queue_gaps = 0u;
    ch->queue_max_gap_ms = 0u;
    ch->queue_completed = 0u;
    ch->pcm_halves = 0u;
    os_svc_exit_critical();
    if (ch->dma_done)
        (void)os_svc_semaphore_take(ch->dma_done, OS_NO_WAIT);
}

static int bsp_i2s_stop_transfer(i2s_ch_t *ch)
{
    bsp_i2s_queue_reset(ch);
    if (!ch->hdl.Instance) return ERR_OK;
    /* 保持态恢复和从保持态直接进入 STOP，都要先恢复寄存器访问。 */
    os_svc_enter_critical();
    __HAL_RCC_DMA1_CLK_ENABLE();
    bsp_i2s_periph_clock_enable(ch->spi);
    HAL_NVIC_EnableIRQ(ch->dma_irqn);
    os_svc_exit_critical();
    if (ch->hdma.State == HAL_DMA_STATE_BUSY) (void)HAL_I2S_DMAStop(&ch->hdl);
    CLEAR_BIT(ch->spi->CR2, SPI_CR2_TXDMAEN);
    __HAL_I2S_DISABLE(&ch->hdl);
    if (ch->dma->CR & DMA_SxCR_EN) return ERR_IO;
    if (ch->hdma.State != HAL_DMA_STATE_READY && HAL_DMA_Init(&ch->hdma) != HAL_OK)
        return ERR_IO;
    return ERR_OK;
}

/* 先停外部 BCLK，再固定 WS/SD；恢复时最后接回 BCLK。 */
static void bsp_i2s_data_pins(const i2s_ch_t *ch, uint8_t hold)
{
    GPIO_InitTypeDef gpio = {
        .Mode = hold ? GPIO_MODE_OUTPUT_PP : GPIO_MODE_AF_PP,
        .Pull = GPIO_NOPULL, .Speed = GPIO_SPEED_FREQ_LOW,
    };
    if (hold) {
        HAL_GPIO_WritePin(ch->ck_port, ch->ck_pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(ch->ws_port, ch->ws_pin, GPIO_PIN_RESET);
        HAL_GPIO_WritePin(ch->sd_port, ch->sd_pin, GPIO_PIN_RESET);
        gpio.Pin = ch->ck_pin;
        HAL_GPIO_Init(ch->ck_port, &gpio);
    }
    gpio.Pin = ch->ws_pin;
    gpio.Alternate = ch->ws_af;
    HAL_GPIO_Init(ch->ws_port, &gpio);
    gpio.Pin = ch->sd_pin;
    gpio.Alternate = ch->sd_af;
    HAL_GPIO_Init(ch->sd_port, &gpio);
    if (!hold) {
        gpio.Pin = ch->ck_pin;
        gpio.Alternate = ch->ck_af;
        HAL_GPIO_Init(ch->ck_port, &gpio);
    }
}

/* 静音并排空后，先停数据线，再让 PC7 从复用输出切到推挽高电平。 */
static int bsp_i2s_hold_pins(const i2s_ch_t *ch)
{
    if (ch->mck_port != GPIOC || ch->mck_pin != GPIO_PIN_7) return ERR_NOT_SUPPORT;
    /* 切换 MODER 前预写 ODR，避免 GPIO 接管时先输出低电平。 */
    bsp_i2s_data_pins(ch, 1u);
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_7, GPIO_PIN_SET);
    MODIFY_REG(GPIOC->MODER, GPIO_MODER_MODER7, GPIO_MODER_MODER7_0);
    return ERR_OK;
}

static void bsp_i2s_restore_pins(const i2s_ch_t *ch)
{
    /* AFR 一直保留 I2S3_MCK。先交还 MCLK，再交还 BCLK。 */
    MODIFY_REG(GPIOC->MODER, GPIO_MODER_MODER7, GPIO_MODER_MODER7_1);
    bsp_i2s_data_pins(ch, 0u);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道：JTAG 释放（按需）+ 时钟 + DMA + NVIC + 信号量（硬件无条件重配） */
int bsp_i2s_init(uint8_t idx)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;

    i2s_ch_t *ch = &s_ch[idx];

    /* ── 时钟：GPIO 端口 + DMA 控制器 + SPI/I2S 外设 ── */
    bsp_i2s_gpio_clock_enable(ch->mck_port);
    bsp_i2s_gpio_clock_enable(ch->ws_port);
    bsp_i2s_gpio_clock_enable(ch->ck_port);
    bsp_i2s_gpio_clock_enable(ch->sd_port);
    __HAL_RCC_DMA1_CLK_ENABLE();
    bsp_i2s_periph_clock_enable(ch->spi);

    /* ── DMA：内存→外设、半字对齐，循环发送两个半区 ── */
    ch->hdma.Instance                 = ch->dma;
    ch->hdma.Init.Channel             = ch->dma_ch;
    ch->hdma.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    ch->hdma.Init.PeriphInc           = DMA_PINC_DISABLE;
    ch->hdma.Init.MemInc              = DMA_MINC_ENABLE;
    ch->hdma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    ch->hdma.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    ch->hdma.Init.Mode                = DMA_CIRCULAR;
    ch->hdma.Init.Priority            = DMA_PRIORITY_HIGH;
    ch->hdma.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&ch->hdma) != HAL_OK) {
        LOG_E("[i2s%u] DMA init failed", idx);
        return ERR_IO;
    }

    /* I2S 句柄与 DMA 句柄双向绑定（HAL 在 Transmit_DMA 内部据此找到 DMA） */
    __HAL_LINKDMA(&ch->hdl, hdmatx, ch->hdma);

    HAL_NVIC_SetPriority(ch->dma_irqn, BSP_I2S_DMA_IRQ_PRIORITY, 0u);
    HAL_NVIC_EnableIRQ(ch->dma_irqn);

    /* ── 运行期资源：DMA 完成信号量（已创建则复用，避免重复初始化时泄漏内核对象） ── */
    if (!ch->dma_done) {
        ch->dma_done = os_svc_semaphore_create(1, 0);
        if (!ch->dma_done) {
            LOG_E("[i2s%u] semaphore create failed", idx);
            return ERR_NO_MEM;
        }
    }
    if (!ch->dma_pcm) {
        ch->dma_pcm = os_svc_malloc(BSP_I2S_DMA_WORDS * sizeof(*ch->dma_pcm));
        if (!ch->dma_pcm) return ERR_NO_MEM;
    }

    /* 未启动播放前 I2S 外设保持关闭，避免无数据时输出杂波 */
    ch->hdl.Instance = ch->spi;
    __HAL_I2S_DISABLE(&ch->hdl);
    ch->running = 0u;

    /* PC7 在 96 kHz 时输出约 24.6 MHz。低速 GPIO 不满足 MCLK 要求。
     * 引脚只在初始化时配置，避免重配 PLL 时提前把 PC7 从 GPIO 切回 I2S。 */
    GPIO_InitTypeDef mck = {
        .Pin = ch->mck_pin, .Alternate = ch->mck_af, .Mode = GPIO_MODE_AF_PP,
        .Pull = GPIO_NOPULL, .Speed = GPIO_SPEED_FREQ_HIGH,
    };
    HAL_GPIO_Init(ch->mck_port, &mck);
    bsp_i2s_data_pins(ch, 0u);

    LOG_I("[i2s%u] init ok", idx);
    return ERR_OK;
}

uint8_t bsp_i2s_play_is_running_at(uint8_t idx, uint32_t freq_hz, uint8_t bits)
{
    if (idx >= I2S_CH_MAX) return 0u;
    const i2s_ch_t *ch = &s_ch[idx];
    return ch->running && ch->queue_error == ERR_OK &&
           ch->run_rate == freq_hz && ch->run_bits == bits;
}

static const i2s_clk_cfg_t *bsp_i2s_find_clock(uint32_t freq_hz)
{
    for (uint8_t i = 0; i < ARRAY_SIZE(s_clk); i++) {
        if (s_clk[i].target_rate == freq_hz) return &s_clk[i];
    }
    return NULL;
}

static int bsp_i2s_start_transfer(i2s_ch_t *ch, const i2s_clk_cfg_t *cfg, uint8_t bits)
{
    bsp_clock_set_idle(0u);
    /* 停流后再改时钟（I2S 使能中写 I2SPR 无效） */
    int ret = bsp_i2s_stop_transfer(ch);
    if (ret != ERR_OK) return ret;

    /* ── PLLI2S：I2SxCLK = VCO_in × PLLI2SN / PLLI2SR ── */
    ret = bsp_i2s_pll_config(cfg->plli2sn, cfg->plli2sr);
    if (ret != ERR_OK) return ret;

    /* ── I2S 外设基础配置（HAL 负责 CR1/CR2/I2SCFGR 通用位） ── */
    ch->hdl.Instance            = ch->spi;
    ch->hdl.Init.Mode           = I2S_MODE_MASTER_TX;
    ch->hdl.Init.Standard       = I2S_STANDARD_PHILIPS;
    ch->hdl.Init.DataFormat     = bsp_i2s_data_format(bits);
    ch->hdl.Init.MCLKOutput     = I2S_MCLKOUTPUT_ENABLE;
    ch->hdl.Init.AudioFreq      = I2S_AUDIOFREQ_44K;   /* 占位，随后由分频表覆盖 */
    ch->hdl.Init.CPOL           = I2S_CPOL_LOW;
    ch->hdl.Init.ClockSource    = I2S_CLOCK_PLL;
    ch->hdl.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_DISABLE;
    if (HAL_I2S_Init(&ch->hdl) != HAL_OK) return ERR_IO;

    /* 按采样率表写入 I2SDIV/ODD，并启用 MCLK 输出。 */
    ch->spi->I2SPR = (uint32_t)cfg->i2sdiv |
                     ((uint32_t)cfg->odd << SPI_I2SPR_ODD_Pos) |
                     SPI_I2SPR_MCKOE;

    /* 先送零帧。HT/TC 在流启动时启用，整个循环 DMA 生命周期内保持启用。 */
    memset(ch->dma_pcm, 0, BSP_I2S_DMA_WORDS * sizeof(*ch->dma_pcm));
    const uint16_t samples = bits > 16u ? BSP_I2S_DMA_WORDS / 2u : BSP_I2S_DMA_WORDS;
    os_svc_enter_critical();
    if (HAL_I2S_Transmit_DMA(&ch->hdl, ch->dma_pcm, samples) != HAL_OK) {
        os_svc_exit_critical();
        return ERR_IO;
    }
    ch->run_rate = cfg->target_rate;
    ch->run_bits = bits;
    ch->running  = 1u;
    os_svc_exit_critical();
    /* DMA 计数开始下降后，调用方才可以同步 DAC。 */
    const uint32_t start = os_svc_get_tick_ms();
    while (__HAL_DMA_GET_COUNTER(&ch->hdma) == BSP_I2S_DMA_WORDS && ch->queue_error == ERR_OK) {
        if (os_svc_get_tick_ms() - start >= BSP_I2S_DMA_START_MS) {
            (void)bsp_i2s_stop_transfer(ch);
            return ERR_TIMEOUT;
        }
    }
    if (ch->queue_error != ERR_OK) {
        (void)bsp_i2s_stop_transfer(ch);
        return ERR_IO;
    }
    return ERR_OK;
}

static void bsp_i2s_release_hold(i2s_ch_t *ch)
{
    if (!ch->holding_mclk) return;
    bsp_i2s_restore_pins(ch);
    ch->holding_mclk = 0u;
}

/* 保持引脚电平，暂停 DMA 和 PLLI2S，等待下一次 begin 或 end。 */
int bsp_i2s_play_hold_mclk(uint8_t idx)
{
    if (idx != BOARD_I2S_0_IDX) return ERR_NOT_SUPPORT;
    i2s_ch_t *ch = &s_ch[idx];
    if (ch->holding_mclk) return ERR_OK;
    if (!ch->running || ch->queue_error != ERR_OK) return ERR_NOT_READY;
    if (ch->queue_count || ch->pcm_halves) return ERR_BUSY;

    int ret = bsp_i2s_hold_pins(ch);
    if (ret != ERR_OK) return ret;
    ch->holding_mclk = 1u;
    ret = bsp_i2s_stop_transfer(ch);
    if (ret == ERR_OK) ret = bsp_i2s_pll_disable();
    if (ret != ERR_OK) bsp_i2s_release_hold(ch);
    else bsp_i2s_gate_clocks(ch);
    return ret;
}

/* 同配置直接复用，避免无谓地停启 MCLK。 */
int bsp_i2s_play_begin(uint8_t idx, uint32_t freq_hz, uint8_t bits)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    i2s_ch_t *ch = &s_ch[idx];
    if (!ch->dma_done || !ch->dma_pcm) return ERR_PARAM;
    if (bsp_i2s_play_is_running_at(idx, freq_hz, bits)) return ERR_OK;

    const i2s_clk_cfg_t *cfg = bsp_i2s_find_clock(freq_hz);
    if (!cfg) return ERR_NOT_SUPPORT;
    int ret = bsp_i2s_start_transfer(ch, cfg, bits);
    /* 正常路径在零帧 DMA 启动后交还 PC7，失败时也恢复引脚复用。 */
    bsp_i2s_release_hold(ch);
    return ret;
}

/* 仅用于已静音、已排空的 I2S3。先确认目标频率可用，再接管引脚。 */
int bsp_i2s_play_reclock(uint8_t idx, uint32_t freq_hz)
{
    if (idx != BOARD_I2S_0_IDX) return ERR_NOT_SUPPORT;
    i2s_ch_t *ch = &s_ch[idx];
    if (!ch->running || ch->queue_error != ERR_OK) return ERR_NOT_READY;
    if (ch->run_rate == freq_hz) return ERR_OK;
    if (ch->queue_count || ch->pcm_halves) return ERR_BUSY;

    const i2s_clk_cfg_t *cfg = bsp_i2s_find_clock(freq_hz);
    if (!cfg) return ERR_NOT_SUPPORT;
    int ret = bsp_i2s_hold_pins(ch);
    if (ret != ERR_OK) return ret;

    /* PLL 超时或 DMA 启动失败时也要还原引脚复用。 */
    ret = bsp_i2s_start_transfer(ch, cfg, ch->run_bits);
    bsp_i2s_restore_pins(ch);
    return ret;
}

/* 状态在短临界区读取，阻塞期间允许 DMA ISR 推进 FIFO。 */
static int bsp_i2s_queue_wait(i2s_ch_t *ch, uint8_t limit, uint8_t drain, uint32_t timeout_ms)
{
    uint32_t start = os_svc_get_tick_ms();
    for (;;) {
        uint32_t elapsed;
        int rc;
        uint8_t ready;
        os_svc_enter_critical();
        rc = ch->queue_error;
        ready = ch->queue_count <= limit && (!drain || !ch->pcm_halves);
        os_svc_exit_critical();
        if (rc != ERR_OK) return rc;
        if (ready) return ERR_OK;
        elapsed = os_svc_get_tick_ms() - start;
        if (elapsed >= timeout_ms) return ERR_TIMEOUT;
        rc = os_svc_semaphore_take(ch->dma_done, timeout_ms - elapsed);
        if (rc != ERR_OK) return rc;
    }
}

/* 缓冲数量决定可保留的 PCM 数量，单缓冲调用方必须等队列排空。 */
int bsp_i2s_play_wait_writable(uint8_t idx, uint8_t buffer_count, uint32_t timeout_ms)
{
    if (idx >= I2S_CH_MAX || !s_ch[idx].dma_done ||
        buffer_count < 1u || buffer_count > ARRAY_SIZE(s_ch[idx].queue_pcm)) return ERR_PARAM;
    return bsp_i2s_queue_wait(&s_ch[idx], buffer_count - 1u, 0u, timeout_ms);
}

/* 交给已启用的半传输或完成回调，保持 DMA 和 I2S 连续运行。 */
int bsp_i2s_play_write(uint8_t idx, const uint8_t *pcm, uint32_t len)
{
    i2s_ch_t *ch;
    uint8_t slot;
    int rc = ERR_OK;
    if (idx >= I2S_CH_MAX || !s_ch[idx].dma_done || !pcm ||
        ((uintptr_t)pcm & 1u) || !len || (len & 3u) || len / 2u > UINT16_MAX)
        return ERR_PARAM;
    ch = &s_ch[idx];
    os_svc_enter_critical();
    if (ch->queue_error != ERR_OK) rc = ch->queue_error;
    else if (!ch->running) rc = ERR_NOT_READY;
    else if (ch->queue_count == ARRAY_SIZE(ch->queue_pcm)) rc = ERR_BUSY;
    else {
        slot = (ch->queue_head + ch->queue_count) & 1u;
        ch->queue_pcm[slot] = pcm;
        ch->queue_len[slot] = len;
        ch->queue_count++;
        if (ch->queue_count == 1u && !ch->pcm_halves && ch->queue_completed) {
            uint32_t gap = os_svc_get_tick_ms() - ch->queue_empty_ms;
            ch->queue_gaps++;
            if (gap > ch->queue_max_gap_ms) ch->queue_max_gap_ms = gap;
        }
    }
    os_svc_exit_critical();
    return rc;
}

/* 排空后下一次提交不计为队列断流。 */
int bsp_i2s_play_wait(uint8_t idx, uint32_t timeout_ms)
{
    i2s_ch_t *ch;

    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    ch = &s_ch[idx];
    int rc = bsp_i2s_queue_wait(ch, 0u, 1u, timeout_ms);
    if (rc != ERR_OK) return rc;
    /* player_perf 可继续读取本段累计的断流次数和最长间隔。 */
    os_svc_enter_critical();
    ch->queue_completed = 0u;
    ch->queue_empty_ms = 0u;
    os_svc_exit_critical();
    return ERR_OK;
}

/* 停止播放：停 DMA → 关 I2S 外设 */
int bsp_i2s_play_end(uint8_t idx)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;

    int rc = bsp_i2s_stop_transfer(&s_ch[idx]);
    bsp_i2s_release_hold(&s_ch[idx]);
    int pll_rc = bsp_i2s_pll_disable();
    if (rc == ERR_OK && pll_rc == ERR_OK) bsp_i2s_gate_clocks(&s_ch[idx]);
    return rc == ERR_OK ? pll_rc : rc;
}

/* 临界区内读取并清零与 DMA 回调共享的统计。 */
int bsp_i2s_play_gaps(uint8_t idx, uint32_t *count, uint32_t *max_ms, uint8_t reset)
{
    if (idx >= I2S_CH_MAX || !count || !max_ms || !s_ch[idx].dma_done) return ERR_PARAM;
    os_svc_enter_critical();
    *count = s_ch[idx].queue_gaps;
    *max_ms = s_ch[idx].queue_max_gap_ms;
    if (reset) {
        s_ch[idx].queue_gaps = 0u;
        s_ch[idx].queue_max_gap_ms = 0u;
        /* 正在等待下一块时，只统计清零之后的队列空闲时间。 */
        if (!s_ch[idx].queue_count && !s_ch[idx].pcm_halves)
            s_ch[idx].queue_empty_ms = os_svc_get_tick_ms();
    }
    os_svc_exit_critical();
    return ERR_OK;
}

/* ================================================================
 *  中断处理（中断入口按项目惯例定义在 bsp 模块内）
 * ================================================================ */

/* DMA 正在播放另一个半区。可拼接相邻解码块，缺少的数据补零。 */
static void bsp_i2s_refill(I2S_HandleTypeDef *hi2s, uint8_t half)
{
    const uint8_t idx = bsp_i2s_index_of(hi2s);
    if (idx >= I2S_CH_MAX) return;

    i2s_ch_t *ch = &s_ch[idx];
    if (!ch->running || ch->queue_error != ERR_OK || (!ch->queue_count && !ch->pcm_halves)) return;

    const uint32_t remaining = __HAL_DMA_GET_COUNTER(&ch->hdma);
    /* 若中断延后，禁止改写 DMA 已经在读或即将读的半区。 */
    if ((half == 0u && (remaining > BSP_I2S_DMA_HALF_WORDS || remaining < BSP_I2S_DMA_REFILL_GUARD)) ||
        (half == 1u && remaining < BSP_I2S_DMA_HALF_WORDS + BSP_I2S_DMA_REFILL_GUARD)) return;

    uint8_t *out = (uint8_t *)(ch->dma_pcm + half * BSP_I2S_DMA_HALF_WORDS);
    const uint8_t mask = (uint8_t)(1u << half);
    const uint8_t had_pcm = ch->pcm_halves & mask;
    const uint8_t queued = ch->queue_count;
    uint32_t copied = 0u;
    ch->pcm_halves &= (uint8_t)~mask;

    while (copied < BSP_I2S_DMA_HALF_BYTES && ch->queue_count) {
        uint8_t head = ch->queue_head;
        uint32_t size = BSP_I2S_DMA_HALF_BYTES - copied;
        if (size > ch->queue_len[head]) size = ch->queue_len[head];
        memcpy(out + copied, ch->queue_pcm[head], size);
        copied += size;
        ch->queue_len[head] -= size;
        if (ch->queue_len[head]) {
            ch->queue_pcm[head] += size;
        } else {
            ch->queue_pcm[head] = NULL;
            ch->queue_head ^= 1u;
            ch->queue_count--;
            ch->queue_completed++;
        }
    }
    if (copied) ch->pcm_halves |= mask;
    if ((copied || had_pcm) && copied < BSP_I2S_DMA_HALF_BYTES)
        memset(out + copied, 0, BSP_I2S_DMA_HALF_BYTES - copied);

    if (!ch->queue_count && !ch->pcm_halves) {
        ch->queue_empty_ms = os_svc_get_tick_ms();
        (void)os_svc_semaphore_give_isr(ch->dma_done);
    } else if (ch->queue_count != queued) {
        (void)os_svc_semaphore_give_isr(ch->dma_done);
    }
}

void HAL_I2S_TxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
    bsp_i2s_refill(hi2s, 0u);
}

void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *hi2s)
{
    bsp_i2s_refill(hi2s, 1u);
}

void HAL_I2S_ErrorCallback(I2S_HandleTypeDef *hi2s)
{
    uint8_t idx = bsp_i2s_index_of(hi2s);
    if (idx < I2S_CH_MAX && s_ch[idx].running) {
        s_ch[idx].queue_error = ERR_IO;
        (void)os_svc_semaphore_give_isr(s_ch[idx].dma_done);
    }
}

void DMA1_Stream5_IRQHandler(void)
{
    /* 按表反查 DMA 流所属通道，避免在中断里硬编码句柄 */
    for (uint8_t i = 0; i < I2S_CH_MAX; i++) {
        if (s_ch[i].dma == DMA1_Stream5) {
            HAL_DMA_IRQHandler(&s_ch[i].hdma);
            break;
        }
    }
}
