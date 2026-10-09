/**
 * @file    bsp_exti.c
 * @brief   BSP 层 EXTI 实现（STM32F103 / 标准外设库）—— 表驱动边沿捕获
 *
 * 逻辑通道号 → 端口 / 引脚 / 默认模式 集中在 s_ch[] 表；
 * 表项用 board_config.h 的 BOARD_xxx_EXTI_IDX 作设计符，顺序与序号无关。
 *
 * 边沿事件自带 µs 级段时长：中断内用 DWT 周期计数对两次边沿取差换算，
 * 上层可直接按"电平段序列"解码（红外遥控、脉冲测量等）。
 */

#include "bsp_exti.h"

#include "board_config.h"
#include "common.h"
#include "error_code.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_exti.h"
#include "misc.h"

#include "bsp_dwt.h"

/* ================================================================
 *  通道配置表（逻辑通道号 → 端口 / 引脚 / 默认模式）
 *  设计符 = board_config.h 的 BOARD_xxx_EXTI_IDX：新增通道只需定义宏 + 登记一项；
 *  未登记的空洞自动零初始化（port=NULL），各 API 入口统一判空。
 * ================================================================ */

typedef struct {
    GPIO_TypeDef    *port;    /**< 端口 */
    uint16_t         pin;     /**< 引脚掩码 */
    GPIOMode_TypeDef mode;    /**< 默认引脚模式（SPL GPIO_Mode_xxx） */
    /* ── 运行时状态（与 ISR 共享的字段声明 volatile） ── */
    bsp_exti_edge_t           edge;         /**< 已配置的触发沿（init 写入） */
    bsp_exti_hook_t volatile  hook;         /**< 边沿回调（NULL=未注册） */
    void *volatile            arg;          /**< 边沿回调透传参数 */
    uint32_t volatile         last_cc;      /**< 上次边沿的 DWT 周期计数 */
    uint8_t                   inited;       /**< 已初始化 */
} exti_ch_t;

static exti_ch_t s_ch[] = {
    [BOARD_IR_0_EXTI_IDX] = {
        .port = GPIOB, .pin = GPIO_Pin_0,
        .mode = GPIO_Mode_IPU,
    },
};

#define EXTI_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 按端口硬编码开启对应 APB2 时钟（F1 所有 GPIO 口都在 APB2 总线） */
static void bsp_exti_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
    else if (port == GPIOF) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOF, ENABLE);
    else if (port == GPIOG) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOG, ENABLE);
}

/* 返回引脚掩码的位号（0~15，对应 GPIO_PinSource 与 EXTI 线号） */
static uint8_t bsp_exti_pin_source(uint16_t pin)
{
    uint8_t src = 0;

    while ((pin & 0x1u) == 0u) {
        pin >>= 1;
        src++;
    }
    return src;
}

/* 返回端口对应的 AFIO 端口源（EXTI 线选源用） */
static uint8_t bsp_exti_port_source(GPIO_TypeDef *port)
{
    if (port == GPIOA) return GPIO_PortSourceGPIOA;
    if (port == GPIOB) return GPIO_PortSourceGPIOB;
    if (port == GPIOC) return GPIO_PortSourceGPIOC;
    if (port == GPIOD) return GPIO_PortSourceGPIOD;
    if (port == GPIOE) return GPIO_PortSourceGPIOE;
    if (port == GPIOF) return GPIO_PortSourceGPIOF;
    return GPIO_PortSourceGPIOG;
}

/* 返回 EXTI 线对应的中断号（线 5~9 / 10~15 分别共用中断） */
static IRQn_Type bsp_exti_irqn(uint8_t line)
{
    switch (line) {
    case 0:  return EXTI0_IRQn;
    case 1:  return EXTI1_IRQn;
    case 2:  return EXTI2_IRQn;
    case 3:  return EXTI3_IRQn;
    case 4:  return EXTI4_IRQn;
    case 5:  case 6:  case 7:  case 8:  case 9:  return EXTI9_5_IRQn;
    default: return EXTI15_10_IRQn;
    }
}

