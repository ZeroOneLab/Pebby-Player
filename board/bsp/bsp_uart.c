/**
 * @file    bsp_uart.c
 * @brief   BSP 层 UART 实现（STM32F401RE / HAL）—— 多通道收发
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 USART / 引脚 / 波特率。
 * 上层只感知逻辑通道号（如 BOARD_LOG_0_UART_IDX），不感知硬件细节。
 * 当前仅登记通道 0（USART1，日志 / SHELL 共用），其余通道随驱动移植再登记。
 *
 * 接收模型：默认轮询（bsp_uart_recv 阻塞等 RXNE）；需要中断逐字节消费的通道
 * 经 bsp_uart_set_rx_hook() 注册回调，BSP 仅在注册回调后使能该通道 RXNE 中断。
 * 中断入口（USARTx_IRQHandler）按项目惯例定义在本文件。
 */

#include "bsp_uart.h"

#include "board_config.h"
#include "error_code.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 USART / 引脚 / 复用号 / 波特率）
 *  硬件绑定与通道级配置集中在本表：改配置只改本表，再重新调用 bsp_uart_init()。
 *  时钟使能 / 中断号属死的硬件事实，由文件内 helper 按外设穷举，不入表；
 *  表含运行时状态（HAL 句柄 / 接收回调），存放于 RAM。
 * ================================================================ */

typedef struct {
    USART_TypeDef      *usart;    /**< 硬件 USART 指针                  */
    UART_HandleTypeDef  hdl;      /**< HAL 句柄（运行期状态随表常驻）   */
    GPIO_TypeDef       *tx_port;  /**< TX 端口                          */
    uint16_t            tx_pin;   /**< TX 引脚                          */
    uint8_t             tx_af;    /**< TX 复用功能号                    */
    GPIO_TypeDef       *rx_port;  /**< RX 端口                          */
    uint16_t            rx_pin;   /**< RX 引脚                          */
    uint8_t             rx_af;    /**< RX 复用功能号                    */
    uint32_t            baud;     /**< 波特率                           */
    /* ── 运行时状态（回调/参数与 ISR 共享，声明 volatile） ── */
    bsp_uart_rx_hook_t volatile rx_hook;  /**< 接收回调（NULL=轮询消费）    */
    void *volatile               rx_arg;  /**< 接收回调参数                 */
    uint8_t                      inited;  /**< 已初始化（中断使能切换判断） */
} uart_ch_t;

/* 通道 0 = USART1：BOARD_LOG_0_UART_IDX 与 BOARD_SHELL_0_UART_IDX 同值，共用本通道 */
static uart_ch_t s_ch[] = {
    [BOARD_LOG_0_UART_IDX] = {
        .usart = USART1,
        .tx_port = GPIOA, .tx_pin = GPIO_PIN_9,  .tx_af = GPIO_AF7_USART1,
        .rx_port = GPIOA, .rx_pin = GPIO_PIN_10, .rx_af = GPIO_AF7_USART1,
        .baud = 1000000u,
    },
};

#define UART_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能 USART 外设时钟：USART1 / USART6 在 APB2，USART2 在 APB1 */
static void bsp_uart_clock_enable(USART_TypeDef *usart)
{
    if      (usart == USART1) __HAL_RCC_USART1_CLK_ENABLE();
    else if (usart == USART2) __HAL_RCC_USART2_CLK_ENABLE();
    else if (usart == USART6) __HAL_RCC_USART6_CLK_ENABLE();
}

/* 使能 GPIO 端口时钟：F4 存在的 GPIO 口（A/B/C/H）均在 AHB1 */
static void bsp_uart_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) __HAL_RCC_GPIOA_CLK_ENABLE();
    else if (port == GPIOB) __HAL_RCC_GPIOB_CLK_ENABLE();
    else if (port == GPIOC) __HAL_RCC_GPIOC_CLK_ENABLE();
    else if (port == GPIOH) __HAL_RCC_GPIOH_CLK_ENABLE();
}

