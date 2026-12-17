/**
 * @file    bsp_system.h
 * @brief   芯片系统级控制 —— 库引导 / 时基 / 复位 / 系统状态
 *
 * HAL_Init、NVIC_SystemReset、__NOP 等 CMSIS/HAL 操作的薄封装，
 * 隔离上层应用对芯片型号的依赖。
 *
 * 时基归属：启动期 SysTick 维护 HAL tick；时钟稳定后切换为扩展 DWT 计数。
 * 运行期 SysTick 由 FreeRTOS 配置，并周期维护 DWT 扩展计数。
 * 时钟树（RCC 寄存器配置）不在本模块，见 bsp_clock.h。
 */

#ifndef BSP_SYSTEM_H
#define BSP_SYSTEM_H

#include <stdint.h>

/**
 * @brief   启动失败时保留供调试器读取的故障原因和错误码并停机
 * @param   [in] reason: 静态故障说明
 * @param   [in] error: 错误码
 * @note    仅在启动调度器之前调用，不依赖日志服务，不返回。
 */
void bsp_system_boot_fail(const char *reason, int error);

/** @brief 软件复位系统（直接 NVIC_SystemReset；日志由调用方负责） */
void bsp_system_reset(void);

/** @brief 在设备空闲且持有 RTC 日历锁时进入 Stop，返回按键唤醒标记。 */
int bsp_system_stop(uint16_t max_ms, uint8_t *key_wake);

/** @brief 复位原因枚举（跨芯片通用语义，BSP 内部映射具体寄存器） */
typedef enum {
    RESET_REASON_UNKNOWN   = 0,
    RESET_REASON_POWER_ON  = 1,  /**< 上电复位（POR/PDR）              */
    RESET_REASON_PIN       = 2,  /**< 外部引脚复位（NRST）             */
    RESET_REASON_SOFTWARE  = 3,  /**< 软件复位（NVIC_SystemReset）      */
    RESET_REASON_IWDG      = 4,  /**< 独立看门狗复位                   */
    RESET_REASON_WWDG      = 5,  /**< 窗口看门狗复位                   */
    RESET_REASON_LOW_POWER = 6,  /**< 低功耗复位                       */
    RESET_REASON_BROWNOUT  = 7,  /**< 欠压复位（BOR）                  */
} reset_reason_t;

/**
 * @brief   读取本次启动的复位原因并清除标志
 * @param   无
 * @retval  复位原因
 * @note    读取后清除硬件复位标志；应在启动阶段读取并保存结果。
 */
reset_reason_t bsp_system_get_reset_reason(void);

/**
 * @brief   获取复位原因的可读字符串
 * @param   [in] reason: 复位原因枚举值
 * @retval  复位原因字符串
 */
const char *bsp_system_get_reset_reason_str(reset_reason_t reason);

/** @brief 获取芯片唯一 ID（字符串形式；返回静态缓冲，生命周期至下次调用） */
const char *bsp_system_get_chip_id(void);

/** @brief 获取当前 VTOR 寄存器值（向量表偏移地址） */
uint32_t bsp_system_get_vtor(void);

/** @brief 获取 SRAM 起始地址 */
uint32_t bsp_system_get_sram_base(void);

/** @brief 获取 SRAM 总容量（字节） */
uint32_t bsp_system_get_sram_size(void);

/**
 * @brief   获取系统毫秒计数，供 HAL 和硬件超时使用
 * @retval  32 位毫秒值，约 49.7 天自然回绕
 * @note    调度器启动前用 DWT，启动后（tickless 使能时）用 OS tick；
 *          tickless 睡眠由 FreeRTOS 补偿，HAL/驱动超时不会丢时间。
 *          普通任务和可屏蔽中断可调用；NMI、HardFault 等故障处理不得调用。
 */
uint32_t bsp_system_get_tick_ms(void);

/**
 * @brief   调度器启动后切到 OS tick 时基
 * @note    由主任务入口调用一次；仅在 configUSE_TICKLESS_IDLE=1 时生效。
 */
void bsp_system_set_os_tick_active(void);

/**
 * @brief   获取 64 位任务运行统计计数
 * @retval  自统计起点经过的 DWT 周期数右移 8 位，84MHz 下约 3µs 每计数
 * @note    与毫秒时基相同的上下文和采样约束；统计消费者必须保留 64 位精度。
 */
uint64_t bsp_system_get_run_time_counter(void);

/** @brief 在调度器启动前建立运行统计起点，不重置系统时基 */
void bsp_system_run_time_init(void);

/**
 * @brief   系统引导初始化：HAL 库引导和 DWT 短延时时钟
 * @note    启动顺序：system_init → clock_init → tick_start → 启动调度器。
 *          启动期 HAL 使用 SysTick；运行期不得再让 HAL 重配 SysTick 或主频。
 */
void bsp_system_init(void);

/**
 * @brief   在系统时钟稳定后启动 DWT 运行期时基，保留启动毫秒偏移
 * @retval  ERR_OK 基准已建立；ERR_RANGE 主频不可表示整数毫秒；ERR_NOT_READY DWT 未使能
 * @note    在没有活动 HAL 等待、尚未启动调度器时调用；重复调用不重置计数。
 */
int bsp_system_tick_start(void);

/**
 * @brief   每次 SysTick 中断调用；启动期维护 HAL tick，运行期扩展 DWT 计数
 * @note    BSP 内部 ISR 钩子，不是应用 API；不要在任务中直接调用。
 */
void bsp_system_tick_update(void);

#endif /* BSP_SYSTEM_H */
