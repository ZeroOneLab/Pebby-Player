/**
 * @file    bsp_uart.c
 * @brief   BSP 层 UART 实现（STM32F401RE / HAL）—— 多通道收发
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体 USART / 引脚 / 波特率。
 * 上层只感知逻辑通道号（如 BOARD_LOG_0_UART_IDX），不感知硬件细节。
 *
 * 接收模型：默认轮询（bsp_uart_recv 阻塞等 RXNE）；需要中断逐字节消费的通道
 * 经 bsp_uart_set_rx_hook() 注册回调，BSP 仅在注册回调后使能该通道 RXNE 中断。
 * 中断入口（USARTx_IRQHandler）按项目惯例定义在本文件。
 */

#include "bsp_uart.h"

#include "board_config.h"
#include "bsp_clock.h"
#include "error_code.h"
#include "os_svc.h"

#include "stm32f4xx_hal.h"

/* ================================================================
 *  通道配置表（逻辑通道 → 硬件 USART / 引脚 / 复用号 / 波特率）
 *  本表定义硬件绑定与通道级配置，初始化时应用配置。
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
    os_mutex_handle_t   tx_lock;  /**< 任务阶段共享的发送互斥锁         */
    /* ── 运行时状态（回调/参数与 ISR 共享，声明 volatile） ── */
    bsp_uart_rx_hook_t volatile rx_hook;  /**< 接收回调（NULL=轮询消费）    */
    void *volatile               rx_arg;  /**< 接收回调参数                 */
    volatile uint8_t             inited;  /**< 已初始化（中断使能切换判断） */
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

/* 由初始化失败或持有发送锁的关闭路径调用。启动时尚无发送任务。 */
static void uart_power_off(uart_ch_t *ch)
{
    GPIO_InitTypeDef gpio = {0};
    IRQn_Type irq = bsp_uart_irqn(ch->usart);
    HAL_NVIC_DisableIRQ(irq);
    ch->inited = 0u;
    ch->rx_hook = NULL;
    ch->rx_arg = NULL;
    if (ch->usart == USART1) {
        __HAL_RCC_USART1_FORCE_RESET();
        __HAL_RCC_USART1_RELEASE_RESET();
        __HAL_RCC_USART1_CLK_DISABLE();
    } else if (ch->usart == USART2) {
        __HAL_RCC_USART2_FORCE_RESET();
        __HAL_RCC_USART2_RELEASE_RESET();
        __HAL_RCC_USART2_CLK_DISABLE();
    } else if (ch->usart == USART6) {
        __HAL_RCC_USART6_FORCE_RESET();
        __HAL_RCC_USART6_RELEASE_RESET();
        __HAL_RCC_USART6_CLK_DISABLE();
    }
    HAL_NVIC_ClearPendingIRQ(irq);
    __HAL_UART_RESET_HANDLE_STATE(&ch->hdl);
    /* GPIO 端口由其他外设共享，只释放该通道的两个引脚。 */
    bsp_uart_gpio_clock_enable(ch->tx_port);
    bsp_uart_gpio_clock_enable(ch->rx_port);
    gpio.Mode = GPIO_MODE_ANALOG;
    gpio.Pull = GPIO_NOPULL;
    gpio.Pin = ch->tx_pin;
    HAL_GPIO_Init(ch->tx_port, &gpio);
    gpio.Pin = ch->rx_pin;
    HAL_GPIO_Init(ch->rx_port, &gpio);
}

/* ================================================================
 *  公开 API
 * ================================================================ */

uint8_t bsp_uart_is_enabled(uint8_t idx)
{
    return idx < UART_CH_MAX && s_ch[idx].inited;
}

int bsp_uart_deinit(uint8_t idx)
{
    if (idx >= UART_CH_MAX || !s_ch[idx].usart) return ERR_PARAM;
    uart_ch_t *ch = &s_ch[idx];
    if (ch->tx_lock) {
        int rc = os_svc_mutex_lock(ch->tx_lock, OS_WAIT_FOREVER);
        if (rc != ERR_OK) return rc;
    }
    uart_power_off(ch);
    /* 保留锁，避免删除仍有发送任务等待的对象。 */
    if (ch->tx_lock) (void)os_svc_mutex_unlock(ch->tx_lock);
    return ERR_OK;
}

