/**
 * @file    bsp_spi.c
 * @brief   BSP 层 SPI 实现（STM32F401RE / HAL）—— 逻辑通道 SPI 外设
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 SPI 外设 / 引脚 / 复用号 / 频率 / 模式。
 * 上层只感知逻辑通道号（如 BOARD_LCD_0_SPI_IDX），不感知硬件细节。
 *
 * 时钟模型：目标频率 freq_hz 为通道级配置，实际波特率取「不超过目标频率的最高分频档」
 *   （SPI 分频只有 2/4/8/.../256 共 8 档，无法精确等于任意频率），
 *   结果写回表项 clock_hz，可由 bsp_spi_get_clock_hz() 回读。
 *   总线时钟经 bsp_spi_fclk 按外设取真实值：SPI1/SPI4 走 PCLK2，SPI2/SPI3 走 PCLK1。
 *
 * 单线只发送：表项 miso_port = NULL 时该通道按 SPI_DIRECTION_1LINE 配置，
 *   HAL 内部会在传输前切到发送方向（BIDIOE），不需要额外的方向切换代码；
 *   此时只允许 bsp_spi_send()，调用 bsp_spi_transfer() 接收将返回 ERR_NOT_SUPPORT。
 */

#include "bsp_spi.h"

#include "board_config.h"
#include "error_code.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 SPI / 引脚 / 复用号 / 频率 / 模式）
 *  本表定义硬件绑定与通道级配置，初始化时应用配置。
 *  外设时钟属死的硬件事实，由文件内 helper 按外设穷举，不入表；
 *  表含运行时状态（HAL 句柄 / 实际时钟），存放于 RAM。
 * ================================================================ */

typedef struct {
    SPI_TypeDef        *spi;       /**< SPI 外设                                */
    SPI_HandleTypeDef   hdl;       /**< HAL 句柄（运行期状态随表常驻）          */
    GPIO_TypeDef       *sck_port;  /**< SCK 端口                                */
    uint16_t            sck_pin;   /**< SCK 引脚                                */
    uint8_t             sck_af;    /**< SCK 复用功能号                          */
    GPIO_TypeDef       *mosi_port; /**< MOSI 端口                               */
    uint16_t            mosi_pin;  /**< MOSI 引脚                               */
    uint8_t             mosi_af;   /**< MOSI 复用功能号                         */
    GPIO_TypeDef       *miso_port; /**< MISO 端口（NULL=无 MISO，单线只发送）   */
    uint16_t            miso_pin;  /**< MISO 引脚                               */
    uint8_t             miso_af;   /**< MISO 复用功能号                         */
    uint32_t            freq_hz;   /**< 目标时钟频率（Hz），实际档位自动推导     */
    uint8_t             mode;      /**< SPI 模式 0~3（位1=CPOL 位0=CPHA）        */
    /* ── 运行时状态 ── */
    uint32_t            clock_hz;  /**< 实际时钟频率（init 时算出，未初始化=0）  */
} spi_ch_t;

/* 通道 0 = SPI2：OLED 单线只发送（SCK=PB10 / MOSI=PB15，PB11 未使用，CS/RES/DC 走 bsp_gpio）
 * 模式 3（CPOL=1 空闲高 / CPHA=1 第二沿采样）：SSD1306 4线 SPI 要求 SCL 空闲为高，
 * 数据在第二个跳变沿（上升沿）被采样，与 lcd_port_soft4spi_template.c 的位翻转时序一致 */
static spi_ch_t s_ch[] = {
    [BOARD_SPI_0_IDX] = {
        .spi = SPI2,
        .sck_port = GPIOB,  .sck_pin = GPIO_PIN_10,  .sck_af = GPIO_AF5_SPI2,
        .mosi_port = GPIOB, .mosi_pin = GPIO_PIN_15, .mosi_af = GPIO_AF5_SPI2,
        .miso_port = NULL,  .miso_pin = 0u,          .miso_af = 0u,
        .freq_hz = 5250000u,
        .mode    = 3u,
    },
};

#define SPI_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 SPI 外设时钟：SPI1 / SPI4 在 APB2，SPI2 / SPI3 在 APB1 */
static void bsp_spi_clock_enable(SPI_TypeDef *spi)
{
    if      (spi == SPI1) __HAL_RCC_SPI1_CLK_ENABLE();
    else if (spi == SPI2) __HAL_RCC_SPI2_CLK_ENABLE();
    else if (spi == SPI3) __HAL_RCC_SPI3_CLK_ENABLE();
    else if (spi == SPI4) __HAL_RCC_SPI4_CLK_ENABLE();
}

