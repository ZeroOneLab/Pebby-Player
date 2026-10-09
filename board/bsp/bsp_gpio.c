/**
 * @file    bsp_gpio.c
 * @brief   BSP 层 GPIO 实现（STM32F103 / 标准外设库）—— 表驱动
 *
 * 逻辑引脚序号 → 端口 / 引脚 / 模式 / 有效电平 集中在 s_ch[] 表；
 * 表项用 board_config.h 的 BOARD_xxx_GPIO_IDX 作设计符，顺序与序号无关。
 */

#include "bsp_gpio.h"
#include "board_config.h"
#include "common.h"      
#include "error_code.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"

/* ================================================================
 *  引脚配置表（逻辑序号 → 端口 / 引脚 / 模式 / 有效电平）
 *  设计符 = board_config.h 的 BOARD_xxx_GPIO_IDX：新增引脚只需定义宏 + 登记一项，
 *  表项顺序与序号无关；未登记的空洞自动零初始化（port=NULL），
 *  各 API 入口统一判空（idx 越界 或 port==NULL → 返回错误/0）。
 * ================================================================ */

typedef struct {
    GPIO_TypeDef    *port;        /**< 端口 */
    uint16_t         pin;         /**< 引脚掩码 */
    GPIOMode_TypeDef mode;        /**< 默认模式（SPL GPIO_Mode_xxx） */
    uint8_t          active_level;/**< 有效电平（硬件电路决定）：1=高有效 0=低有效 */
} gpio_ch_t;

/* 有效电平由电路决定：LED 低有效(0)、继电器高有效(1)、SD_CD 低=插入(0) 等 */
static const gpio_ch_t s_ch[] = {
    [BOARD_LED_0_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_6,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 0,
    },
    [BOARD_LED_1_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_7,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 0,
    },
    [BOARD_RELAY_0_GPIO_IDX] = {
        .port = GPIOA, .pin = GPIO_Pin_4,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 1,
    },
    [BOARD_I2C_0_GPIO_SCL_IDX] = {
        .port = GPIOB, .pin = GPIO_Pin_6,
        .mode = GPIO_Mode_Out_OD,
        .active_level = 0,
    },
    [BOARD_I2C_0_GPIO_SDA_IDX] = {
        .port = GPIOB, .pin = GPIO_Pin_7,
        .mode = GPIO_Mode_Out_OD,
        .active_level = 0,
    },
    [BOARD_EXT_FLASH_0_GPIO_CS_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_13,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 0,
    },
    [BOARD_KEY_0_GPIO_IDX] = {
        .port = GPIOA, .pin = GPIO_Pin_0,
        .mode = GPIO_Mode_IPD,
        .active_level = 1,
    },
    [BOARD_KEY_1_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_3,
        .mode = GPIO_Mode_IPU,
        .active_level = 0,
    },
    [BOARD_KEY_2_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_2,
        .mode = GPIO_Mode_IPU,
        .active_level = 0,
    },
    [BOARD_KEY_3_GPIO_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_1,
        .mode = GPIO_Mode_IPU,
        .active_level = 0,
    },
    [BOARD_RS485_0_GPIO_DE_IDX] = {
        .port = GPIOB, .pin = GPIO_Pin_2,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 1,
    },
    [BOARD_SD_0_GPIO_CD_IDX] = {
        .port = GPIOA, .pin = GPIO_Pin_15,
        .mode = GPIO_Mode_IPU,
        .active_level = 0,
    },
    [BOARD_LCD_0_GPIO_RES_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_4,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 0,
    },
    [BOARD_LCD_0_GPIO_DC_IDX] = {
        .port = GPIOA, .pin = GPIO_Pin_6,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 1,
    },
    [BOARD_LCD_0_GPIO_CS_IDX] = {
        .port = GPIOC, .pin = GPIO_Pin_5,
        .mode = GPIO_Mode_Out_PP,
        .active_level = 0,
    },
};

#define GPIO_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))

/* ================================================================
 *  内部辅助
 * ================================================================ */

/** 按端口硬编码开启对应 APB2 时钟（F1 所有 GPIO 口都在 APB2 总线） */
static void bsp_gpio_enable_clock(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
    else if (port == GPIOF) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOF, ENABLE);
    else if (port == GPIOG) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOG, ENABLE);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_gpio_init(uint8_t idx)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    bsp_gpio_enable_clock(s_ch[idx].port);

    GPIO_InitTypeDef init = {
        .GPIO_Pin   = s_ch[idx].pin,
        .GPIO_Speed = GPIO_Speed_2MHz,
        .GPIO_Mode  = s_ch[idx].mode,
    };
    GPIO_Init(s_ch[idx].port, &init);
    return ERR_OK;
}

int bsp_gpio_write(uint8_t idx, uint8_t state)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    GPIO_WriteBit(s_ch[idx].port, s_ch[idx].pin, state ? Bit_SET : Bit_RESET);
    return ERR_OK;
}

int bsp_gpio_read(uint8_t idx, uint8_t *out_level)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;
    if (out_level == NULL) return ERR_PARAM;

    *out_level = GPIO_ReadInputDataBit(s_ch[idx].port, s_ch[idx].pin) == Bit_SET ? 1 : 0;
    return ERR_OK;
}

int bsp_gpio_toggle(uint8_t idx)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    if (GPIO_ReadOutputDataBit(s_ch[idx].port, s_ch[idx].pin) == Bit_SET)
        GPIO_ResetBits(s_ch[idx].port, s_ch[idx].pin);
    else
        GPIO_SetBits(s_ch[idx].port, s_ch[idx].pin);
    return ERR_OK;
}

int bsp_gpio_get_active_level(uint8_t idx, uint8_t *out_level)
{
    if (idx >= GPIO_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;
    if (out_level == NULL) return ERR_PARAM;

    *out_level = s_ch[idx].active_level;
    return ERR_OK;
}
