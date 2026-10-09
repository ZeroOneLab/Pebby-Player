/**
 * @file    bsp_tim.h
 * @brief   BSP 层 TIM 接口 —— 多通道通用定时器（计数器 / 可选更新中断）
 *
 * 通道配置表 s_ch[] 在 .c 中静态定义，上层通过逻辑索引访问：
 *   表项配置目标频率 freq_hz 与周期计数 arr，预分频 psc 由定时器时钟自动推导。
 *
 * 更新中断模型：默认不使能；需要更新中断的通道经 bsp_tim_set_irq_hook()
 * 注册回调，BSP 仅在注册回调后使能该通道更新中断。
 *
 * 用法：
 *   bsp_tim_init(0);                            // 初始化并启动
 *   uint32_t cnt;
 *   bsp_tim_get_cnt(0, &cnt);                   // 读取当前计数值
 *   bsp_tim_set_psc_arr(0, 7200 - 1, 0xFFFF);   // 运行期直接调 PSC/ARR
 *   bsp_tim_set_irq_hook(0, on_tim_irq, NULL);  // 注册更新中断回调
 */

#ifndef BSP_TIM_H
#define BSP_TIM_H

#include <stdint.h>

/**
 * @brief   初始化指定逻辑通道定时器（时钟 / PSC / ARR / 启动）
 * @param   [in] idx: 逻辑通道号
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @retval  ERR_RANGE    目标频率在当前定时器时钟下不可达（psc<0）
 * @note    更新中断仅在该通道已注册回调时使能（见 bsp_tim_set_irq_hook）
 */
int bsp_tim_init(uint8_t idx);

/**
 * @brief   运行期重设定时器预分频与自动重载值
 * @param   [in] idx: 逻辑通道号
 * @param   [in] psc:     预分频值（PSC 寄存器值）
 * @param   [in] arr:     自动重载值（ARR）
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @note    写 EGR_UG 强制加载影子寄存器，定时器保持运行
 */
int bsp_tim_set_psc_arr(uint8_t idx, uint32_t psc, uint32_t arr);

/**
 * @brief   读取定时器当前计数值
 * @param   [in]  idx:     逻辑通道号
 * @param   [out] out_cnt: 当前 CNT 值输出
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 输出指针为空
 */
int bsp_tim_get_cnt(uint8_t idx, uint32_t *out_cnt);

/** TIM 通道更新中断回调（ISR 上下文，每个更新事件调用一次） */
typedef void (*bsp_tim_irq_hook_t)(void *arg);

/**
 * @brief   注册 / 注销指定通道的更新中断回调
 * @param   [in] idx:  逻辑通道号
 * @param   [in] hook: 回调函数（NULL=注销；未注册回调的通道不使能更新中断）
 * @param   [in] arg:  回调透传参数
 * @retval  ERR_OK       成功
 * @retval  ERR_PARAM    无效通道号 / 空洞
 * @note    回调在更新中断上下文执行，须保持简短，禁止阻塞
 */
int bsp_tim_set_irq_hook(uint8_t idx, bsp_tim_irq_hook_t hook, void *arg);

#endif /* BSP_TIM_H */
