/**
 * @file    bsp_tim.c
 * @brief   BSP 层 TIM 实现（STM32F103 / 标准外设库）—— 多通道通用定时器
 *
 * 通道配置表 s_ch[] 是本文件核心：将逻辑索引绑定到具体的硬件定时器。
 * 上层只感知逻辑通道号，不感知 TIM 硬件细节。
 *
 * 更新中断模型：默认不使能；需要更新中断的通道经 bsp_tim_set_irq_hook()
 * 注册回调，BSP 仅在注册回调后使能该通道更新中断。
 */

#include "bsp_tim.h"

#include "board_config.h"
#include "common.h"
#include "error_code.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_tim.h"
#include "misc.h"     

/* ================================================================
 *  通道配置表（逻辑索引 → 硬件定时器 / 默认参数）
 *
 *  所有通道相关事实集中在此：改配置只改本表，再重新调用 bsp_tim_init()
 *  即可生效。
 *  时钟使能 / 中断号属死的硬件事实，由文件内 helper 按定时器穷举，不入表；
 *  表含运行时状态（中断回调），存放于 RAM。
 * ================================================================ */

typedef struct {
    TIM_TypeDef *tim;      /**< 硬件定时器指针                */
    uint32_t     freq_hz;  /**< 目标频率（Hz），psc 自动推导   */
    uint32_t     arr;      /**< 自动重载值（ARR，周期计数）    */
    /* ── 运行时状态（回调/参数与 ISR 共享，声明 volatile） ── */
    bsp_tim_irq_hook_t volatile irq_hook;  /**< 更新中断回调（NULL=未注册）  */
    void *volatile              irq_arg;   /**< 更新中断回调参数             */
    uint8_t                     inited;    /**< 已初始化（中断使能切换判断） */
} tim_ch_t;

static tim_ch_t s_ch[] = {
    0
};

#define TIM_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  内部辅助
 * ================================================================ */

/* 使能定时器时钟：TIM1/8 在 APB2，TIM2~7 在 APB1 */
static void bsp_tim_clock_enable(TIM_TypeDef *tim)
{
    if      (tim == TIM1) RCC_APB2PeriphClockCmd(RCC_APB2Periph_TIM1, ENABLE);
    else if (tim == TIM2) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE);
    else if (tim == TIM3) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    else if (tim == TIM4) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM4, ENABLE);
    else if (tim == TIM5) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM5, ENABLE);
    else if (tim == TIM6) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM6, ENABLE);
    else if (tim == TIM7) RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM7, ENABLE);
}

/* 返回定时器更新中断号：按定时器穷举映射 */
static IRQn_Type bsp_tim_irqn(TIM_TypeDef *tim)
{
    if      (tim == TIM2) return TIM2_IRQn;
    else if (tim == TIM3) return TIM3_IRQn;
    else if (tim == TIM4) return TIM4_IRQn;
    else if (tim == TIM5) return TIM5_IRQn;
    else if (tim == TIM6) return TIM6_IRQn;
    else if (tim == TIM7) return TIM7_IRQn;
    return TIM1_UP_IRQn;
}

/* 返回定时器计数时钟：TIM1/8 在 APB2，TIM2~4 在 APB1；APB 分频≠1 时 = PCLK×2 */
static uint32_t bsp_tim_clock_hz(TIM_TypeDef *tim)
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

