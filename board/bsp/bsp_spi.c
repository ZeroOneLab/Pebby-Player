/**
 * @file    bsp_spi.c
 * @brief   BSP 层 SPI 实现（STM32F103 / 标准外设库）—— 逻辑通道 SPI 外设
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 SPI 外设 / 引脚 / 频率 / 模式。
 * 上层只感知逻辑通道号（如 BOARD_EXT_FLASH_0_SPI_IDX），不感知硬件细节。
 * SPI1 重映射由表内引脚组自动判断，无需单独配置。
 */

#include "bsp_spi.h"

#include "common.h"
#include "error_code.h"
#include "board_config.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_spi.h"

/* ================================================================
 *  通道配置表（逻辑索引 → 硬件 SPI / 引脚 / 重映射 / 频率 / 模式）
 *  硬件绑定与使用参数（频率、模式）集中在本表，直接硬编码在表项；
 *  改配置只改本表，再重新调用 bsp_spi_init() 即可生效。
 *  外设/端口时钟属死的硬件事实，由文件内 helper 按外设穷举，不入表。
 * ================================================================ */

typedef struct {
    SPI_TypeDef       *periph;    /**< SPI 外设指针               */
    GPIO_TypeDef      *sck_port;  /**< SCK 端口                   */
    uint16_t           sck_pin;   /**< SCK 引脚                   */
    GPIO_TypeDef      *miso_port; /**< MISO 端口（NULL=无 MISO）  */
    uint16_t           miso_pin;  /**< MISO 引脚                  */
    GPIO_TypeDef      *mosi_port; /**< MOSI 端口                  */
    uint16_t           mosi_pin;  /**< MOSI 引脚                  */
    uint32_t           freq_hz;   /**< SPI 时钟频率Hz */
    uint8_t            mode;      /**< SPI 模式 0~3（位1=CPOL 位0=CPHA） */
} spi_ch_t;

static const spi_ch_t s_ch[] = {
    [BOARD_SPI_0_IDX] = { 
        .periph = SPI3,
        .sck_port = GPIOB, .sck_pin = GPIO_Pin_3,
        .miso_port = GPIOB, .miso_pin = GPIO_Pin_4,
        .mosi_port = GPIOB, .mosi_pin = GPIO_Pin_5,
        .freq_hz = 18000000u,
        .mode    = 0u,
    },
    [BOARD_SPI_1_IDX] = {   
        .periph = SPI1,
        .sck_port = GPIOA, .sck_pin = GPIO_Pin_5,
        .miso_port = NULL, .miso_pin = 0u,
        .mosi_port = GPIOA, .mosi_pin = GPIO_Pin_7,
        .freq_hz = 9000000u,
        .mode    = 3u,
    },
};

#define SPI_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 SPI 外设时钟：SPI1 在 APB2，SPI2 / SPI3 在 APB1 */
static void bsp_spi_clock_enable(SPI_TypeDef *spi)
{
    if      (spi == SPI1) RCC_APB2PeriphClockCmd(RCC_APB2Periph_SPI1, ENABLE);
    else if (spi == SPI2) RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI2, ENABLE);
    else if (spi == SPI3) RCC_APB1PeriphClockCmd(RCC_APB1Periph_SPI3, ENABLE);
}

/* 使能 GPIO 端口时钟：所有 GPIO 均在 APB2 */
static void bsp_spi_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
}

/* 返回 SPI 总线时钟（运行时值）：SPI1→PCLK2，SPI2 / SPI3→PCLK1 */
static uint32_t bsp_spi_fclk(SPI_TypeDef *spi)
{
    RCC_ClocksTypeDef clk;

    RCC_GetClocksFreq(&clk);
    return (spi == SPI1) ? clk.PCLK2_Frequency : clk.PCLK1_Frequency;
}

