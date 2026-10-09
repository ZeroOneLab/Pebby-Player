/**
 * @file    bsp_gpio.h
 * @brief   BSP 层 GPIO 接口 —— 表驱动：逻辑引脚序号 → 硬件端口 / 引脚
 *
 * 与 bsp_uart / bsp_pwm 同构：外部只感知逻辑序号（board_config.h 的 BOARD_xxx_GPIO_IDX），
 * 端口 / 引脚 / 默认模式 / 有效电平 集中在 bsp_gpio.c 的 s_ch[] 配置表，换板只改表。
 * 有效电平（active_level）由硬件电路决定（如低有效 LED=0），驱动经
 * bsp_gpio_get_active_level() 读取，应用层不感知。
 *
 * 边界：本表只管“普通 GPIO”（输入 / 输出 / 开漏）；复用功能引脚
 * （UART / PWM / I2S 的 AF）由对应外设 BSP 管理，不入此表。
 *
 * 软件 I2C：SCL / SDA 用开漏输出，读 SDA 直接读 IDR（无需切换方向）。
 */

#ifndef BSP_GPIO_H
#define BSP_GPIO_H

#include <stdint.h>

/**
 * @brief   按逻辑序号初始化 GPIO（时钟 + 模式，按配置表）
 * @param   [in] idx: 逻辑引脚序号（board_config.h 的 BOARD_xxx_GPIO_IDX）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效序号
 */
int bsp_gpio_init(uint8_t idx);

/**
 * @brief   写 GPIO 电平
 * @param   [in] idx:   逻辑引脚序号
 * @param   [in] state: 0=低 非0=高
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效序号
 */
int bsp_gpio_write(uint8_t idx, uint8_t state);

/**
 * @brief   读 GPIO 电平
 * @param   [in]  idx:       逻辑引脚序号
 * @param   [out] out_level: 电平输出（0=低 1=高）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效序号 / 输出指针为空
 */
int bsp_gpio_read(uint8_t idx, uint8_t *out_level);

/**
 * @brief   翻转 GPIO 电平
 * @param   [in] idx: 逻辑引脚序号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效序号
 */
int bsp_gpio_toggle(uint8_t idx);

/**
 * @brief   读取指定引脚的“有效电平”
 * @param   [in]  idx:       逻辑引脚序号
 * @param   [out] out_level: 有效电平输出（1=高有效 0=低有效）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效序号 / 输出指针为空
 */
int bsp_gpio_get_active_level(uint8_t idx, uint8_t *out_level);

#endif /* BSP_GPIO_H */
