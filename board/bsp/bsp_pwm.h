/**
 * @file    bsp_pwm.h
 * @brief   BSP 层 PWM 接口 —— 多通道硬件定时器 PWM 输出
 *
 * 逻辑通道号 → 硬件定时器 PWM（配置表硬编码于 bsp_pwm.c，外部只感知通道号）
 *
 * 与 bsp_tim 的分工：
 *   - bsp_tim = 定时器资源（计数 / 计时 / 中断），如系统运行计时时基
 *   - bsp_pwm = PWM 波形输出能力（当前仅硬件 TIM 后端，可选 DMA 脉冲序列）
 *
 * 职责划分：
 *   - BSP 通道表 s_ch[] 集中硬件绑定（定时器 / 引脚 / 极性 on_level）
 *     与使用参数（目标频率 freq_hz、占空比分辨率 arr）
 *   - psc 由定时器时钟自动推导（psc = tim_clk/((arr+1)*freq) - 1），改主频无需改表
 *   - 满量程 = arr+1：set_duty 直接写 CCR 计数值（0 ~ arr+1）；
 *     DMA 脉冲序列（dma_ch 非空的通道）用 bsp_pwm_dma_start() 输出一段 CCR 值序列，
 *     完成回调在 ISR 上下文执行，由驱动层注册。
 *   - 调用方只需传通道号，不感知 psc/arr 等硬件细节。
 */

#ifndef BSP_PWM_H
#define BSP_PWM_H

#include <stdint.h>

/**
 * @brief   初始化指定逻辑通道的 PWM（时钟 / GPIO 复用 / 定时器时基 / OC / 预装载）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @retval  ERR_RANGE    目标频率在当前定时器时钟下不可达（psc<0）
 * @note    目标频率 freq_hz 与占空比分辨率 arr 为通道级配置（表内），
 *          psc 由定时器时钟自动推导；极性 on_level 为硬件绑定。
 */
int bsp_pwm_init(uint8_t idx);

/**
 * @brief   使能 PWM 输出（启动定时器；高级定时器同时打开 MOE 主输出）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK / ERR_PARAM
 */
int bsp_pwm_start(uint8_t idx);

/**
 * @brief   停止 PWM 输出（关闭定时器）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK / ERR_PARAM
 */
int bsp_pwm_stop(uint8_t idx);

/**
 * @brief   设置占空比（直接写 CCR 计数值）
 * @param   [in] idx: 逻辑通道号
 * @param   [in] duty:    0 ~ arr+1（满量程 = arr+1，占空比 100%）
 * @retval  ERR_OK / ERR_PARAM
 * @note    on_level 极性已在 bsp_pwm_init() 体现（TIM_OCPolarity），
 *          上层（如 dout_pwm）按满量程 arr+1 换算占空比，无需感知极性。
 */
int bsp_pwm_set_duty(uint8_t idx, uint16_t duty);

/**
 * @brief   读取当前占空比
 * @param   [in]  idx: 逻辑通道号
 * @param   [out] duty:    0 ~ arr+1
 * @retval  ERR_OK / ERR_PARAM
 */
int bsp_pwm_get_duty(uint8_t idx, uint16_t *duty);

/**
 * @brief   读取通道的占空比满量程（= arr+1，供上层做比例换算）
 * @param   [in]  idx:       逻辑通道号
 * @param   [out] duty_max: 占空比满量程（如 LED 通道 3600）
 * @retval  ERR_OK / ERR_PARAM
 */
int bsp_pwm_get_duty_max(uint8_t idx, uint16_t *duty_max);

/**
 * @brief   读取通道的有效电平极性（通道级固定配置，硬件决定）
 * @param   [in]  idx:       逻辑通道号
 * @param   [out] out_level: 有效电平（1=高有效 0=低有效）
 * @retval  ERR_OK / ERR_PARAM
 */
int bsp_pwm_get_on_level(uint8_t idx, uint8_t *out_level);

/**
 * @brief   启动 DMA 脉冲序列输出（每周期写入一个 CCR 值，完成回调）
 * @param   [in] idx:      逻辑通道号（需为 DMA 脉冲模式通道）
 * @param   [in] pulses:   脉冲序列缓冲（每个元素 = 一个周期的 CCR 计数值，uint8）
 * @param   [in] len:      脉冲数量
 * @param   [in] done_cb:  传输完成回调（ISR 上下文，可空）
 * @param   [in] arg:      回调参数
 * @retval  ERR_OK:         成功
 * @retval  ERR_PARAM:      参数无效
 * @retval  ERR_NOT_SUPPORT: 该通道未配置 DMA（普通 PWM 通道）
 * @retval  ERR_BUSY:       上一帧传输未完成
 * @note    用于单总线彩灯（WS2812 类）：pulses 由驱动编码好 0/1 码 CCR 值
 */
int bsp_pwm_dma_start(uint8_t idx, const uint8_t *pulses, uint16_t len,
                      void (*done_cb)(void *arg), void *arg);

#endif /* BSP_PWM_H */