/* 仅在用户首次开启调试时分配发送锁。 */
int bsp_uart_init(uint8_t idx)
{
    if (idx >= UART_CH_MAX || s_ch[idx].baud == 0 || s_ch[idx].usart == NULL)
        return ERR_PARAM;

    if (s_ch[idx].inited) return ERR_OK;
    if (!s_ch[idx].tx_lock) s_ch[idx].tx_lock = os_svc_mutex_create();
    if (!s_ch[idx].tx_lock) return ERR_NO_MEM;

    /* ── 时钟：GPIO 端口 + USART 外设（按端口/外设穷举）── */
    bsp_uart_gpio_clock_enable(s_ch[idx].tx_port);
    bsp_uart_gpio_clock_enable(s_ch[idx].rx_port);
    /* 升频和 USART1 开钟必须连续，避免音频空闲任务在其间降频。 */
    os_svc_enter_critical();
    bsp_clock_set_idle(0u);
    bsp_uart_clock_enable(s_ch[idx].usart);
    os_svc_exit_critical();

    /* ── GPIO：TX / RX 均为复用推挽，复用功能号由表给出（F4 引脚复用靠 AFR）── */
    GPIO_InitTypeDef gpio;
    gpio.Mode      = GPIO_MODE_AF_PP;
    gpio.Pull      = GPIO_NOPULL;
    gpio.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;

    gpio.Pin       = s_ch[idx].tx_pin;
    gpio.Alternate = s_ch[idx].tx_af;
    HAL_GPIO_Init(s_ch[idx].tx_port, &gpio);

    /* 调试线拔下时令 RX 保持空闲电平，避免浮空误触发中断。 */
    gpio.Pull      = GPIO_PULLUP;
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
    if (HAL_UART_Init(&s_ch[idx].hdl) != HAL_OK) {
        uart_power_off(&s_ch[idx]);
        return ERR_FAIL;
    }

    /* ── NVIC：RXNE 中断（优先级 10，落在 FreeRTOS"安全区"5~15，可安全调用 ISR API）── */
    HAL_NVIC_SetPriority(bsp_uart_irqn(s_ch[idx].usart), 10, 0);
    HAL_NVIC_EnableIRQ(bsp_uart_irqn(s_ch[idx].usart));

    /* 有接收回调才使能 RXNE 中断；无回调 = 留给 bsp_uart_recv 轮询消费 */
    if (s_ch[idx].rx_hook)
        __HAL_UART_ENABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);

    s_ch[idx].inited = 1u;
    return ERR_OK;
}

/* 注册 / 注销通道接收回调（仅中断消费通道需要；未注册的通道走轮询接收） */
int bsp_uart_set_rx_hook(uint8_t idx, bsp_uart_rx_hook_t hook, void *arg)
{
    if (idx >= UART_CH_MAX || s_ch[idx].usart == NULL) return ERR_PARAM;

    /* hook/arg 成对更新，避免 ISR 看到“新 hook + 旧 arg”。 */
    uint32_t saved = __get_PRIMASK();
    __disable_irq();
    s_ch[idx].rx_hook = hook;
    s_ch[idx].rx_arg  = arg;

    /* 已初始化则立即切换中断使能；未初始化由 init 按钩子状态处理 */
    if (s_ch[idx].inited) {
        if (hook)
            __HAL_UART_ENABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);
        else
            __HAL_UART_DISABLE_IT(&s_ch[idx].hdl, UART_IT_RXNE);
    }
    __set_PRIMASK(saved);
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
    uint32_t start;
    uint32_t elapsed;
    HAL_StatusTypeDef status;

    if (idx >= UART_CH_MAX || !s_ch[idx].usart || !data) return ERR_PARAM;
    if (size == 0u) return ERR_OK;
    if (!s_ch[idx].inited) return ERR_NOT_READY;
    if (!s_ch[idx].tx_lock) return ERR_NO_MEM;
    if (__get_IPSR() != 0u) return ERR_WRONG_CONTEXT;

    start = HAL_GetTick();
    if (os_svc_mutex_lock(s_ch[idx].tx_lock,
                          timeout_ms == HAL_MAX_DELAY ? OS_WAIT_FOREVER : timeout_ms) != ERR_OK)
        return ERR_TIMEOUT;

    /* 等待 TX 锁期间菜单可能关闭了串口。 */
    if (!s_ch[idx].inited) {
        (void)os_svc_mutex_unlock(s_ch[idx].tx_lock);
        return ERR_NOT_READY;
    }
    elapsed = HAL_GetTick() - start;
    if (timeout_ms != HAL_MAX_DELAY) {
        if (elapsed > timeout_ms || (timeout_ms != 0u && elapsed == timeout_ms)) {
            (void)os_svc_mutex_unlock(s_ch[idx].tx_lock);
            return ERR_TIMEOUT;
        }
        timeout_ms -= elapsed;
    }

    status = HAL_UART_Transmit(&s_ch[idx].hdl, (uint8_t *)data, size, timeout_ms);
    (void)os_svc_mutex_unlock(s_ch[idx].tx_lock);

    switch (status) {
    case HAL_OK:      return ERR_OK;
    case HAL_TIMEOUT: return ERR_TIMEOUT;
    case HAL_BUSY:    return ERR_BUSY;
    default:          return ERR_IO;
    }
}

