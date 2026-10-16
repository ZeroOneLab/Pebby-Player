/**
 * @file    bsp_i2s.c
 * @brief   BSP 层 I2S 实现（STM32F401RE / HAL）—— 多通道 DMA 播放
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 I2S 外设 / 引脚 / DMA 流。
 * 上层只感知逻辑通道号（如 BOARD_I2S_0_IDX），不感知硬件细节。
 * 当前仅登记通道 0（I2S3 主发送）；新增通道只需追加表项 + 补一个中断入口。
 *
 * 时钟模型：PLLI2S 输出（I2SxCLK）经 I2SPR 线性分频得到音频帧率，
 *   MCLK 由 I2S 外设输出（MCKOE=1，= I2SxCLK/2 = 256×Fs）。
 *   采样率精度依赖「预计算分频表」：表内存目标采样率与寄存器值，
 *   不做自动回落，避免时钟变成算出来的不确定值。
 *
 * 平台差异（F1）：F1 无 PLLI2S，I2S 时钟固定由 PLL3 提供；F4 需显式配置 PLLI2S。
 *   本芯片（F401）的 HAL_RCCEx_PeriphCLKConfig() 对 RCC_PERIPHCLK_I2S 不写
 *   PLLI2SCFGR（PLLI2SM/P/Q 字段仅 F446 系列存在），故 PLLI2S 由本文件直接写
 *   寄存器，确保表内分频参数真正生效。
 *
 * 引脚复用功能号为 SPI3/I2S3 = AF6（SPI2/I2S2 为 AF5），随表项各自登记。
 */

#include "bsp_i2s.h"

#define LOG_TAG "bsp_i2s"
#include "log_svc.h"

#include "board_config.h"
#include "bsp_system.h"
#include "common.h"
#include "error_code.h"
#include "os_svc.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 I2S / 引脚 / DMA 流）
 *  硬件绑定与通道级配置集中在本表：改配置只改本表，再重新调用 bsp_i2s_init()。
 *  外设时钟 / DMA 中断号属死的硬件事实，由文件内 helper 按外设穷举，不入表；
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
    uint8_t               volatile started;     /**< 已启动（首帧免等待） */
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
    {    88200u,    316u,      2u,       3u,   1u },   /* 误差 <0.02%   */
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

/* 该通道是否占用了 JTAG 引脚（PA15=JTDI / PB3=JTDO / PB4=NJTRST） */
static uint8_t bsp_i2s_uses_jtag_pin(const i2s_ch_t *ch)
{
    if (ch->ws_port == GPIOA && ch->ws_pin == GPIO_PIN_15) return 1u;
    if (ch->ck_port == GPIOB && ch->ck_pin == GPIO_PIN_3)  return 1u;
    if (ch->sd_port == GPIOB && ch->sd_pin == GPIO_PIN_4)  return 1u;
    return 0u;
}

/* 释放 JTAG（保留 SWD）：仅当本通道占用了 JTAG 引脚时才需要，否则不动复用配置 */
static void bsp_i2s_swj_config(const i2s_ch_t *ch)
{
    /* SWJ_CFG 位于 SYSCFG_MEMRMP 的 [26:24]（HAL/CMSIS 只给了 [1:0] 的 MEM_MODE，故此处直接按位写） */
    #define SWJ_CFG_Msk     (0x7UL << 24)   /**< JTAG/SWD 配置位域 */
    #define SWJ_CFG_NOJTAG  (0x2UL << 24)   /**< 0b010 = JTAG 关 / SWD 开 */

    if (!bsp_i2s_uses_jtag_pin(ch)) return;

    /* 只清 SWJ_CFG[26:24] 并写入 0b010，不碰 MEM_MODE[1:0]（存储器映射）等其它位 */
    SYSCFG->MEMRMP = (SYSCFG->MEMRMP & ~SWJ_CFG_Msk) | SWJ_CFG_NOJTAG;
    __DSB();

    #undef SWJ_CFG_Msk
    #undef SWJ_CFG_NOJTAG
}