/* 由目标频率 + arr 反推预分频 psc（目标不可达返回 ERR_RANGE） */
static int bsp_tim_calc_psc(uint32_t tim_clk, uint32_t arr, uint32_t freq_hz, uint32_t *psc)
{
    uint64_t div = (uint64_t)(arr + 1u) * freq_hz;

    if (div == 0 || (uint64_t)tim_clk < div) return ERR_RANGE;
    *psc = (uint32_t)((uint64_t)tim_clk / div) - 1u;
    return ERR_OK;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_tim_init(uint8_t idx)
{
    if (idx >= TIM_CH_MAX || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    /* ── 时钟（按定时器穷举：TIM1/8 在 APB2，TIM2~7 在 APB1） ── */
    bsp_tim_clock_enable(s_ch[idx].tim);

    /* ── PSC 由目标频率 + arr 推导，写入影子寄存器（UG 强制加载） ── */
    uint32_t psc;
    int ret = bsp_tim_calc_psc(bsp_tim_clock_hz(s_ch[idx].tim),
                               s_ch[idx].arr, s_ch[idx].freq_hz, &psc);
    if (ret != ERR_OK) return ret;

    s_ch[idx].tim->PSC = psc;
    s_ch[idx].tim->ARR = s_ch[idx].arr;
    s_ch[idx].tim->EGR = TIM_EGR_UG;      /* 加载 PSC/ARR 到影子寄存器 */
    s_ch[idx].tim->SR  = 0;               /* 清 UG 产生的更新标志       */
    s_ch[idx].tim->CNT = 0;

    /* ── NVIC：更新中断（优先级 10，≥5 可安全调用 FreeRTOS ISR API）── */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);   /* 幂等，与 FreeRTOS 一致 */
    NVIC_InitTypeDef nvic;
    nvic.NVIC_IRQChannel                   = (uint8_t)bsp_tim_irqn(s_ch[idx].tim);
    nvic.NVIC_IRQChannelPreemptionPriority = 10;
    nvic.NVIC_IRQChannelSubPriority        = 0;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    /* 注册回调才使能更新中断；未注册通道不产生中断 */
    TIM_ITConfig(s_ch[idx].tim, TIM_IT_Update,
                 s_ch[idx].irq_hook ? ENABLE : DISABLE);

    s_ch[idx].inited = 1;
    s_ch[idx].tim->CR1 |= TIM_CR1_CEN;   /* 启动计数 */

    return ERR_OK;
}

int bsp_tim_set_psc_arr(uint8_t idx, uint32_t psc, uint32_t arr)
{
    if (idx >= TIM_CH_MAX || s_ch[idx].tim == NULL)
        return ERR_PARAM;

    TIM_TypeDef *tim = s_ch[idx].tim;

    /* 运行期改参数：写 PSC/ARR 后强制加载影子寄存器（定时器保持运行） */
    tim->PSC = psc;
    tim->ARR = arr;
    tim->EGR = TIM_EGR_UG;
    tim->SR  = 0;
    return ERR_OK;
}

int bsp_tim_get_cnt(uint8_t idx, uint32_t *out_cnt)
{
    if (idx >= TIM_CH_MAX || s_ch[idx].tim == NULL) return ERR_PARAM;
    if (out_cnt == NULL) return ERR_PARAM;

    *out_cnt = (uint32_t)s_ch[idx].tim->CNT;
    return ERR_OK;
}

/* 注册 / 注销通道更新中断回调（未注册回调的通道不产生中断） */
int bsp_tim_set_irq_hook(uint8_t idx, bsp_tim_irq_hook_t hook, void *arg)
{
    if (idx >= TIM_CH_MAX || s_ch[idx].tim == NULL) return ERR_PARAM;

    s_ch[idx].irq_hook = hook;
    s_ch[idx].irq_arg  = arg;

    /* 已初始化则立即切换中断使能；未初始化由 init 按钩子状态处理 */
    if (s_ch[idx].inited) {
        TIM_ITConfig(s_ch[idx].tim, TIM_IT_Update, hook ? ENABLE : DISABLE);
    }
    return ERR_OK;
}

/* ================================================================
 *  定时器中断处理
 * ================================================================ */

/* 中断内分发：清更新标志后调用通道已注册的回调 */
static void tim_irq_dispatch(TIM_TypeDef *tim)
{
    if (TIM_GetITStatus(tim, TIM_IT_Update) == RESET) return;
    TIM_ClearITPendingBit(tim, TIM_IT_Update);

    for (uint8_t i = 0; i < TIM_CH_MAX; i++) {
        if (s_ch[i].tim == tim && s_ch[i].irq_hook) {
            s_ch[i].irq_hook(s_ch[i].irq_arg);
            return;
        }
    }
}

/* 更新中断入口：统一派发到对应通道的回调（向量按启动文件穷举到 TIM4） */
void TIM1_UP_IRQHandler(void) { tim_irq_dispatch(TIM1); }
void TIM2_IRQHandler(void)    { tim_irq_dispatch(TIM2); }
void TIM3_IRQHandler(void)    { tim_irq_dispatch(TIM3); }
void TIM4_IRQHandler(void)    { tim_irq_dispatch(TIM4); }
