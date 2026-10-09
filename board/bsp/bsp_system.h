/**
 * @file    bsp_system.h
 * @brief   芯片系统级控制 —— 库引导 / 时基 / 复位 / 系统状态
 *
 * HAL_Init、NVIC_SystemReset、__NOP 等 CMSIS/HAL 操作的薄封装，
 * 隔离上层应用对芯片型号的依赖。
 *
 * 时基归属：DWT 毫秒 tick 是本模块的时间源，并接管 HAL_GetTick()，
 * 使 HAL 的阻塞式超时与项目时基同源，SysTick 则完全归 FreeRTOS。
 * 时钟树（RCC 寄存器配置）不在本模块，见 bsp_clock.h。
 */

#ifndef BSP_SYSTEM_H
#define BSP_SYSTEM_H

#include <stdint.h>

/** @brief 软件复位系统（日志刷新 + 延迟 + NVIC_SystemReset） */
void bsp_system_reset(void);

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
 * @note    内部读取芯片 RCC CSR 寄存器并映射为通用枚举，
 *          换芯片只需改本函数实现，调用方无感。
 */
reset_reason_t bsp_system_get_reset_reason(void);

/**
 * @brief   获取复位原因的可读字符串
 * @param   [in] reason: 复位原因枚举值
 * @retval  复位原因字符串
 */
const char *bsp_system_get_reset_reason_str(reset_reason_t reason);

/** @brief 获取芯片唯一 ID（字符串形式） */
const char *bsp_system_get_chip_id(void);

/** @brief 获取当前 VTOR 寄存器值（向量表偏移地址） */
uint32_t bsp_system_get_vtor(void);

/** @brief 获取 SRAM 起始地址 */
uint32_t bsp_system_get_sram_base(void);

/** @brief 获取 SRAM 总容量（字节） */
uint32_t bsp_system_get_sram_size(void);

/**
 * @brief   获取系统上电以来的毫秒计数
 * @param   无
 * @retval  系统运行毫秒数（DWT 周期计数 → 毫秒）
 * @note    供超时检测、日志时间戳等需要系统时间的场景使用；
 *          依赖 bsp_system_tick_init() 已使能 DWT，未使能时返回 0
 */
uint32_t bsp_system_get_tick_ms(void);

/**
 * @brief   获取 FreeRTOS run time stats 时基计数（连续 32 位低频计数）
 * @param   无
 * @retval  DWT 64 位相位累加器 >> 16（≈1.1kHz，32 位回绕约 45 天）
 * @note    供 FreeRTOS portGET_RUN_TIME_COUNTER_VALUE() 使用：单调连续、
 *          回绕周期足够长，内核差分与 ps 统计不会因回绕失真；
 *          依赖 bsp_system_tick_init() 已使能 DWT，未使能时返回 0
 */
uint32_t bsp_system_get_run_time_counter(void);

/**
 * @brief   系统引导初始化：HAL 库引导 + DWT 毫秒时基
 * @retval  无
 * @note    必须在首次查询 tick / 使用 bsp_delay / 配置时钟树（bsp_clock_init）
 *          / 启动调度器前调用一次。
 *          内部执行 HAL_Init() 与 bsp_system_tick_init()；
 *          F4 无 AFIO，PA15/PB3/PB4 作普通 GPIO 时直接配置即可，无需释放 JTAG。
 */
void bsp_system_init(void);

/**
 * @brief   初始化 DWT 周期计数（毫秒 tick 时间源，与 RTOS SysTick 无关）
 * @retval  无
 * @note    bsp_system_get_tick_ms() / bsp_delay_*() / 被接管的 HAL_GetTick()
 *          均依赖本函数使能 DWT；名义频率取 board_config.h 的 BOARD_SYSTEM_TICK_HZ。
 *          FreeRTOS 的 SysTick 频率自行管理，互不影响。
 */
void bsp_system_tick_init(void);

/**
 * @brief   HardFault 诊断：解码 SCB 寄存器并打印栈帧上下文
 * @param   [in] stack_frame: 栈帧指针（R0~R3, R12, LR, PC, xPSR）
 * @param   [in] exc_return:  EXC_RETURN 值（0xFFFFFFF1/9/D）
 * @retval  无
 * @note    由 HardFault_Handler 汇编包装调用，通过 LOG_E 输出诊断信息，
 *          最后进入死循环等待看门狗复位。
 */
void bsp_system_hardfault_dump(uint32_t *stack_frame, uint32_t exc_return);

#endif /* BSP_SYSTEM_H */
