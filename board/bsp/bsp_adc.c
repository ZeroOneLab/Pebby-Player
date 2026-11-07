/**
 * @file    bsp_adc.c
 * @brief   BSP 层 ADC 实现（STM32F401RE / HAL）—— 寄存器直读 + VREFINT 出厂校准
 *
 * 通道映射表 s_ch[] 是本文件核心：将逻辑索引绑定到具体的 ADC 输入通道和引脚。
 * 上层代码通过逻辑索引访问，不感知 ADC 硬件细节。
 *
 * 多通道读取：adc_convert() 每次读取前把目标通道写入 SQR3（Rank1）再软件触发转换，
 * 因此各逻辑通道可独立读取、互不干扰。
 *
 * 平台差异（F1 → F4）：
 *   - ADC 公共控制 ADC->CCR：TSVREFE 使能内部 VREFINT、ADCPRE 设 ADC 预分频；
 *   - F4 无 ADC 自身校准流程，改为使能前后的上电稳定延时；
 *   - VDDA 由出厂校准值 VREFINT_CAL 反推，精度高于按标称值换算。
 */

#include "bsp_adc.h"

#include "board_config.h"
#include "bsp_delay.h"
#include "bsp_system.h"
#include "common.h"
#include "error_code.h"

#include "stm32f4xx_hal.h"
#include "stm32f4xx_hal_adc.h"

/* ================================================================
 *  通道配置表（逻辑索引 → ADC 输入通道 + 引脚）
 *  内部通道（VREFINT）port 置 NULL，初始化时跳过 GPIO 配置。
 * ================================================================ */

#define BSP_ADC_VREF_IDX 1u    /**< 内部 VREFINT 逻辑索引（s_ch 下标） */

typedef struct {
    uint8_t       ch;      /**< ADC 输入通道（ADC_CHANNEL_x）   */
    GPIO_TypeDef *port;    /**< 引脚端口（内部通道填 NULL）     */
    uint16_t      pin;     /**< 引脚掩码（内部通道填 0）        */
} bsp_adc_ch_t;

static const bsp_adc_ch_t s_ch[] = {
    [BOARD_VOLTAGE_0_ADC_IDX] = {
        .ch = ADC_CHANNEL_6, .port = GPIOA, .pin = GPIO_PIN_6,   /* PA6 → ADC1_IN6 */
    },
    [BSP_ADC_VREF_IDX] = {
        .ch = ADC_CHANNEL_VREFINT, .port = NULL, .pin = 0u,      /* 内部 VREFINT */
    },
    [BOARD_TEMP_0_ADC_IDX] = {
        .ch = ADC_CHANNEL_TEMPSENSOR, .port = NULL, .pin = 0u,   /* 内部温度传感器 */
    },
};

/* ================================================================
 *  校准状态与常量
 * ================================================================ */

/** @brief 校准后的 VDDA（mV），bsp_adc_init / bsp_adc_calibrate 更新 */
static float s_vdda_mv = (3300.0f);
static uint8_t s_adc_ready;
static uint8_t s_adc_on;

/** @brief ADC 满量程（12bit 最大值），raw → 电压换算用 */
#define BSP_ADC_RESOLUTION_MAX   (4095.0f)

/** @brief ADC 转换超时（ms），正常转换远小于此值 */
#define BSP_ADC_TIMEOUT_MS       (10u)

/** @brief ADC 上电 / 使能后的稳定延时（µs）；内部温度传感器要求 TSVREFE 后 ≥10µs */
#define BSP_ADC_STAB_DELAY_US    (10u)

/**
 * @brief VREFINT 出厂校准值位置（F4 系统存储区，配 VDDA = 3.3V 实测）
 *        读出 0xFFFF 视为未编程，回退数据手册标称值
 */
#define BSP_ADC_VREFINT_CAL_ADDR ((const uint16_t *)0x1FFF7A2Au)
#define BSP_ADC_VREFINT_CAL_VREF (3300.0f)
#define BSP_ADC_VREFINT_NOM_MV   (1210.0f)

/* ================================================================
 *  私有辅助
 * ================================================================ */

/* 采样前上电，采样后关闭；1Hz 使用时 ADC 平均电流可忽略。 */
static void adc_enable(void)
{
    if (s_adc_on) return;

    __HAL_RCC_ADC1_CLK_ENABLE();
    ADC->CCR = ADC_CCR_ADCPRE_0 | ADC_CCR_TSVREFE;
    ADC1->CR1 = 0u;
    ADC1->CR2 = 0u;
    ADC1->SMPR1 = ADC_SMPR1_SMP17 | ADC_SMPR1_SMP16;  /* VREFINT / 温度传感器：480 周期 */
    ADC1->SMPR2 = ADC_SMPR2_SMP6;

    /* 上电 → 稳定延时 → 使能 → 稳定延时 */
    ADC1->CR2 |= ADC_CR2_ADON;
    bsp_delay_us(BSP_ADC_STAB_DELAY_US);
    ADC1->CR2 |= ADC_CR2_ADON;
    bsp_delay_us(BSP_ADC_STAB_DELAY_US);
    s_adc_on = 1u;
}

