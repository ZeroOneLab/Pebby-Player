/**
 * @file    bsp_gpio.c
 * @brief   BSP 层 GPIO 实现（STM32F401RE / HAL）—— 表驱动
 *
 * 逻辑引脚序号 → 端口 / 引脚 / 模式 / 上下拉 / 有效电平 集中在 s_ch[] 表；
 * 表项用 board_config.h 的 BOARD_xxx_GPIO_IDX 作设计符，顺序与序号无关。
 */

#include "bsp_gpio.h"
#include "board_config.h"
#include "common.h"      
#include "error_code.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  引脚配置表（逻辑序号 → 端口 / 引脚 / 模式 / 上下拉 / 有效电平）
 *  设计符使用逻辑引脚序号，
 *  表项顺序与序号无关；未登记的空洞自动零初始化（port=NULL），
 *  各 API 入口统一判空（idx 越界 或 port==NULL → 返回错误/0）。
 * ================================================================ */

typedef struct {
    GPIO_TypeDef    *port;        /**< 端口 */
    uint16_t         pin;         /**< 引脚掩码 */
    uint32_t         mode;        /**< 默认模式（HAL GPIO_MODE_xxx） */
    uint32_t         pull;        /**< 上下拉（HAL GPIO_NOPULL / GPIO_PULLUP / GPIO_PULLDOWN） */
    uint8_t          active_level;/**< 有效电平（硬件电路决定）：1=高有效 0=低有效 */
} gpio_ch_t;

/* 有效电平由电路决定：软件 I2C 开漏低有效(0)、按键上拉低有效(0) 等 */
static const gpio_ch_t s_ch[] = {
    [BOARD_I2C_0_GPIO_SCL_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_8,
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull = GPIO_NOPULL,          /* 板上带外部上拉 */
        .active_level = 0,
    },
    [BOARD_I2C_0_GPIO_SDA_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_9,
        .mode = GPIO_MODE_OUTPUT_OD,
        .pull = GPIO_NOPULL,          /* 板上带外部上拉 */
        .active_level = 0,
    },
    [BOARD_KEY_0_GPIO_IDX] = {
        .port = GPIOA, .pin = GPIO_PIN_8,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,
        .active_level = 0,
    },
    [BOARD_KEY_1_GPIO_IDX] = {
        .port = GPIOA, .pin = GPIO_PIN_4,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,
        .active_level = 0,
    },
    [BOARD_KEY_2_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_PIN_0,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,
        .active_level = 0,
    },
    [BOARD_KEY_3_GPIO_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_7,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,
        .active_level = 0,
    },
    [BOARD_KEY_4_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_PIN_13,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,
        .active_level = 0,
    },
    [BOARD_SD_0_GPIO_CD_IDX] = {
        .port = GPIOC, .pin = GPIO_PIN_6,
        .mode = GPIO_MODE_INPUT,
        .pull = GPIO_PULLUP,          /* 卡座开关对地闭合：插入=低电平 */
        .active_level = 0,
    },
    [BOARD_LCD_0_GPIO_CS_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_12,
        .mode = GPIO_MODE_OUTPUT_PP,
        .pull = GPIO_NOPULL,
        .active_level = 0,            /* 低有效：LOW=选中 */
    },
    [BOARD_LCD_0_GPIO_RES_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_13,
        .mode = GPIO_MODE_OUTPUT_PP,
        .pull = GPIO_NOPULL,
        .active_level = 0,            /* 低有效：LOW=复位 */
    },
    [BOARD_LCD_0_GPIO_DC_IDX] = {
        .port = GPIOB, .pin = GPIO_PIN_14,
        .mode = GPIO_MODE_OUTPUT_PP,
        .pull = GPIO_NOPULL,
        .active_level = 1,            /* 双态语义（HIGH=数据/LOW=命令），此处按“数据=有效”登记 */
    },
};

#define GPIO_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))

static const uint8_t s_wake_keys[] = {
    BOARD_KEY_0_GPIO_IDX, BOARD_KEY_1_GPIO_IDX, BOARD_KEY_2_GPIO_IDX,
    BOARD_KEY_3_GPIO_IDX, BOARD_KEY_4_GPIO_IDX,
};