/* 返回 USART 中断号：按外设穷举映射 */
static IRQn_Type bsp_uart_irqn(USART_TypeDef *usart)
{
    if      (usart == USART2) return USART2_IRQn;
    else if (usart == USART6) return USART6_IRQn;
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

    /* ── GPIO：TX / RX 均为复用推挽，复用功能号由表给出（F4 引脚复用靠 AFR）── */
    GPIO_InitTypeDef gpio;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;

    gpio.Pin       = s_ch[idx].tx_pin;
    gpio.Alternate = s_ch[idx].tx_af;
    HAL_GPIO_Init(s_ch[idx].tx_port, &gpio);

    gpio.Pin       = s_ch[idx].rx_pin;
    gpio.Alternate = s_ch[idx].rx_af;
    HAL_GPIO_Init(s_ch[idx].rx_port, &gpio);

    /* ── USART：8N1、收发使能、无流控（波特率取通道表） ── */
    s_ch[idx].hdl.Instance          = s_ch[idx].usart;
    s_ch[idx].hdl.Init.BaudRate     = s_ch[idx].baud;
    s_ch[idx].hdl.Init.WordLength   = UART_WORDLENGTH_8B;
    s_ch[idx].hdl.Init.StopBits     = UART_STOPBITS_1;
    s_ch[idx].hdl.Init.Parity       = UART_PARITY_NONE;
    s_ch[idx].hdl.Init.Mode         = UART_MODE_TX_RX;
    s_ch[idx].hdl.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    s_ch[idx].hdl.Init.OverSampling = UART_OVERSAMPLING_16;
    if (HAL_UART_Init(&s_ch[idx].hdl) != HAL_OK)
        return ERR_FAIL;

    /* ── NVIC：RXNE 中断（优先级 10，落在 FreeRTOS"安全区"5~15，可安全调用 ISR API）── */
    HAL_NVIC_SetPriority(bsp_uart_irqn(s_ch[idx].usart), 10, 0);
    HAL_NVIC_EnableIRQ(bsp_uart_irqn(s_ch[idx].usart));

    /* 有接收回调才使能 RXNE 中断；无回调 = 留给 bsp_uart_recv 轮询消费 */
    if (s_ch[idx].rx_hook)
        __HAL_UART_ENABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);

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
        if (hook)
            __HAL_UART_ENABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);
        else
            __HAL_UART_DISABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);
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

int bsp_uart_send(uint8_t idx, const uint8_t *data, uint16_t size,
                  uint32_t timeout_ms)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;

    /* 阻塞发送；超时来源 = HAL_GetTick()（bsp_system 接管的 DWT 毫秒 tick） */
    if (HAL_UART_Transmit(&s_ch[idx].hdl, (uint8_t *)data, size, timeout_ms) != HAL_OK)
        return ERR_TIMEOUT;

    return ERR_OK;
}

int bsp_uart_recv(uint8_t idx, uint8_t *data, uint16_t size,
                  uint32_t timeout_ms)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0U) return ERR_OK;

    /* 阻塞接收；超时来源 = HAL_GetTick()（bsp_system 接管的 DWT 毫秒 tick） */
    if (HAL_UART_Receive(&s_ch[idx].hdl, data, size, timeout_ms) != HAL_OK)
        return ERR_TIMEOUT;

    return ERR_OK;
}

/* ================================================================
 *  串口中断处理（中断入口按项目惯例定义在 bsp 模块内）
 * ================================================================ */

/* 中断内分发：把收到的一段字节交给通道已注册的回调 */
static void uart_rx_dispatch(uint8_t idx, const uint8_t *data, uint16_t len)
{
    if (s_ch[idx].rx_hook) {
        s_ch[idx].rx_hook(s_ch[idx].rx_arg, data, len);
    }
}

void USART1_IRQHandler(void)
{
    UART_HandleTypeDef *hdl = &s_ch[BOARD_LOG_0_UART_IDX].hdl;

    /* HAL 只负责已知收发流程：本工程走自定义回调，无 pending 接收时它什么都不做 */
    HAL_UART_IRQHandler(hdl);

    /* 自行取走 RXNE 字节（读 DR 即清 RXNE；F4 未开 FIFO，一次中断对应一字节） */
    if ((hdl->Instance->SR & USART_SR_RXNE) != 0u) {
        uint8_t byte = (uint8_t)(hdl->Instance->DR & 0xFFu);
        uart_rx_dispatch(BOARD_LOG_0_UART_IDX, &byte, 1u);
    }

    /* ORE 清除：读 SR 再读 DR（兜住"溢出但无 RXNE"的情形，避免中断反复触发） */
    if ((hdl->Instance->SR & USART_SR_ORE) != 0u) {
        (void)hdl->Instance->SR;
        (void)hdl->Instance->DR;
    }
}