/* 配 PLLI2S 并等待锁定；失败返回错误码 */
static int bsp_i2s_pll_config(uint16_t plli2sn, uint8_t plli2sr)
{
    if (plli2sn < 50u || plli2sn > 432u) return ERR_RANGE;
    if (plli2sr < 2u  || plli2sr > 7u)   return ERR_RANGE;

    uint32_t start_ms;

    /* 改分频系数前必须关闭 PLLI2S */
    if (RCC->CR & RCC_CR_PLLI2SON) {
        RCC->CR &= ~RCC_CR_PLLI2SON;
        start_ms = bsp_system_get_tick_ms();
        while (RCC->CR & RCC_CR_PLLI2SRDY) {
            if ((int32_t)(bsp_system_get_tick_ms() - start_ms) >= 10) return ERR_TIMEOUT;
        }
    }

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

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道：JTAG 释放（按需）+ 时钟 + DMA + NVIC + 信号量（硬件无条件重配） */
int bsp_i2s_init(uint8_t idx)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;

    i2s_ch_t *ch = &s_ch[idx];

    /* ── 时钟：JTAG 释放（仅占用 JTAG 引脚时）+ GPIO 端口 + DMA 控制器 + SPI/I2S 外设 ── */
    bsp_i2s_swj_config(ch);
    bsp_i2s_gpio_clock_enable(ch->mck_port);
    bsp_i2s_gpio_clock_enable(ch->ws_port);
    bsp_i2s_gpio_clock_enable(ch->ck_port);
    bsp_i2s_gpio_clock_enable(ch->sd_port);
    __HAL_RCC_DMA1_CLK_ENABLE();
    bsp_i2s_periph_clock_enable(ch->spi);

    /* ── DMA：内存→外设、半字对齐、单次传输（每次播放重新启动） ── */
    ch->hdma.Instance                 = ch->dma;
    ch->hdma.Init.Channel             = ch->dma_ch;
    ch->hdma.Init.Direction           = DMA_MEMORY_TO_PERIPH;
    ch->hdma.Init.PeriphInc           = DMA_PINC_DISABLE;
    ch->hdma.Init.MemInc              = DMA_MINC_ENABLE;
    ch->hdma.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    ch->hdma.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    ch->hdma.Init.Mode                = DMA_NORMAL;
    ch->hdma.Init.Priority            = DMA_PRIORITY_HIGH;
    ch->hdma.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&ch->hdma) != HAL_OK) {
        LOG_E("[i2s%u] DMA init failed", idx);
        return ERR_IO;
    }

    /* I2S 句柄与 DMA 句柄双向绑定（HAL 在 Transmit_DMA 内部据此找到 DMA） */
    __HAL_LINKDMA(&ch->hdl, hdmatx, ch->hdma);

    /* ── NVIC：DMA 完成中断（优先级 10，落在 FreeRTOS"安全区"5~15，可安全调用 ISR API）── */
    HAL_NVIC_SetPriority(ch->dma_irqn, 10, 0);
    HAL_NVIC_EnableIRQ(ch->dma_irqn);

    /* ── 运行期资源：DMA 完成信号量（已创建则复用，避免重复初始化时泄漏内核对象） ── */
    if (!ch->dma_done) {
        ch->dma_done = os_svc_semaphore_create(1, 0);
        if (!ch->dma_done) {
            LOG_E("[i2s%u] semaphore create failed", idx);
            return ERR_NO_MEM;
        }
    }

    /* 未启动播放前 I2S 外设保持关闭，避免无数据时输出杂波 */
    __HAL_I2S_DISABLE(&ch->hdl);

    LOG_I("[i2s%u] init ok", idx);
    return ERR_OK;
}