/* 使能 GPIO 端口时钟：F4 存在的 GPIO 口（A/B/C/H）均在 AHB1 */
static void bsp_spi_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/* 返回 SPI 总线时钟（运行时值）：SPI1 / SPI4 → PCLK2，SPI2 / SPI3 → PCLK1 */
static uint32_t bsp_spi_fclk(SPI_TypeDef *spi)
{
    if (spi == SPI1 || spi == SPI4)
        return HAL_RCC_GetPCLK2Freq();

    return HAL_RCC_GetPCLK1Freq();
}

/* 由目标频率选取分频档：取「不超过目标频率的最高档」；
 * 分频表由小到大遍历，总线时钟单调递减，故首个 ≤ 目标的档位即为所求 */
static int spi_pick_prescaler(uint32_t fclk, uint32_t freq_hz,
                              uint32_t *out_psc, uint32_t *out_clock_hz)
{
    static const uint32_t div_tab[8] = { 2u, 4u, 8u, 16u, 32u, 64u, 128u, 256u };
    static const uint32_t psc_tab[8] = {
        SPI_BAUDRATEPRESCALER_2,   SPI_BAUDRATEPRESCALER_4,
        SPI_BAUDRATEPRESCALER_8,   SPI_BAUDRATEPRESCALER_16,
        SPI_BAUDRATEPRESCALER_32,  SPI_BAUDRATEPRESCALER_64,
        SPI_BAUDRATEPRESCALER_128, SPI_BAUDRATEPRESCALER_256,
    };
    uint8_t i;

    if (fclk == 0u || freq_hz == 0u)
        return ERR_PARAM;

    for (i = 0u; i < 8u; i++) {
        uint32_t clk = fclk / div_tab[i];

        if (clk <= freq_hz) {
            *out_psc      = psc_tab[i];
            *out_clock_hz = clk;
            return ERR_OK;
        }
    }

    /* 目标频率低于最低档（fclk/256）——不可表示，不做自动回落 */
    return ERR_PARAM;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道的硬件 SPI（时钟 / GPIO 复用 / 主机模式） */
int bsp_spi_init(uint8_t idx)
{
    uint32_t psc;
    uint32_t clock_hz;

    if (idx >= SPI_CH_MAX || s_ch[idx].spi == NULL || s_ch[idx].mode > 3u)
        return ERR_PARAM;

    int ret = spi_pick_prescaler(bsp_spi_fclk(s_ch[idx].spi), s_ch[idx].freq_hz,
                                 &psc, &clock_hz);
    if (ret != ERR_OK)
        return ret;

    /* ── 时钟：GPIO 端口 + SPI 外设（按端口/外设穷举） ── */
    bsp_spi_gpio_clock_enable(s_ch[idx].sck_port);
    bsp_spi_gpio_clock_enable(s_ch[idx].mosi_port);
    if (s_ch[idx].miso_port != NULL)
        bsp_spi_gpio_clock_enable(s_ch[idx].miso_port);
    bsp_spi_clock_enable(s_ch[idx].spi);

    /* ── GPIO：SCK / MOSI 复用推挽（F4 引脚复用靠 AFR，复用号由表给出）；
     *    MISO 可空（单线只发送，该引脚另有他用） ── */
    GPIO_InitTypeDef gpio;
    gpio.Mode  = GPIO_MODE_AF_PP;
    gpio.Pull  = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    gpio.Pin       = s_ch[idx].sck_pin;
    gpio.Alternate = s_ch[idx].sck_af;
    HAL_GPIO_Init(s_ch[idx].sck_port, &gpio);

    gpio.Pin       = s_ch[idx].mosi_pin;
    gpio.Alternate = s_ch[idx].mosi_af;
    HAL_GPIO_Init(s_ch[idx].mosi_port, &gpio);

    if (s_ch[idx].miso_port != NULL) {
        gpio.Pin       = s_ch[idx].miso_pin;
        gpio.Alternate = s_ch[idx].miso_af;
        HAL_GPIO_Init(s_ch[idx].miso_port, &gpio);
    }

    /* ── SPI 主机：8bit、MSB first、软件 NSS（片选由 bsp_gpio 控制，不入本层） ── */
    s_ch[idx].hdl.Instance               = s_ch[idx].spi;
    s_ch[idx].hdl.Init.Mode              = SPI_MODE_MASTER;
    s_ch[idx].hdl.Init.Direction         = (s_ch[idx].miso_port == NULL)
                                           ? SPI_DIRECTION_1LINE : SPI_DIRECTION_2LINES;
    s_ch[idx].hdl.Init.DataSize          = SPI_DATASIZE_8BIT;
    s_ch[idx].hdl.Init.CLKPolarity       = (s_ch[idx].mode & 0x02u)
                                           ? SPI_POLARITY_HIGH : SPI_POLARITY_LOW;
    s_ch[idx].hdl.Init.CLKPhase          = (s_ch[idx].mode & 0x01u)
                                           ? SPI_PHASE_2EDGE : SPI_PHASE_1EDGE;
    s_ch[idx].hdl.Init.NSS               = SPI_NSS_SOFT;
    s_ch[idx].hdl.Init.BaudRatePrescaler = psc;
    s_ch[idx].hdl.Init.FirstBit          = SPI_FIRSTBIT_MSB;
    s_ch[idx].hdl.Init.TIMode            = SPI_TIMODE_DISABLE;
    s_ch[idx].hdl.Init.CRCCalculation    = SPI_CRCCALCULATION_DISABLE;
    s_ch[idx].hdl.Init.CRCPolynomial     = 10u;
    if (HAL_SPI_Init(&s_ch[idx].hdl) != HAL_OK)
        return ERR_FAIL;

    /* OLED 使用同步阻塞发送，CPU 睡眠时没有在途的 SPI2 传输。 */
    if (s_ch[idx].spi == SPI2) __HAL_RCC_SPI2_CLK_SLEEP_DISABLE();

    /* 记录实际时钟，供上层核对（目标频率无法精确表示时与目标值不同） */
    s_ch[idx].clock_hz = clock_hz;

    return ERR_OK;
}

int bsp_spi_get_clock_hz(uint8_t idx, uint32_t *out_hz)
{
    if (idx >= SPI_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    if (out_hz == NULL) return ERR_PARAM;
    if (s_ch[idx].clock_hz == 0u) return ERR_PARAM;   /* 尚未初始化 */

    *out_hz = s_ch[idx].clock_hz;
    return ERR_OK;
}

int bsp_spi_send(uint8_t idx, const uint8_t *data, uint16_t size,
                 uint32_t timeout_ms)
{
    if (idx >= SPI_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;

    /* 阻塞发送；超时来源 = HAL_GetTick()（bsp_system 接管的 DWT 毫秒 tick） */
    if (HAL_SPI_Transmit(&s_ch[idx].hdl, (uint8_t *)data, size, timeout_ms) != HAL_OK)
        return ERR_TIMEOUT;

    return ERR_OK;
}

int bsp_spi_transfer(uint8_t idx, const uint8_t *tx, uint8_t *rx, uint16_t size,
                     uint32_t timeout_ms)
{
    if (idx >= SPI_CH_MAX || s_ch[idx].spi == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;
    if (tx == NULL && rx == NULL) return ERR_PARAM;

    /* 只发送：与 bsp_spi_send 同路径 */
    if (rx == NULL)
        return bsp_spi_send(idx, tx, size, timeout_ms);

    /* 需要接收：单线只发送通道没有接收方向，明确拒绝而不静默返回脏数据 */
    if (s_ch[idx].miso_port == NULL)
        return ERR_NOT_SUPPORT;

    if (tx != NULL) {
        if (HAL_SPI_TransmitReceive(&s_ch[idx].hdl, (uint8_t *)tx, rx, size,
                                    timeout_ms) != HAL_OK)
            return ERR_TIMEOUT;
    } else {
        /* 只接收：逐字节发 0xFF 产生时钟 */
        uint16_t i;

        for (i = 0u; i < size; i++) {
            uint8_t dummy = 0xFFu;

            if (HAL_SPI_TransmitReceive(&s_ch[idx].hdl, &dummy, &rx[i], 1u,
                                        timeout_ms) != HAL_OK)
                return ERR_TIMEOUT;
        }
    }

    return ERR_OK;
}