int bsp_uart_recv(uint8_t idx, uint8_t *data, uint16_t size,
                  uint32_t timeout_ms)
{
    HAL_StatusTypeDef status;

    if (idx >= UART_CH_MAX || !s_ch[idx].usart) return ERR_PARAM;
    if (data == NULL) return ERR_PARAM;
    if (size == 0u) return ERR_OK;
    if (!s_ch[idx].inited) return ERR_NOT_READY;
    if (__get_IPSR() != 0u) return ERR_WRONG_CONTEXT;
    if (s_ch[idx].rx_hook) return ERR_BUSY;

    /* 阻塞接收；超时来源 = HAL_GetTick()（bsp_system 接管的 DWT 毫秒 tick） */
    status = HAL_UART_Receive(&s_ch[idx].hdl, data, size, timeout_ms);
    switch (status) {
    case HAL_OK:      return ERR_OK;
    case HAL_TIMEOUT: return ERR_TIMEOUT;
    case HAL_BUSY:    return ERR_BUSY;
    default:          return ERR_IO;
    }
}

/* 无 os_svc/HAL 锁和中断时基依赖；每次硬件标志等待有固定次数上限。 */
int bsp_uart_send_raw(uint8_t idx, const uint8_t *data, uint16_t size)
{
    USART_TypeDef *uart;
    uint32_t polls;
    uint16_t i;

    if (idx >= UART_CH_MAX || !s_ch[idx].usart || !data) return ERR_PARAM;
    if (size == 0u) return ERR_OK;
    if (!s_ch[idx].inited) return ERR_NOT_READY;
    uart = s_ch[idx].usart;
    if ((uart->CR1 & (USART_CR1_UE | USART_CR1_TE)) != (USART_CR1_UE | USART_CR1_TE))
        return ERR_NOT_READY;

    for (i = 0u; i < size; i++) {
        polls = 100000u;
        while ((uart->SR & USART_SR_TXE) == 0u) {
            if (--polls == 0u) return ERR_TIMEOUT;
        }
        uart->DR = data[i];
    }
    polls = 100000u;
    while ((uart->SR & USART_SR_TC) == 0u) {
        if (--polls == 0u) return ERR_TIMEOUT;
    }
    return ERR_OK;
}

/* ================================================================
 *  串口中断处理（中断入口按项目惯例定义在 bsp 模块内）
 * ================================================================ */

/* 中断内分发：把收到的一段字节交给通道已注册的回调 */
static void uart_rx_dispatch(uint8_t idx, const uint8_t *data, uint16_t len)
{
    bsp_uart_rx_hook_t hook = s_ch[idx].rx_hook;
    void *arg = s_ch[idx].rx_arg;

    if (hook) {
        hook(arg, data, len);
    }
}

void USART1_IRQHandler(void)
{
    USART_TypeDef *uart = s_ch[BOARD_LOG_0_UART_IDX].usart;
    uint32_t status = uart->SR;

    /* 本通道使用自定义 RXNE 模型；SR 后读 DR 同时清除接收和错误标志。 */
    if ((status & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE |
                   USART_SR_NE | USART_SR_PE)) != 0u) {
        uint8_t byte = (uint8_t)(uart->DR & 0xFFu);

        /* 帧错/噪声/校验错的字节不交给协议；ORE 只清标志，不交付数据。 */
        if ((status & USART_SR_RXNE) != 0u &&
            (status & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) == 0u &&
            (uart->CR1 & USART_CR1_RXNEIE) != 0u)
            uart_rx_dispatch(BOARD_LOG_0_UART_IDX, &byte, 1u);
    }
}
