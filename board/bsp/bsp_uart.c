/**
 * @file    bsp_uart.c
 * @brief   BSP 层 UART 实现（STM32F103 / 标准外设库）—— 多通道收发
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 USART / 引脚 / 波特率。
 * 上层只感知逻辑通道号（如 BOARD_SHELL_0_UART_IDX、BOARD_LOG_0_UART_IDX），不感知硬件细节。
 *
 * 接收模型：默认轮询（bsp_uart_recv 阻塞等 RXNE）；需要中断逐字节消费的通道
 * 经 bsp_uart_set_rx_hook() 注册回调，BSP 仅在注册回调后使能该通道 RXNE 中断。
 */

#include "bsp_uart.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include "error_code.h"
#include "common.h"

#include "board_config.h"
#include "bsp_system.h"

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 USART / 引脚 / 波特率）
 *  硬件绑定与通道级配置集中在本表：改配置只改本表，再重新调用 bsp_uart_init()。
 *  时钟使能 / 中断号属死的硬件事实，由文件内 helper 按外设穷举，不入表；
 *  表含运行时状态（接收回调），存放于 RAM。
 * ================================================================ */

typedef struct {
    USART_TypeDef *usart;    /**< 硬件 USART 指针                  */
    GPIO_TypeDef  *tx_port;  /**< TX 端口                          */
    uint16_t       tx_pin;   /**< TX 引脚                          */
    GPIO_TypeDef  *rx_port;  /**< RX 端口                          */
    uint16_t       rx_pin;   /**< RX 引脚                          */
    uint32_t       baud;     /**< 波特率                           */
    /* ── 运行时状态（回调/参数与 ISR 共享，声明 volatile） ── */
    bsp_uart_rx_hook_t volatile rx_hook;  /**< 接收回调（NULL=轮询消费）    */
    void *volatile               rx_arg;  /**< 接收回调参数                 */
    uint8_t                      inited;  /**< 已初始化（中断使能切换判断） */
} uart_ch_t;

static uart_ch_t s_ch[] = {
    [BOARD_SHELL_0_UART_IDX] = {
        .usart = USART1,
        .tx_port = GPIOA, .tx_pin = GPIO_Pin_9,
        .rx_port = GPIOA, .rx_pin = GPIO_Pin_10,
        .baud = 115200u, 
    },
    [BOARD_ESP8266_0_UART_IDX] = {
        .usart = USART3,
        .tx_port = GPIOB, .tx_pin = GPIO_Pin_10,
        .rx_port = GPIOB, .rx_pin = GPIO_Pin_11,
        .baud = 115200u,   /* ESP8266，115200bps */
    },
    [BOARD_RS485_0_UART_IDX] = {
        .usart = USART2,
        .tx_port = GPIOA, .tx_pin = GPIO_Pin_2,
        .rx_port = GPIOA, .rx_pin = GPIO_Pin_3,
        .baud = 4800u,  
    },
};

#define UART_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 USART 外设时钟：USART1 在 APB2，其余在 APB1 */
static void bsp_uart_clock_enable(USART_TypeDef *usart)
{
    if      (usart == USART1) RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);
    else if (usart == USART2) RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    else if (usart == USART3) RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);
    else if (usart == UART4)  RCC_APB1PeriphClockCmd(RCC_APB1Periph_UART4,  ENABLE);
    else if (usart == UART5)  RCC_APB1PeriphClockCmd(RCC_APB1Periph_UART5,  ENABLE);
}

/* 使能 GPIO 端口时钟：所有 GPIO 均在 APB2 */
static void bsp_uart_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
}

/* 返回 USART 中断号：按外设穷举映射 */
static IRQn_Type bsp_uart_irqn(USART_TypeDef *usart)
{
    if      (usart == USART2) return USART2_IRQn;
    else if (usart == USART3) return USART3_IRQn;
    else if (usart == UART4)  return UART4_IRQn;
    else if (usart == UART5)  return UART5_IRQn;
    return USART1_IRQn;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化指定逻辑通道的硬件串口（时钟 / GPIO / USART / NVIC） */
int bsp_uart_init(uint8_t idx)
{
    if (idx >= UART_CH_MAX || s_ch[idx].baud == 0 || s_ch[idx].usart == NULL)
        return ERR_PARAM;

    /* ── 时钟：GPIO 端口 + USART 外设（按端口/外设穷举）── */
    bsp_uart_gpio_clock_enable(s_ch[idx].tx_port);
    bsp_uart_gpio_clock_enable(s_ch[idx].rx_port);
    bsp_uart_clock_enable(s_ch[idx].usart);

    /* ── GPIO：TX = 复用推挽，RX = 浮空输入（默认串口引脚）── */
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = s_ch[idx].tx_pin;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(s_ch[idx].tx_port, &gpio);

    gpio.GPIO_Pin  = s_ch[idx].rx_pin;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(s_ch[idx].rx_port, &gpio);

    /* ── USART：8N1、收发使能、无流控（波特率取通道表） ── */
    USART_InitTypeDef usart_cfg;
    usart_cfg.USART_BaudRate            = s_ch[idx].baud;
    usart_cfg.USART_WordLength          = USART_WordLength_8b;
    usart_cfg.USART_StopBits            = USART_StopBits_1;
    usart_cfg.USART_Parity              = USART_Parity_No;
    usart_cfg.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    usart_cfg.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_Init(s_ch[idx].usart, &usart_cfg);
    USART_Cmd(s_ch[idx].usart, ENABLE);

    /* ── NVIC：RXNE 中断（优先级 10，≥5 可安全调用 FreeRTOS ISR API）── */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);   /* 幂等，与 FreeRTOS 一致 */
    NVIC_InitTypeDef nvic;
    nvic.NVIC_IRQChannel                   = (uint8_t)bsp_uart_irqn(s_ch[idx].usart);
    nvic.NVIC_IRQChannelPreemptionPriority = 10;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    /* 有接收回调才使能 RXNE 中断；无回调 = 留给 bsp_uart_recv 轮询消费 */
    USART_ITConfig(s_ch[idx].usart, USART_IT_RXNE,
                   s_ch[idx].rx_hook ? ENABLE : DISABLE);

    s_ch[idx].inited = 1;
    return ERR_OK;
}

