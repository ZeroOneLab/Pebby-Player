/**
 * @file    bsp_pwm.c
 * @brief   BSP 层 PWM 实现（STM32F103 / 标准外设库）—— 多通道硬件定时器 PWM
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑通道号绑定到具体定时器 / 引脚。
 * 上层只感知逻辑通道号（如 BOARD_LED_0_PWM_IDX），不感知 TIM 硬件细节。
 *
 * 配置语义：表内配置目标频率 freq_hz 与占空比分辨率 arr（满量程 = arr+1），
 *   psc 由定时器时钟自动推导（psc = tim_clk/((arr+1)*freq) - 1），改主频无需改表。
 *   定时器时钟经 RCC_GetClocksFreq 取真实值，TIM1/8 走 APB2、TIM2~4 走 APB1×2。
 *   set_duty 直接写 CCR（duty 即计数值）。
 *   DMA 脉冲序列模式按通道声明（dma_ch 非空），非 DMA 通道调用返回 ERR_NOT_SUPPORT。
 *
 * 极性说明：on_level 决定 TIM_OCPolarity（1=High 0=Low）；
 *   set_duty 的 duty 即 CCR 计数值（0 ~ arr+1，满量程=arr+1），
 *   上层（dout_pwm 等）按满量程换算占空比，无需感知极性。
 */

#include "bsp_pwm.h"

#include "common.h"
#include "error_code.h"
#include "board_config.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_tim.h"
#include "stm32f10x_dma.h"
#include "misc.h"

/* ================================================================
 *  通道配置表（逻辑索引 → 硬件定时器 / 引脚 / 极性 + 分频系数 + 运行时状态）
 *  硬件绑定与分频系数（psc/arr）集中在本表：改配置只改本表；
 *  实际频率由分频系数与主频推导，不存频率值。表含运行时状态，存放于 RAM。
 * ================================================================ */

typedef struct {
    TIM_TypeDef  *tim;      /**< 定时器指针                          */
    uint16_t      tim_ch;   /**< TIM_Channel_x                       */
    GPIO_TypeDef *port;     /**< 输出引脚端口                        */
    uint16_t      pin;      /**< 输出引脚掩码                        */
    uint32_t      remap;    /**< GPIO 重映射（0=默认复用，无需重映射） */
    uint32_t      freq_hz;  /**< 目标频率（Hz），psc 由定时器时钟推导  */
    uint32_t      arr;      /**< 占空比分辨率（满量程 = arr+1）        */
    uint8_t       on_level; /**< 有效电平（硬件决定）：1=高有效 0=低有效 */
    /* ── DMA 脉冲序列模式（dma_ch=NULL 表示该通道不支持 DMA） ── */
    DMA_Channel_TypeDef *dma_ch;  /**< DMA 通道（如 DMA1_Channel2）   */
    /* ── 运行时状态 ── */
    uint16_t      duty;     /**< 当前占空比（0 ~ arr+1）              */
    volatile uint8_t busy;  /**< DMA 发送忙标志                       */
    void (*done_cb)(void *arg); /**< DMA 完成回调（ISR 上下文）       */
    void          *done_arg;    /**< DMA 完成回调参数                 */
} pwm_ch_t;

static pwm_ch_t s_ch[] = {
    [BOARD_LED_0_PWM_IDX] = {
        .tim = TIM2, .tim_ch = TIM_Channel_2,
        .port = GPIOA, .pin = GPIO_Pin_1, .remap = 0, 
        .freq_hz = 20000u, .arr = 3599u, .on_level = 1,   
        .duty = 0, .busy = 0,
    },
    [BOARD_WS2812_0_PWM_CH] = {
        .tim = TIM1, .tim_ch = TIM_Channel_1,
        .port = GPIOA, .pin = GPIO_Pin_8,
        .remap = 0, .on_level = 1,
        .freq_hz = 800000u, .arr = 89u,
        .dma_ch = DMA1_Channel2,
        .duty = 0, .busy = 0,
    },
};

#define PWM_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/** 使能 GPIO 端口时钟（F1 所有 GPIO 均在 APB2，按端口穷举） */
static void bsp_pwm_gpio_clock_enable(GPIO_TypeDef *port)
{
    if      (port == GPIOA) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
    else if (port == GPIOB) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    else if (port == GPIOC) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    else if (port == GPIOD) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD, ENABLE);
    else if (port == GPIOE) RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOE, ENABLE);
}

