/**
 * @file    bsp_gpio.h
 * @brief   BSP 层 GPIO 接口 —— 逻辑引脚初始化、电平读写与有效电平查询
 *
 * 通过逻辑引脚序号访问普通 GPIO，支持输入、推挽输出和开漏输出。
 * 引脚映射、默认模式和有效电平由通道配置定义；本接口不配置外设复用功能。
 */

#ifndef BSP_GPIO_H
#define BSP_GPIO_H

#include <stdint.h>

/** @brief Stop 模式下临时启用现有五个按键的 EXTI 唤醒。 */
uint32_t bsp_gpio_key_wake_begin(void);
uint8_t bsp_gpio_keys_pressed(void);
uint8_t bsp_gpio_key_wake_end(uint32_t lines);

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