static const IRQn_Type s_wake_irqs[] = { EXTI0_IRQn, EXTI4_IRQn, EXTI9_5_IRQn, EXTI15_10_IRQn };

/* 调用期间 PRIMASK 已置位。WFI 可被这些 IRQ 唤醒，退出前清除并禁用 IRQ。 */
uint32_t bsp_gpio_key_wake_begin(void)
{
    uint32_t lines = 0u;

    for (unsigned i = 0u; i < ARRAY_SIZE(s_wake_keys); i++) {
        const gpio_ch_t *key = &s_ch[s_wake_keys[i]];
        GPIO_InitTypeDef init = {
            .Pin = key->pin,
            .Mode = key->active_level ? GPIO_MODE_IT_RISING : GPIO_MODE_IT_FALLING,
            .Pull = key->pull,
        };

        HAL_GPIO_Init(key->port, &init);
        lines |= key->pin;
    }
    __HAL_GPIO_EXTI_CLEAR_IT(lines);
    for (unsigned i = 0u; i < ARRAY_SIZE(s_wake_irqs); i++) {
        HAL_NVIC_ClearPendingIRQ(s_wake_irqs[i]);
        HAL_NVIC_EnableIRQ(s_wake_irqs[i]);
    }
    return lines;
}

uint8_t bsp_gpio_keys_pressed(void)
{
    for (unsigned i = 0u; i < ARRAY_SIZE(s_wake_keys); i++) {
        const gpio_ch_t *key = &s_ch[s_wake_keys[i]];

        if ((uint8_t)HAL_GPIO_ReadPin(key->port, key->pin) == key->active_level) return 1u;
    }
    return 0u;
}

uint8_t bsp_gpio_key_wake_end(uint32_t lines)
{
    uint8_t woke = __HAL_GPIO_EXTI_GET_IT(lines) != 0u;

    EXTI->IMR &= ~lines;
    EXTI->FTSR &= ~lines;
    EXTI->RTSR &= ~lines;
    __HAL_GPIO_EXTI_CLEAR_IT(lines);
    for (unsigned i = 0u; i < ARRAY_SIZE(s_wake_irqs); i++) {
        HAL_NVIC_DisableIRQ(s_wake_irqs[i]);
        HAL_NVIC_ClearPendingIRQ(s_wake_irqs[i]);
    }
    return woke;
}

/* ================================================================
 *  内部辅助
 * ================================================================ */

/** 按端口硬编码开启对应 AHB1 时钟（F4 存在的 GPIO 口：A/B/C/H） */
static void bsp_gpio_enable_clock(GPIO_TypeDef *port)
{
    if      (port == GPIOA) __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_gpio_init(uint8_t idx)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    bsp_gpio_enable_clock(s_ch[idx].port);

    GPIO_InitTypeDef init = {
        .Pin   = s_ch[idx].pin,
        .Mode  = s_ch[idx].mode,
        .Pull  = s_ch[idx].pull,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    HAL_GPIO_Init(s_ch[idx].port, &init);
    return ERR_OK;
}

int bsp_gpio_write(uint8_t idx, uint8_t state)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    HAL_GPIO_WritePin(s_ch[idx].port, s_ch[idx].pin,
                      state ? GPIO_PIN_SET : GPIO_PIN_RESET);
    return ERR_OK;
}

int bsp_gpio_read(uint8_t idx, uint8_t *out_level)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;
    if (out_level == NULL) return ERR_PARAM;

    *out_level = (HAL_GPIO_ReadPin(s_ch[idx].port, s_ch[idx].pin) == GPIO_PIN_SET) ? 1u : 0u;
    return ERR_OK;
}

int bsp_gpio_toggle(uint8_t idx)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    HAL_GPIO_TogglePin(s_ch[idx].port, s_ch[idx].pin);
    return ERR_OK;
}

int bsp_gpio_get_active_level(uint8_t idx, uint8_t *out_level)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;
    if (out_level == NULL) return ERR_PARAM;

    *out_level = s_ch[idx].active_level;
    return ERR_OK;
}