/* 按已存触发沿配置 EXTI 线；enable=0 时关闭该线并清悬挂标志 */
static void bsp_exti_line_config(uint8_t idx, uint8_t enable)
{
    exti_ch_t *ch = &s_ch[idx];

    EXTI_InitTypeDef exti = {
        .EXTI_Line    = ch->pin,
        .EXTI_Mode    = EXTI_Mode_Interrupt,
        .EXTI_Trigger = (ch->edge == BSP_EXTI_EDGE_BOTH)  ? EXTI_Trigger_Rising_Falling :
                        (ch->edge == BSP_EXTI_EDGE_RISING) ? EXTI_Trigger_Rising :
                                                             EXTI_Trigger_Falling,
        .EXTI_LineCmd = (FunctionalState)(enable ? ENABLE : DISABLE),
    };
    EXTI_Init(&exti);

    if (!enable) EXTI_ClearITPendingBit(ch->pin);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化通道：引脚模式 + AFIO 选源 + 触发沿配置（中断暂不放行） */
int bsp_exti_init(uint8_t idx, bsp_exti_edge_t edge)
{
    if (idx >= EXTI_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;
    if (edge != BSP_EXTI_EDGE_RISING && edge != BSP_EXTI_EDGE_FALLING &&
        edge != BSP_EXTI_EDGE_BOTH)
        return ERR_PARAM;

    exti_ch_t *ch = &s_ch[idx];

    bsp_exti_gpio_clock_enable(ch->port);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);

    GPIO_InitTypeDef gpio = {
        .GPIO_Pin   = ch->pin,
        .GPIO_Speed = GPIO_Speed_2MHz,
        .GPIO_Mode  = ch->mode,
    };
    GPIO_Init(ch->port, &gpio);

    GPIO_EXTILineConfig(bsp_exti_port_source(ch->port),
                        bsp_exti_pin_source(ch->pin));

    ch->edge   = edge;
    ch->inited = 1;

    /* 触发沿就绪，中断暂不放行（等待 set_hook 注册回调） */
    bsp_exti_line_config(idx, 0);
    return ERR_OK;
}

/* 注册回调并放行该通道中断；hook=NULL 注销并关线 */
int bsp_exti_set_hook(uint8_t idx, bsp_exti_hook_t hook, void *arg)
{
    if (idx >= EXTI_CH_MAX || s_ch[idx].port == NULL) return ERR_PARAM;

    exti_ch_t *ch = &s_ch[idx];

    /* ── 注销：关线中断并清回调 ── */
    if (hook == NULL) {
        if (ch->inited) bsp_exti_line_config(idx, 0);
        ch->hook = NULL;
        ch->arg  = NULL;
        return ERR_OK;
    }

    /* ── 注册 ── */
    if (!ch->inited) return ERR_NOT_READY;

    /* 一条 EXTI 线只能绑定一个引脚：同线其他通道已注册则拒绝 */
    for (uint8_t i = 0; i < EXTI_CH_MAX; i++) {
        if (i == idx || s_ch[i].port == NULL) continue;
        if (s_ch[i].pin == ch->pin && s_ch[i].hook != NULL)
            return ERR_BUSY;
    }

    bsp_exti_line_config(idx, 0);      /* 重配前先停用，避免误触发 */

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);   /* 幂等，与 FreeRTOS 一致 */
    NVIC_InitTypeDef nvic;
    nvic.NVIC_IRQChannel                   = (uint8_t)bsp_exti_irqn(bsp_exti_pin_source(ch->pin));
    nvic.NVIC_IRQChannelPreemptionPriority = 10;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    ch->last_cc = DWT->CYCCNT;         /* 时长基准：首次边沿从注册时刻起算 */
    ch->arg     = arg;
    ch->hook    = hook;                /* 最后发布，ISR 以非空判定就绪 */
    bsp_exti_line_config(idx, 1);      /* 放行中断 */

    return ERR_OK;
}

/* ================================================================
 *  中断分发
 * ================================================================ */

/* 处理一条 EXTI 线：清标志 → 计算段时长 → 回调（EXTI 线掩码与 GPIO_Pin 掩码同构） */
static void bsp_exti_handle_line(uint8_t line)
{
    uint32_t exti_line = (uint32_t)1u << line;

    if (EXTI_GetITStatus(exti_line) == RESET) return;
    EXTI_ClearITPendingBit(exti_line);

    for (uint8_t idx = 0; idx < EXTI_CH_MAX; idx++) {
        exti_ch_t *ch = &s_ch[idx];

        if (ch->port == NULL || ch->pin != (uint16_t)exti_line) continue;
        if (ch->hook == NULL) return;

        uint32_t now         = DWT->CYCCNT;
        uint32_t duration_us = (now - ch->last_cc) / (SystemCoreClock / 1000000u);
        ch->last_cc = now;

        uint8_t level = (GPIO_ReadInputDataBit(ch->port, ch->pin) == Bit_SET) ? 1u : 0u;

        ch->hook(idx, level, duration_us, ch->arg);
        return;
    }
}

void EXTI0_IRQHandler(void)   { bsp_exti_handle_line(0); }
void EXTI1_IRQHandler(void)   { bsp_exti_handle_line(1); }
void EXTI2_IRQHandler(void)   { bsp_exti_handle_line(2); }
void EXTI3_IRQHandler(void)   { bsp_exti_handle_line(3); }
void EXTI4_IRQHandler(void)   { bsp_exti_handle_line(4); }

void EXTI9_5_IRQHandler(void)
{
    for (uint8_t line = 5; line <= 9; line++) bsp_exti_handle_line(line);
}

void EXTI15_10_IRQHandler(void)
{
    for (uint8_t line = 10; line <= 15; line++) bsp_exti_handle_line(line);
}
