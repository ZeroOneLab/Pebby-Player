/**
 * @file    bsp_adc.h
 * @brief   BSP 层 ADC 接口 —— 阻塞式单通道读取 + VREFINT 校准
 *
 * 通道映射表 s_ch[] 在 .c 中静态定义，上层通过逻辑索引（0/1/2...）访问，
 * 不感知具体硬件实现和 ADC 输入通道号。
 *
 * 多通道读取：bsp_adc_read() 每次调用前会把目标通道配置到 Rank1 再启动转换，
 * 因此各逻辑通道可独立读取。
 *
 * 参考电压校准：bsp_adc_init() 在上电时读取内部 VREFINT 通道，结合 F4 出厂校准值
 * VREFINT_CAL 自动计算真实 VDDA（出厂值未编程时回退数据手册标称 1.21V）。
 * bsp_adc_calibrate() 可在运行期手动触发重校准（如温度变化后）。
 *
 * 低功耗：初始化后 ADC 保持关闭，每次 bsp_adc_read()/bsp_adc_read_voltage()
 * 自行上电、转换、关闭；1Hz 采样时平均电流可忽略。
 */

#ifndef BSP_ADC_H
#define BSP_ADC_H

#include <stdint.h>

/**
 * @brief   初始化 ADC BSP 层 —— 上电校准 VDDA
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_IO       校准失败（硬件仍可用，VDDA 回退默认 3.30V）
 * @note    内部调用 bsp_adc_calibrate() 读取 VREFINT 计算真实参考电压。
 *          校准失败时回退到默认值 3.30V。
 *          可重复调用：仅首次配置 GPIO 和校准，后续直接返回。
 */
int bsp_adc_init(void);

/**
 * @brief   运行期重新校准 VDDA（读取 VREFINT 反推真实参考电压）
 * @param   无
 * @retval  ERR_OK       成功
 * @retval  ERR_IO       读取 VREFINT 失败（保留上次校准值）
 * @note    临时切换 ADC 通道至 VREFINT，读取完毕后无需恢复（后续 bsp_adc_read()
 *          会自行切换目标通道）。仅在校准期间阻塞（约 10μs + 采样时间）。
 *          推荐：上电校准一次即可覆盖 LDO 公差，温漂场景可按需定期调用。
 */
int bsp_adc_calibrate(void);

/**
 * @brief   读取 ADC 原始值（阻塞式）
 * @param   [in]  idx:     逻辑通道索引
 * @param   [out] out_raw: ADC 原始值输出（12bit = 0~4095）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效索引 / 输出指针为空
 * @retval  ERR_TIMEOUT  转换超时
 * @note    调用时临时上电，返回前关闭 ADC。
 */
int bsp_adc_read(uint8_t idx, uint16_t *out_raw);

/**
 * @brief   一次采样同时输出原始值和引脚电压（阻塞式）
 * @param   [in]  idx:      逻辑通道索引
 * @param   [out] out_raw:  ADC 原始值，可为 NULL
 * @param   [out] out_volt: 引脚电压（V，未乘分压比），可为 NULL
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效索引 / 两个输出都为空
 * @retval  ERR_TIMEOUT  转换超时
 * @note    只触发一次转换；上层若接分压电阻，需自行乘 (R1+R2)/R2。
 */
int bsp_adc_read_voltage_raw(uint8_t idx, uint16_t *out_raw, float *out_volt);

/**
 * @brief   读取 ADC 引脚电压（阻塞式）
 * @param   [in]  idx:      逻辑通道索引
 * @param   [out] out_volt: 引脚电压输出（V，未乘分压比）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效索引 / 输出指针为空
 * @retval  ERR_TIMEOUT  转换超时
 * @note    内部使用校准缓存的 VDDA，不会额外触发 VREFINT 转换。
 *          上层若接分压电阻，需自行乘 (R1+R2)/R2。
 */
int bsp_adc_read_voltage(uint8_t idx, float *out_volt);

/**
 * @brief   获取 ADC 参考电压（VDDA）
 * @param   无
 * @retval  校准后的参考电压值（V），未校准时返回默认 3.30V
 */
float bsp_adc_get_vref(void);

#endif