/** 使能定时器时钟（TIM1/8 在 APB2，TIM2~4 在 APB1，按定时器穷举） */
static void bsp_pwm_tim_clock_enable(TIM_TypeDef *tim)
{
    if      (tim == TIM1) RCC_APB2PeriphClockCmd(RCC_APB2Periph_TIM1, ENABLE);
    else if (tim == TIM2) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    else if (tim == TIM3) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    else if (tim == TIM4) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM4, ENABLE);
}

/** 使能 DMA 时钟（F1 定时器 PWM 的 DMA 请求均在 DMA1） */
static void bsp_pwm_dma_clock_enable(DMA_Channel_TypeDef *ch)
{
    if (ch) RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);
}

/** 返回定时器计数时钟：TIM1/8 在 APB2，TIM2~4 在 APB1；APB 分频≠1 时定时器时钟 = PCLK×2 */
static uint32_t bsp_pwm_tim_clock_hz(TIM_TypeDef *tim)
{
    RCC_ClocksTypeDef clk;

    RCC_GetClocksFreq(&clk);

    if (tim == TIM1 || tim == TIM8) {
        return (clk.PCLK2_Frequency == clk.SYSCLK_Frequency)
               ? clk.PCLK2_Frequency : (clk.PCLK2_Frequency << 1);
    }
    return (clk.PCLK1_Frequency == clk.SYSCLK_Frequency)
           ? clk.PCLK1_Frequency : (clk.PCLK1_Frequency << 1);
}

/** 由目标频率 + 占空比分辨率反推预分频 psc（目标不可达返回 ERR_RANGE） */
static int bsp_pwm_calc_psc(uint32_t tim_clk, uint32_t arr, uint32_t freq_hz, uint32_t *psc)
{
    uint64_t div = (uint64_t)(arr + 1u) * freq_hz;

    if (div == 0 || (uint64_t)tim_clk < div) return ERR_RANGE;
    *psc = (uint32_t)((uint64_t)tim_clk / div) - 1u;
    return ERR_OK;
}

/** 判断是否为高级定时器（需 MOE 主输出使能）：TIM1/TIM8 */
static uint8_t bsp_pwm_is_adv(TIM_TypeDef *tim)
{
    return (tim == TIM1 || tim == TIM8) ? 1 : 0;
}

static void pwm_set_ccr(TIM_TypeDef *tim, uint16_t ch, uint32_t ccr)
{
    switch (ch) {
        case TIM_Channel_1: tim->CCR1 = ccr; break;
        case TIM_Channel_2: tim->CCR2 = ccr; break;
        case TIM_Channel_3: tim->CCR3 = ccr; break;
        case TIM_Channel_4: tim->CCR4 = ccr; break;
        default:            break;
    }
}

/** 按通道初始化 OC（PWM1 模式 + 使能输出 + CCR 预装载 + 极性） */
static void pwm_oc_init(TIM_TypeDef *tim, uint16_t ch, TIM_OCInitTypeDef *oc)
{
    switch (ch) {
        case TIM_Channel_1:
            TIM_OC1Init(tim, oc);
            TIM_OC1PreloadConfig(tim, TIM_OCPreload_Enable);
            break;
        case TIM_Channel_2:
            TIM_OC2Init(tim, oc);
            TIM_OC2PreloadConfig(tim, TIM_OCPreload_Enable);
            break;
        case TIM_Channel_3:
            TIM_OC3Init(tim, oc);
            TIM_OC3PreloadConfig(tim, TIM_OCPreload_Enable);
            break;
        case TIM_Channel_4:
            TIM_OC4Init(tim, oc);
            TIM_OC4PreloadConfig(tim, TIM_OCPreload_Enable);
            break;
        default: break;
    }
}

/** 返回通道 CCR 寄存器指针（DMA 外设地址用；F1 的 CCR 为 16 位） */
static volatile uint16_t *pwm_ccr_ptr(TIM_TypeDef *tim, uint16_t ch)
{
    switch (ch) {
        case TIM_Channel_1: return &tim->CCR1;
        case TIM_Channel_2: return &tim->CCR2;
        case TIM_Channel_3: return &tim->CCR3;
        case TIM_Channel_4: return &tim->CCR4;
        default:            return NULL;
    }
}

/** DMA 通道序号（0-based，用于 IFCR 位映射） */
static uint8_t pwm_dma_ch_index(DMA_Channel_TypeDef *ch)
{
    return (uint8_t)(((uint32_t)ch - (uint32_t)DMA1_Channel1) / 0x14u);
}

/** 清除指定 DMA 通道的 GIF/TC/HT/TE 标志 */
static void pwm_dma_clear_flags(DMA_Channel_TypeDef *ch)
{
    DMA1->IFCR = 0x0Fu << (4u * pwm_dma_ch_index(ch));
}