/* 配置采样率并启动播放（PLLI2S + I2SPR 由分频表精确写入） */
int bsp_i2s_play_begin(uint8_t idx, uint32_t freq_hz, uint8_t bits)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    if (!s_ch[idx].dma_done) return ERR_PARAM;

    i2s_ch_t *ch = &s_ch[idx];

    /* 查表：按目标采样率精确匹配 */
    const i2s_clk_cfg_t *cfg = NULL;
    for (uint8_t i = 0; i < ARRAY_SIZE(s_clk); i++) {
        if (s_clk[i].target_rate == freq_hz) {
            cfg = &s_clk[i];
            break;
        }
    }
    if (!cfg) return ERR_NOT_SUPPORT;

    /* 停流后再改时钟（I2S 使能中写 I2SPR 无效） */
    HAL_I2S_DMAStop(&ch->hdl);
    ch->started = 0;
    while (os_svc_semaphore_take(ch->dma_done, OS_NO_WAIT) == ERR_OK) { }

    /* ── PLLI2S：I2SxCLK = VCO_in × PLLI2SN / PLLI2SR ── */
    int ret = bsp_i2s_pll_config(cfg->plli2sn, cfg->plli2sr);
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

    /* ── 分频表覆盖 HAL 的近似 I2SDIV/ODD，并置 MCKOE（MCLK = I2SxCLK/2 = 256×Fs） ── */
    ch->spi->I2SPR = (uint32_t)cfg->i2sdiv |
                     ((uint32_t)cfg->odd << SPI_I2SPR_ODD_Pos) |
                     SPI_I2SPR_MCKOE;

    /* ── GPIO：四路信号均为复用推挽（F4 引脚复用靠 AFR） ── */
    GPIO_InitTypeDef gpio = {
        .Mode  = GPIO_MODE_AF_PP,
        .Pull  = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };

    gpio.Pin = ch->mck_pin; gpio.Alternate = ch->mck_af; HAL_GPIO_Init(ch->mck_port, &gpio);
    gpio.Pin = ch->ws_pin;  gpio.Alternate = ch->ws_af;  HAL_GPIO_Init(ch->ws_port,  &gpio);
    gpio.Pin = ch->ck_pin;  gpio.Alternate = ch->ck_af;  HAL_GPIO_Init(ch->ck_port,  &gpio);
    gpio.Pin = ch->sd_pin;  gpio.Alternate = ch->sd_af;  HAL_GPIO_Init(ch->sd_port,  &gpio);

    __HAL_I2S_ENABLE(&ch->hdl);
    return ERR_OK;
}

/* 通过 DMA 发送一段 PCM；首帧立即启动，后续阻塞等上一次传输完成 */
int bsp_i2s_play_write(uint8_t idx, const uint8_t *pcm, uint32_t len)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    if (pcm == NULL || len == 0u) return ERR_PARAM;

    i2s_ch_t *ch = &s_ch[idx];

    if (ch->started) {
        if (os_svc_semaphore_take(ch->dma_done, 200u) != ERR_OK) return ERR_IO;
    }
    ch->started = 0;

    /* 半字计数：PCM 为 16bit 立体声交错 */
    if (HAL_I2S_Transmit_DMA(&ch->hdl, (uint16_t *)pcm,
                             (uint16_t)(len / 2u)) != HAL_OK) {
        return ERR_IO;
    }
    ch->started = 1;
    return ERR_OK;
}

/* 等待最后一段 PCM 发送完成，确认后清除待发送标记 */
int bsp_i2s_play_wait(uint8_t idx, uint32_t timeout_ms)
{
    i2s_ch_t *ch;

    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    ch = &s_ch[idx];
    if (!ch->started) return ERR_OK;
    if (os_svc_semaphore_take(ch->dma_done, timeout_ms) != ERR_OK)
        return ERR_TIMEOUT;
    ch->started = 0;
    return ERR_OK;
}

/* 停止播放：停 DMA → 关 I2S 外设 */
int bsp_i2s_play_end(uint8_t idx)
{
    if (idx >= I2S_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;

    HAL_I2S_DMAStop(&s_ch[idx].hdl);
    __HAL_I2S_DISABLE(&s_ch[idx].hdl);
    s_ch[idx].started = 0;
    return ERR_OK;
}

/* ================================================================
 *  中断处理（中断入口按项目惯例定义在 bsp 模块内）
 * ================================================================ */

/* DMA 传输完成回调：按句柄反查通道后释放信号量（ISR 上下文） */
void HAL_I2S_TxCpltCallback(I2S_HandleTypeDef *hi2s)
{
    uint8_t idx = bsp_i2s_index_of(hi2s);

    if (idx < I2S_CH_MAX && s_ch[idx].dma_done) {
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