static void adc_disable(void)
{
    if (!s_adc_on) return;

    ADC1->CR2 &= ~ADC_CR2_ADON;
    ADC->CCR &= ~ADC_CCR_TSVREFE;
    __HAL_RCC_ADC1_CLK_DISABLE();
    s_adc_on = 0u;
}

/* 按索引触发一次转换并阻塞等 EOC，超时返回 ERR_TIMEOUT */
static int adc_convert(uint8_t idx, uint16_t *out_raw)
{
    if (idx >= ARRAY_SIZE(s_ch)) return ERR_PARAM;
    if (out_raw == NULL) return ERR_PARAM;
    /* 未登记的空洞 ch 为 0；已登记通道（含 VREFINT / 温度等内部通道）均为非 0。 */
    if (s_ch[idx].ch == 0u) return ERR_PARAM;

    /* 目标通道写入规则序列 Rank1 后软件触发；清掉上次残留的 EOC。 */
    ADC1->SR = 0u;
    ADC1->SQR1 = 0u;
    ADC1->SQR3 = s_ch[idx].ch;
    ADC1->CR2 |= ADC_CR2_SWSTART;

    uint32_t start_ms = bsp_system_get_tick_ms();
    while ((ADC1->SR & ADC_SR_EOC) == 0u) {
        if ((int32_t)(bsp_system_get_tick_ms() - start_ms) >= (int32_t)BSP_ADC_TIMEOUT_MS)
            return ERR_TIMEOUT;
    }

    *out_raw = (uint16_t)(ADC1->DR & 0xFFFFu);
    return ERR_OK;
}

/* 单次采样：上电、转换、关闭；失败也保证关闭。 */
static int adc_sample(uint8_t idx, uint16_t *out_raw)
{
    int ret;

    if (!s_adc_ready) return ERR_NOT_READY;
    adc_enable();
    ret = adc_convert(idx, out_raw);
    adc_disable();
    return ret;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

/* 初始化 ADC：GPIO 模拟输入 + 校准；初始化后 ADC 保持关闭（可重复调用） */
int bsp_adc_init(void)
{
    if (s_adc_ready) return ERR_OK;

    __HAL_RCC_GPIOA_CLK_ENABLE();

    /* 外部通道引脚配为模拟输入（内部通道 port 为 NULL，自动跳过） */
    GPIO_InitTypeDef gpio = {
        .Mode  = GPIO_MODE_ANALOG,
        .Pull  = GPIO_NOPULL,
        .Speed = GPIO_SPEED_FREQ_LOW,
    };
    for (uint8_t i = 0; i < ARRAY_SIZE(s_ch); i++) {
        if (s_ch[i].port) {
            gpio.Pin = s_ch[i].pin;
            HAL_GPIO_Init(s_ch[i].port, &gpio);
        }
    }

    s_adc_ready = 1u;
    int ret = bsp_adc_calibrate();
    if (ret != ERR_OK) s_adc_ready = 0u;   /* 下次 init 重试校准 */
    return ret;
}

/* 读 VREFINT 反推真实 VDDA（出厂校准值优先，未编程时回退标称值） */
int bsp_adc_calibrate(void)
{
    uint16_t raw;
    uint8_t was_on;
    int ret;

    if (!s_adc_ready) return ERR_NOT_READY;

    was_on = s_adc_on;
    adc_enable();
    ret = adc_convert(BSP_ADC_VREF_IDX, &raw);
    if (!was_on) adc_disable();
    if (ret != ERR_OK) return ERR_IO;
    if (raw == 0u) return ERR_IO;   /* 异常读数，防除零，保留上次校准值 */

    uint16_t cal = *BSP_ADC_VREFINT_CAL_ADDR;
    float vref_mv = (cal == 0xFFFFu)
                  ? BSP_ADC_VREFINT_NOM_MV
                  : BSP_ADC_VREFINT_CAL_VREF * (float)cal / BSP_ADC_RESOLUTION_MAX;

    s_vdda_mv = vref_mv * BSP_ADC_RESOLUTION_MAX / (float)raw;
    return ERR_OK;
}

/* 读取 ADC 原始值（阻塞式，12bit = 0~4095） */
int bsp_adc_read(uint8_t idx, uint16_t *out_raw)
{
    if (out_raw == NULL) return ERR_PARAM;
    return adc_sample(idx, out_raw);
}

/* 一次采样同时输出原始值和引脚电压；至少需要一个输出。 */
int bsp_adc_read_voltage_raw(uint8_t idx, uint16_t *out_raw, float *out_volt)
{
    uint16_t raw;
    int ret;

    if (out_raw == NULL && out_volt == NULL) return ERR_PARAM;

    ret = adc_sample(idx, &raw);
    if (ret != ERR_OK) return ret;

    if (out_raw) *out_raw = raw;
    if (out_volt) *out_volt = (float)raw / BSP_ADC_RESOLUTION_MAX * (s_vdda_mv / 1000.0f);
    return ERR_OK;
}

/* 读取引脚电压（V，未乘分压比） */
int bsp_adc_read_voltage(uint8_t idx, float *out_volt)
{
    if (out_volt == NULL) return ERR_PARAM;
    return bsp_adc_read_voltage_raw(idx, NULL, out_volt);
}

/* 获取校准后的参考电压 VDDA（V） */
float bsp_adc_get_vref(void)
{
    return s_vdda_mv / 1000.0f;
}
