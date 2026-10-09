/**
 * @file    bsp_adc.c
 * @brief   BSP 层 ADC 实现（STM32F103 / 标准外设库）—— 阻塞式单通道读取 + 温度/VREFINT
 *
 * 通道映射表 s_ch[] 是本文件核心：将逻辑索引绑定到具体的 ADC 输入通道和引脚。
 * 上层代码只传递逻辑索引（如 BOARD_LIGHT_0_ADC_IDX=0），不感知 ADC 硬件细节。
 * 本平台外部 ADC 引脚仅 PC0，另含内部温度传感器与 VREFINT。
 *
 * 多通道读取：bsp_adc_read() 每次读取前用 ADC_RegularChannelConfig 把目标通道
 * 配置到 Rank1 再软件触发转换，因此各逻辑通道可独立读取、互不干扰。
 */

#include "bsp_adc.h"

#include "common.h"
#include "error_code.h"
#include "board_config.h"
#include "bsp_system.h"    

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_adc.h"

/* ================================================================
 *  通道配置表（逻辑索引 → ADC 输入通道 + 引脚）
 *
 *  索引 1/2 为内部保留通道（表尾），登记内部温度传感器与 VREFINT：
 *   BSP_ADC_TEMP_IDX = 内部温度传感器
 *   BSP_ADC_VREF_IDX = 内部 VREFINT（校准用）
 *  外部通道使用保留位之前的索引段。
 * ================================================================ */

#define BSP_ADC_TEMP_IDX 1u    /**< 内部温度传感器逻辑索引（s_ch 下标） */
#define BSP_ADC_VREF_IDX 2u    /**< 内部 VREFINT 逻辑索引（s_ch 下标） */

typedef struct {
    uint8_t        ch;     /**< ADC 输入通道（ADC_Channel_x）      */
    GPIO_TypeDef  *port;   /**< 引脚端口（内部通道填 NULL）        */
    uint16_t       pin;    /**< 引脚编号（内部通道填 0）           */
} bsp_adc_ch_t;

static const bsp_adc_ch_t s_ch[] = {
    [BOARD_LIGHT_0_ADC_IDX] = {
        .ch = ADC_Channel_10, .port = GPIOC, .pin = GPIO_Pin_0,
    },
    [BSP_ADC_TEMP_IDX] = {
        .ch = ADC_Channel_16, .port = NULL, .pin = 0,
    },  /* 内部温度传感器 */
    [BSP_ADC_VREF_IDX] = {
        .ch = ADC_Channel_17, .port = NULL, .pin = 0,
    },  /* 内部 VREFINT */
};

#define BSP_ADC_CH_MAX  (sizeof(s_ch) / sizeof(s_ch[0]))   /**< 逻辑通道数（由表自动推导） */

/* ================================================================
 *  校准状态与常量
 * ================================================================ */

/** @brief 校准后的 VDDA（mV），bsp_adc_init / bsp_adc_calibrate 更新 */
static float s_vdda_mv = (3300.0f);

/** @brief ADC 满量程（12bit 最大值），raw → 电压换算用 */
#define BSP_ADC_RESOLUTION_MAX   (4095.0f)

/**
 * @brief VREFINT 标称电压（mV）
 * @note  F1 无出厂校准值（区别于 F4 的 VREFINT_CAL_ADDR），按数据手册标称 1.20V
 */
#define BSP_ADC_VREFINT_NOM_MV   (1200.0f)

/**
 * @brief 内部温度传感器转换参数（STM32F103 数据手册）
 *        T(°C) = (V25 - VSENSE) / Avg_Slope + 25
 */
#define BSP_ADC_TEMP_V25_MV      (1430.0f)   /**< 25°C 时传感器电压（mV），典型 1.43V */
#define BSP_ADC_TEMP_SLOPE       (4.3f)      /**< 温度系数（mV/°C），典型 4.3 */

/** @brief ADC 转换超时（ms），正常转换远小于此值 */
#define BSP_ADC_TIMEOUT_MS       (10u)

/** @brief 采样时间：239.5 cycles（F1 最大值），采样稳定，适合分压电压测量 */
#define BSP_ADC_SAMPLE_TIME      ADC_SampleTime_239Cycles5

/* ================================================================
 *  私有辅助
 * ================================================================ */

/** 将目标通道配置到 Rank1 并软件触发一次转换，阻塞等待 EOC；超时返回 ERR_TIMEOUT */
static int bsp_adc_convert_once(uint8_t ch, uint16_t *out_raw)
{
    ADC_RegularChannelConfig(ADC1, ch, 1, BSP_ADC_SAMPLE_TIME);
    ADC_SoftwareStartConvCmd(ADC1, ENABLE);

    /* 轮询 EOC，带超时保护（正常转换微秒级完成） */
    uint32_t start_ms = bsp_system_get_tick_ms();
    while (ADC_GetFlagStatus(ADC1, ADC_FLAG_EOC) == RESET) {
        if ((int32_t)(bsp_system_get_tick_ms() - start_ms) >= (int32_t)BSP_ADC_TIMEOUT_MS) {
            ADC_SoftwareStartConvCmd(ADC1, DISABLE);
            return ERR_TIMEOUT;
        }
    }

    *out_raw = (uint16_t)ADC_GetConversionValue(ADC1);   /* 读 DR 同时清除 EOC */
    return ERR_OK;
}