/** 返回通道对应的定时器 DMA 请求位（TIM_DMA_CCx） */
static uint16_t pwm_dma_cc(uint16_t ch)
{
    switch (ch) {
        case TIM_Channel_1: return TIM_DMA_CC1;
        case TIM_Channel_2: return TIM_DMA_CC2;
        case TIM_Channel_3: return TIM_DMA_CC3;
        case TIM_Channel_4: return TIM_DMA_CC4;
        default:            return 0;
    }
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_pwm_init(uint8_t idx)
{
    if (idx >= PWM_CH_MAX || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    /* ── 时钟：GPIO 端口 + 定时器（按端口/定时器枚举） ── */
    bsp_pwm_gpio_clock_enable(s_ch[idx].port);
    bsp_pwm_tim_clock_enable(s_ch[idx].tim);

    /* ── 复用重映射（默认复用通道通常为 0，无需处理） ── */
    if (s_ch[idx].remap) GPIO_PinRemapConfig(s_ch[idx].remap, ENABLE);

    /* ── GPIO：复用推挽输出 ── */
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = s_ch[idx].pin;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    GPIO_Init(s_ch[idx].port, &gpio);

    /* ── 定时器时基：psc 由目标频率 + arr 按定时器时钟推导 ── */
    uint32_t psc;
    int ret = bsp_pwm_calc_psc(bsp_pwm_tim_clock_hz(s_ch[idx].tim),
                               s_ch[idx].arr, s_ch[idx].freq_hz, &psc);
    if (ret != ERR_OK) return ret;

    TIM_TimeBaseInitTypeDef tb;
    tb.TIM_Prescaler         = psc;
    tb.TIM_CounterMode       = TIM_CounterMode_Up;
    tb.TIM_Period            = s_ch[idx].arr;
    tb.TIM_ClockDivision     = TIM_CKD_DIV1;
    tb.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(s_ch[idx].tim, &tb);

    /* ── OC：PWM1 模式，极性随 on_level（硬件决定），初始占空比 0 ── */
    TIM_OCInitTypeDef oc;
    oc.TIM_OCMode       = TIM_OCMode_PWM1;
    oc.TIM_OutputState  = TIM_OutputState_Enable;
    oc.TIM_OutputNState = TIM_OutputNState_Disable;
    oc.TIM_Pulse        = 0;
    oc.TIM_OCPolarity   = (s_ch[idx].on_level) ? TIM_OCPolarity_High
                                               : TIM_OCPolarity_Low;
    oc.TIM_OCNPolarity  = TIM_OCNPolarity_High;
    oc.TIM_OCIdleState  = TIM_OCIdleState_Reset;
    oc.TIM_OCNIdleState = TIM_OCNIdleState_Reset;
    pwm_oc_init(s_ch[idx].tim, s_ch[idx].tim_ch, &oc);

    /* ── DMA 时钟（DMA 脉冲模式通道） ── */
    bsp_pwm_dma_clock_enable(s_ch[idx].dma_ch);

    s_ch[idx].duty    = 0;
    s_ch[idx].busy    = 0;
    s_ch[idx].done_cb = NULL;

    return ERR_OK;
}

int bsp_pwm_start(uint8_t idx)
{
    if (idx >= PWM_CH_MAX || s_ch[idx].tim == NULL) return ERR_PARAM;

    TIM_Cmd(s_ch[idx].tim, ENABLE);
    if (bsp_pwm_is_adv(s_ch[idx].tim)) TIM_CtrlPWMOutputs(s_ch[idx].tim, ENABLE);   /* 高级定时器 MOE */
    return ERR_OK;
}

int bsp_pwm_stop(uint8_t idx)
{
    if (idx >= PWM_CH_MAX || s_ch[idx].tim == NULL) return ERR_PARAM;

    TIM_TypeDef *tim = s_ch[idx].tim;

    /* 停表前先把占空比置 0 并强制装载：CCR 有预装载，若直接停计数则不再产生
       更新事件，输出会冻结在上一相位（满占空比时表现为一直高电平，关不掉） */
    pwm_set_ccr(tim, s_ch[idx].tim_ch, 0);
    TIM_GenerateEvent(tim, TIM_EventSource_Update);
    s_ch[idx].duty = 0;

    if (bsp_pwm_is_adv(tim)) TIM_CtrlPWMOutputs(tim, DISABLE);
    TIM_Cmd(tim, DISABLE);
    return ERR_OK;
}

int bsp_pwm_set_duty(uint8_t idx, uint16_t duty)
{
    if (idx >= PWM_CH_MAX || s_ch[idx].tim == NULL ||
        duty > (uint16_t)s_ch[idx].arr + 1)
        return ERR_PARAM;

    /* 满量程 = arr+1，duty 即 CCR 计数值（直接写入） */
    pwm_set_ccr(s_ch[idx].tim, s_ch[idx].tim_ch, duty);
    s_ch[idx].duty = duty;
    return ERR_OK;
}

int bsp_pwm_get_duty(uint8_t idx, uint16_t *duty)
{
    if (idx >= PWM_CH_MAX || !duty || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    *duty = s_ch[idx].duty;
    return ERR_OK;
}

int bsp_pwm_get_duty_max(uint8_t idx, uint16_t *duty_max)
{
    if (idx >= PWM_CH_MAX || !duty_max || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    /* 满量程 = arr+1（表内配置，通道级固定） */
    *duty_max = (uint16_t)s_ch[idx].arr + 1;
    return ERR_OK;
}

int bsp_pwm_get_on_level(uint8_t idx, uint8_t *out_level)
{
    if (idx >= PWM_CH_MAX || !out_level || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    *out_level = s_ch[idx].on_level;
    return ERR_OK;
}

int bsp_pwm_dma_start(uint8_t idx, const uint8_t *pulses, uint16_t len,
                      void (*done_cb)(void *arg), void *arg)
{
    if (idx >= PWM_CH_MAX || s_ch[idx].tim == NULL || !pulses || len == 0)
        return ERR_PARAM;
    if (s_ch[idx].dma_ch == NULL)
        return ERR_NOT_SUPPORT;
    if (s_ch[idx].busy)
        return ERR_BUSY;

    DMA_Cmd(s_ch[idx].dma_ch, DISABLE);

    /* ── DMA：内存(脉冲值 uint8) → 外设(CCR 半字)，单次传输 ── */
    DMA_InitTypeDef dma;
    dma.DMA_PeripheralBaseAddr = (uint32_t)pwm_ccr_ptr(s_ch[idx].tim, s_ch[idx].tim_ch);
    dma.DMA_MemoryBaseAddr     = (uint32_t)pulses;
    dma.DMA_BufferSize         = len;
    dma.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    dma.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    dma.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord; /* CCR 16bit */
    dma.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;         /* 脉冲值 uint8 */
    dma.DMA_Mode               = DMA_Mode_Normal;
    dma.DMA_Priority           = DMA_Priority_Medium;
    dma.DMA_DIR                = DMA_DIR_PeripheralDST;      /* 内存→外设 */
    dma.DMA_M2M                = DMA_M2M_Disable;   /* 内存→外设 */
    DMA_Init(s_ch[idx].dma_ch, &dma);

    pwm_dma_clear_flags(s_ch[idx].dma_ch);

    s_ch[idx].busy     = 1;
    s_ch[idx].done_cb  = done_cb;
    s_ch[idx].done_arg = arg;

    /* ── DMA 传输完成中断 + NVIC（中断号由 DMA 通道序号推导） ── */
    DMA_ITConfig(s_ch[idx].dma_ch, DMA_IT_TC, ENABLE);
    NVIC_InitTypeDef nvic;
    nvic.NVIC_IRQChannel                   = (uint8_t)(DMA1_Channel1_IRQn + pwm_dma_ch_index(s_ch[idx].dma_ch));
    nvic.NVIC_IRQChannelPreemptionPriority = 10;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    /* ── 使能定时器 DMA 请求，再启 DMA 与定时器（首周期低电平为帧前导） ── */
    TIM_DMACmd(s_ch[idx].tim, pwm_dma_cc(s_ch[idx].tim_ch), ENABLE);
    DMA_Cmd(s_ch[idx].dma_ch, ENABLE);
    TIM_Cmd(s_ch[idx].tim, ENABLE);
    if (bsp_pwm_is_adv(s_ch[idx].tim)) TIM_CtrlPWMOutputs(s_ch[idx].tim, ENABLE);  /* 高级定时器 MOE */

    return ERR_OK;
}

/* DMA1_Channel2 传输完成中断（TIM1_CH1 脉冲模式；完成经回调通知驱动） */
void DMA1_Channel2_IRQHandler(void)
{
    pwm_ch_t *ch = &s_ch[BOARD_WS2812_0_PWM_CH];

    /* 仅传输完成才算这一帧发完（本中断源固定为 DMA1_Channel2） */
    if (DMA_GetITStatus(DMA1_IT_TC2) == RESET)
        return;

    pwm_dma_clear_flags(ch->dma_ch);
    if (ch->busy) {
        ch->busy = 0;
        if (ch->done_cb)
            ch->done_cb(ch->done_arg);
    }
}