/* 由目标频率选取 SPI 分频（不超过目标频率的最接近档位；不可表示返回 ERR_PARAM） */
static int spi_calc_prescaler(SPI_TypeDef *spi, uint32_t freq_hz, uint16_t *prescaler)
{
    static const uint32_t div_tab[8] = { 2, 4, 8, 16, 32, 64, 128, 256 };
    static const uint16_t psc_tab[8] = {
        SPI_BaudRatePrescaler_2,  SPI_BaudRatePrescaler_4,
        SPI_BaudRatePrescaler_8,  SPI_BaudRatePrescaler_16,
        SPI_BaudRatePrescaler_32, SPI_BaudRatePrescaler_64,
        SPI_BaudRatePrescaler_128, SPI_BaudRatePrescaler_256,
    };
    uint32_t fclk = bsp_spi_fclk(spi);
    int i;

    if (freq_hz == 0 || freq_hz > fclk / 2)
        return ERR_PARAM;

    for (i = 0; i < 8; i++) {
        if (fclk / div_tab[i] <= freq_hz) {
            *prescaler = psc_tab[i];
            return ERR_OK;
        }
    }

    return ERR_PARAM;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* SPI1 是否使用重映射引脚组（SCK=PB3 / MISO=PB4 / MOSI=PB5）——由表内引脚推导 */
static int spi1_remap_pins(const spi_ch_t *cfg)
{
    return (cfg->sck_port == GPIOB && cfg->sck_pin == GPIO_Pin_3);
}

/* 应用 SPI 重映射：仅 SPI1 有重映射选项（按表内引脚自动判断后写 AFIO->MAPR 的
 * SPI1_REMAP 位，读改写不影响 SWJ_CFG）；其余外设固定默认引脚，直接返回。 */
static void spi_apply_remap(const spi_ch_t *cfg)
{
    if (cfg->periph != SPI1)
        return;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
    (void)AFIO->MAPR;   /* AFIO 时钟使能后 dummy 读，避免首次写入被丢弃 */

    uint32_t mapr = AFIO->MAPR & ~AFIO_MAPR_SPI1_REMAP;
    if (spi1_remap_pins(cfg)) mapr |= AFIO_MAPR_SPI1_REMAP;
    AFIO->MAPR = mapr;

    /* 写后回读校验：若未生效则重写一次 */
    if (AFIO->MAPR != mapr) {
        AFIO->MAPR = mapr;
        (void)AFIO->MAPR;
    }
}

int bsp_spi_init(uint8_t idx)
{
    if (idx >= SPI_CH_MAX || s_ch[idx].mode > 3 || s_ch[idx].periph == NULL)
        return ERR_PARAM;

    uint16_t psc;
    int ret = spi_calc_prescaler(s_ch[idx].periph, s_ch[idx].freq_hz, &psc);
    if (ret != ERR_OK) return ret;

    /* ── 时钟：GPIO 端口 + SPI 外设（按端口/外设穷举） ── */
    bsp_spi_gpio_clock_enable(s_ch[idx].sck_port);
    bsp_spi_gpio_clock_enable(s_ch[idx].mosi_port);
    if (s_ch[idx].miso_port != NULL)
        bsp_spi_gpio_clock_enable(s_ch[idx].miso_port);
    bsp_spi_clock_enable(s_ch[idx].periph);

    /* ── AFIO 重映射：SPI1 按表内引脚组自动判断（SWJ 释放已由 bsp_system_init 完成） ── */
    spi_apply_remap(&s_ch[idx]);

    /* ── GPIO：SCK/MOSI 复用推挽；MISO 可空（单向写设备，引脚另有他用） ── */
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;

    gpio.GPIO_Pin = s_ch[idx].sck_pin;
    GPIO_Init(s_ch[idx].sck_port, &gpio);
    gpio.GPIO_Pin = s_ch[idx].mosi_pin;
    GPIO_Init(s_ch[idx].mosi_port, &gpio);
    if (s_ch[idx].miso_port != NULL) {
        gpio.GPIO_Pin = s_ch[idx].miso_pin;
        GPIO_Init(s_ch[idx].miso_port, &gpio);
    }

    /* ── SPI 主机全双工：模式由调用方指定（位1=CPOL 位0=CPHA） ── */
    SPI_InitTypeDef spi;
    spi.SPI_Direction         = SPI_Direction_2Lines_FullDuplex;
    spi.SPI_Mode              = SPI_Mode_Master;
    spi.SPI_DataSize          = SPI_DataSize_8b;
    spi.SPI_CPOL              = (s_ch[idx].mode & 0x02) ? SPI_CPOL_High : SPI_CPOL_Low;
    spi.SPI_CPHA              = (s_ch[idx].mode & 0x01) ? SPI_CPHA_2Edge : SPI_CPHA_1Edge;
    spi.SPI_NSS               = SPI_NSS_Soft;
    spi.SPI_BaudRatePrescaler = psc;
    spi.SPI_FirstBit          = SPI_FirstBit_MSB;
    SPI_Init(s_ch[idx].periph, &spi);
    SPI_NSSInternalSoftwareConfig(s_ch[idx].periph, SPI_NSSInternalSoft_Set);
    SPI_Cmd(s_ch[idx].periph, ENABLE);

    return ERR_OK;
}

int bsp_spi_transfer(uint8_t idx, const uint8_t *tx, uint8_t *rx, uint16_t len)
{
    if (idx >= SPI_CH_MAX || s_ch[idx].periph == NULL)
        return ERR_PARAM;

    SPI_TypeDef *spi = s_ch[idx].periph;
    uint16_t i;

    for (i = 0; i < len; i++) {
        uint8_t send = tx ? tx[i] : 0xFF;
        uint8_t recv = 0;

        while (SPI_I2S_GetFlagStatus(spi, SPI_I2S_FLAG_TXE) == RESET) ;
        SPI_I2S_SendData(spi, send);
        while (SPI_I2S_GetFlagStatus(spi, SPI_I2S_FLAG_RXNE) == RESET) ;
        recv = SPI_I2S_ReceiveData(spi);

        if (rx) rx[i] = recv;
    }

    return ERR_OK;
}
