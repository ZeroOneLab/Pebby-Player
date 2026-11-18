/**
 * @file    boot_sdio.c
 * @brief   Bootloader SDIO 轮询驱动（HAL_SD，无 DMA / 无 RTOS）
 *
 * 引脚/卡检测由 boot_board.h 配置；当前 4-bit 轮询。
 */

#include "boot_sdio.h"

#include <string.h>

#include "boot_board.h"
#include "stm32f4xx_ll_sdmmc.h"   /* SDIO_BUS_WIDE_x / SDIO_CLOCK_x */

static SD_HandleTypeDef s_hsd;
static HAL_SD_CardInfoTypeDef s_card;
static uint8_t s_ready;
enum { BOOT_SD_SCAN_IDLE, BOOT_SD_SCAN_ACTIVE, BOOT_SD_SCAN_ABORTED };
static uint8_t s_scan_state;
static uint32_t s_scan_start_ms;

int boot_sd_card_present(void)
{
    GPIO_InitTypeDef gpio = {0};

    BOOT_SD_CD_CLK_ENABLE();

    gpio.Pin  = BOOT_SD_CD_PIN;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(BOOT_SD_CD_PORT, &gpio);

    return (HAL_GPIO_ReadPin(BOOT_SD_CD_PORT, BOOT_SD_CD_PIN) == GPIO_PIN_RESET) ? 1 : 0;
}

void boot_sdio_scan_begin(void)
{
    s_scan_start_ms = HAL_GetTick();
    s_scan_state = BOOT_SD_SCAN_ACTIVE;
}

int boot_sdio_scan_aborted(void)
{
    if (s_scan_state == BOOT_SD_SCAN_ACTIVE &&
        (HAL_GPIO_ReadPin(BOOT_SD_CD_PORT, BOOT_SD_CD_PIN) != GPIO_PIN_RESET ||
         HAL_GetTick() - s_scan_start_ms >= BOOT_SD_SCAN_TIMEOUT_MS)) {
        s_scan_state = BOOT_SD_SCAN_ABORTED;
    }
    return s_scan_state == BOOT_SD_SCAN_ABORTED;
}

int boot_sdio_scan_end(void)
{
    int aborted = boot_sdio_scan_aborted();
    s_scan_state = BOOT_SD_SCAN_IDLE;
    return aborted;
}

int boot_sdio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    if (boot_sdio_scan_aborted()) return -1;
    if (s_ready) return 0;

    /* 上一次初始化失败可能留下半初始化句柄，先复位再重来 */
    if (s_hsd.Instance) {
        boot_sdio_deinit();
    }

    BOOT_SDIO_GPIO_CLK_ENABLE();
    BOOT_SDIO_CLK_ENABLE();

    /*
     * F401 的 SDIO 时钟固定来自 PLL48CK，没有 SDIOSEL 可选；
     * PLLQ 已在 boot_clock_init() 配成 48MHz，这里不再调用
     * HAL_RCCEx_PeriphCLKConfig()（F401 也没有 RCC_PERIPHCLK_SDIO）。
     */

    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_PULLUP;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.Alternate = BOOT_SDIO_GPIO_AF;

    gpio.Pin = BOOT_SDIO_DATA_PINS;
    HAL_GPIO_Init(BOOT_SDIO_DATA_PORT, &gpio);

    gpio.Pin = BOOT_SDIO_CMD_PIN;
    HAL_GPIO_Init(BOOT_SDIO_CMD_PORT, &gpio);

    s_hsd.Instance                 = BOOT_SDIO_INSTANCE;
    s_hsd.Init.ClockEdge           = SDIO_CLOCK_EDGE_RISING;
    s_hsd.Init.ClockBypass         = SDIO_CLOCK_BYPASS_DISABLE;
    s_hsd.Init.ClockPowerSave      = SDIO_CLOCK_POWER_SAVE_DISABLE;
    s_hsd.Init.BusWide             = SDIO_BUS_WIDE_1B;
    s_hsd.Init.HardwareFlowControl = SDIO_HARDWARE_FLOW_CONTROL_DISABLE;
    s_hsd.Init.ClockDiv            = BOOT_SDIO_CLK_DIV;

    if (HAL_SD_Init(&s_hsd) != HAL_OK || boot_sdio_scan_aborted()) return -1;

    /* 优先 4-bit，失败回退 1-bit */
    if (HAL_SD_ConfigWideBusOperation(&s_hsd, SDIO_BUS_WIDE_4B) != HAL_OK) {
        if (boot_sdio_scan_aborted() ||
            HAL_SD_ConfigWideBusOperation(&s_hsd, SDIO_BUS_WIDE_1B) != HAL_OK) {
            return -1;
        }
    }

    if (boot_sdio_scan_aborted() || HAL_SD_GetCardInfo(&s_hsd, &s_card) != HAL_OK) return -1;

    s_ready = 1u;
    return 0;
}

/* 卡拔出/重新插入时复位 SDIO，避免 HAL 句柄和卡状态卡在旧状态 */
void boot_sdio_deinit(void)
{
    if (s_hsd.Instance) {
        (void)HAL_SD_DeInit(&s_hsd);
    }

    memset(&s_hsd, 0, sizeof(s_hsd));
    memset(&s_card, 0, sizeof(s_card));
    s_ready = 0u;
    BOOT_SDIO_CLK_DISABLE();
}

int boot_sdio_is_ready(void)
{
    return s_ready ? 1 : 0;
}

uint32_t boot_sdio_get_block_count(void)
{
    return s_ready ? (uint32_t)s_card.LogBlockNbr : 0u;
}

int boot_sdio_read_blocks(uint8_t *buf, uint32_t block_addr, uint32_t count)
{
    if (!s_ready || !buf || count == 0u || boot_sdio_scan_aborted()) return -1;
    if (HAL_SD_ReadBlocks(&s_hsd, buf, block_addr, count, 1000u) != HAL_OK) return -1;
    return boot_sdio_scan_aborted() ? -1 : 0;
}
