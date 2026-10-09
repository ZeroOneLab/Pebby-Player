#ifndef BSP_DELAY_H
#define BSP_DELAY_H

#include <stdint.h>

/**
 * @brief   微秒延时（ISR 安全）
 * @param   [in] us: 延时时长（us）
 */
void bsp_delay_us(uint32_t us);

/**
 * @brief   毫秒死延时（纯硬件 spin-wait，不释放 CPU）
 * @param   [in] ms: 延时时长（ms）
 * @note    需要释放 CPU 的长延时请使用 os_svc_task_delay()
 */
void bsp_delay_ms(uint32_t ms);

#endif /* BSP_DELAY_H */