/* 注册 / 注销通道接收回调（仅中断消费通道需要；未注册的通道走轮询接收） */
int bsp_uart_set_rx_hook(uint8_t idx, bsp_uart_rx_hook_t hook, void *arg)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;

    s_ch[idx].rx_hook = hook;
    s_ch[idx].rx_arg  = arg;

    /* 已初始化则立即切换中断使能；未初始化由 init 按钩子状态处理 */
    if (s_ch[idx].inited) {
        USART_ITConfig(s_ch[idx].usart, USART_IT_RXNE, hook ? ENABLE : DISABLE);
    }
    return ERR_OK;
}

int bsp_uart_get_baud(uint8_t idx, uint32_t *out_baud)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;
    if (out_baud == NULL) return ERR_PARAM;

    *out_baud = s_ch[idx].baud;
    return ERR_OK;
}

/* 等待 USART 标志置位 */
static int uart_wait_flag(USART_TypeDef *usart, uint16_t flag, uint32_t timeout_ms)
{
    uint32_t deadline = bsp_system_get_tick_ms() + timeout_ms;

    while (USART_GetFlagStatus(usart, flag) == RESET) {
        if ((int32_t)(deadline - bsp_system_get_tick_ms()) <= 0)
            return ERR_TIMEOUT;
    }
    return ERR_OK;
}

int bsp_uart_send(uint8_t idx, const uint8_t *data, uint16_t size,
                  uint32_t timeout_ms)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;

    USART_TypeDef *usart = s_ch[idx].usart;

    /* 逐字节等 TXE 再写 DR */
    for (uint16_t i = 0; i < size; i++) {
        if (uart_wait_flag(usart, USART_FLAG_TXE, timeout_ms) != ERR_OK)
            return ERR_TIMEOUT;
        USART_SendData(usart, data[i]);
    }

    /* 等 TC：确保最后一个字节真正发出（发送完成后串口处于空闲） */
    if (uart_wait_flag(usart, USART_FLAG_TC, timeout_ms) != ERR_OK)
        return ERR_TIMEOUT;

    return ERR_OK;
}

int bsp_uart_recv(uint8_t idx, uint8_t *data, uint16_t size,
                  uint32_t timeout_ms)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;

    USART_TypeDef *usart = s_ch[idx].usart;

    /* 逐字节等 RXNE 再读 DR（读 DR 自动清 RXNE） */
    for (uint16_t i = 0; i < size; i++) {
        if (uart_wait_flag(usart, USART_FLAG_RXNE, timeout_ms) != ERR_OK)
            return ERR_TIMEOUT;
        data[i] = (uint8_t)(USART_ReceiveData(usart) & 0xFF);
    }
    return ERR_OK;
}

/* ================================================================
 *  串口中断处理
 * ================================================================ */

/* 中断内分发：把收到的字节交给通道已注册的回调 */
static void uart_rx_dispatch(uint8_t idx, uint8_t byte)
{
    if (s_ch[idx].rx_hook) {
        s_ch[idx].rx_hook(s_ch[idx].rx_arg, byte);
    }
}

void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        uint8_t byte = (uint8_t)(USART_ReceiveData(USART1) & 0xFF);
        uart_rx_dispatch(BOARD_SHELL_0_UART_IDX, byte);
    }
    /* ORE 清标志（读 SR 再读 DR）：仅清标志不处理数据，防止溢出后中断重复触发 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
    }
}

void USART2_IRQHandler(void)
{
    if (USART_GetITStatus(USART2, USART_IT_RXNE) != RESET) {
        uint8_t byte = (uint8_t)(USART_ReceiveData(USART2) & 0xFF);
        uart_rx_dispatch(BOARD_RS485_0_UART_IDX, byte);
    }
    /* ORE 清标志（读 SR 再读 DR）：仅清标志不处理数据，防止溢出后中断重复触发 */
    if (USART_GetFlagStatus(USART2, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART2);
    }
}

void USART3_IRQHandler(void)
{
    if (USART_GetITStatus(USART3, USART_IT_RXNE) != RESET) {
        uint8_t byte = (uint8_t)(USART_ReceiveData(USART3) & 0xFF);
        uart_rx_dispatch(BOARD_ESP8266_0_UART_IDX, byte);
    }
    /* ORE 清标志（读 SR 再读 DR）：仅清标志不处理数据，防止溢出后中断重复触发 */
    if (USART_GetFlagStatus(USART3, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART3);
    }
}