/* ================================================================
 *  公开 API
 * ================================================================ */

int bsp_adc_init(void)
{
    /* ── 时钟：ADC 分频（PCLK2=72MHz → /6 = 12MHz ≤ 14MHz）+ ADC1 + GPIO 端口 ── */
    RCC_ADCCLKConfig(RCC_PCLK2_Div6);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_ADC1 |
                           RCC_APB2Periph_GPIOA |
                           RCC_APB2Periph_GPIOB |
                           RCC_APB2Periph_GPIOC, ENABLE);

    /* ── GPIO：外部通道引脚配置为模拟输入（跳过内部通道） ── */
    GPIO_InitTypeDef gpio_cfg;
    gpio_cfg.GPIO_Mode  = GPIO_Mode_AIN;
    gpio_cfg.GPIO_Speed = GPIO_Speed_50MHz;
    for (uint8_t i = 0; i < BSP_ADC_CH_MAX; i++) {
        if (s_ch[i].port) {
            gpio_cfg.GPIO_Pin = s_ch[i].pin;
            GPIO_Init(s_ch[i].port, &gpio_cfg);
        }
    }

    /* ── ADC1：独立模式、单通道、单次转换、软件触发、右对齐 ── */
    ADC_InitTypeDef adc_cfg;
    adc_cfg.ADC_Mode               = ADC_Mode_Independent;
    adc_cfg.ADC_ScanConvMode       = DISABLE;
    adc_cfg.ADC_ContinuousConvMode = DISABLE;
    adc_cfg.ADC_ExternalTrigConv   = ADC_ExternalTrigConv_None;
    adc_cfg.ADC_DataAlign          = ADC_DataAlign_Right;
    adc_cfg.ADC_NbrOfChannel       = 1;
    ADC_Init(ADC1, &adc_cfg);

    /* 内部温度传感器 + VREFINT 通道使能（读通道 17 必需） */
    ADC_TempSensorVrefintCmd(ENABLE);

    /* ── 使能 + ADC 自身校准 ── */
    ADC_Cmd(ADC1, ENABLE);
    ADC_ResetCalibration(ADC1);
    while (ADC_GetResetCalibrationStatus(ADC1));
    ADC_StartCalibration(ADC1);
    while (ADC_GetCalibrationStatus(ADC1));

    /* ── 上电校准 VDDA（读 VREFINT 反推真实参考电压） ── */
    return bsp_adc_calibrate();
}

int bsp_adc_calibrate(void)
{
    uint16_t raw;

    /* 读取 VREFINT（内部通道，复用通道表统一读取入口） */
    if (bsp_adc_read(BSP_ADC_VREF_IDX, &raw) != ERR_OK)
        return ERR_IO;
    if (raw == 0)
        return ERR_IO;   /* 异常读数，防除零，保留上次校准值 */

    /* VDDA = VREFINT 标称电压 × 满量程 / VREFINT 原始值 */
    s_vdda_mv = BSP_ADC_VREFINT_NOM_MV * BSP_ADC_RESOLUTION_MAX / (float)raw;
    return ERR_OK;
}

int bsp_adc_read(uint8_t idx, uint16_t *out_raw)
{
    /* 空洞项（未登记）全零；内部通道 port 为 NULL 但 ch 非 0，不冲突 */
    if (idx >= BSP_ADC_CH_MAX || (s_ch[idx].port == NULL && s_ch[idx].ch == 0))
        return ERR_PARAM;
    if (out_raw == NULL) return ERR_PARAM;

    return bsp_adc_convert_once(s_ch[idx].ch, out_raw);
}

int bsp_adc_read_voltage(uint8_t idx, float *out_volt)
{
    uint16_t raw;
    int ret;

    if (out_volt == NULL) return ERR_PARAM;

    ret = bsp_adc_read(idx, &raw);
    if (ret != ERR_OK)
        return ret;

    /* 引脚电压 = raw / 4095 × VDDA（使用缓存 VDDA，避免每次重读 VREFINT） */
    *out_volt = (float)raw / BSP_ADC_RESOLUTION_MAX * (s_vdda_mv / 1000.0f);
    return ERR_OK;
}

float bsp_adc_get_vref(void)
{
    return s_vdda_mv / 1000.0f;   /* mV → V */
}

int bsp_adc_read_temperature(float *out_temp)
{
    uint16_t raw;
    int ret;

    if (out_temp == NULL) return ERR_PARAM;

    ret = bsp_adc_read(BSP_ADC_TEMP_IDX, &raw);
    if (ret != ERR_OK)
        return ret;

    /* VSENSE(mV) = raw/4095 × VDDA；T = (V25 - VSENSE) / 斜率 + 25 */
    float vsense_mv = (float)raw / BSP_ADC_RESOLUTION_MAX * s_vdda_mv;
    *out_temp = (BSP_ADC_TEMP_V25_MV - vsense_mv) / BSP_ADC_TEMP_SLOPE + 25.0f;
    return ERR_OK;
}
