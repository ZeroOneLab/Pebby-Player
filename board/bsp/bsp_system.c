/**
 * @file    bsp_system.c
 * @brief   芯片系统级控制实现（STM32F401RE / HAL）
 *
 * 本模块负责「库引导 + 时基 + 系统状态」：
 *   - bsp_system_init()：HAL 库引导（HAL_Init）+ DWT 周期计数
 *   - HAL 时基接管：HAL_GetTick() 统一走 DWT 毫秒计数（SysTick 完全归 FreeRTOS）
 *   - 复位原因 / 芯片唯一 ID / VTOR / SRAM 查询 / 软复位 / HardFault 诊断
 * 时钟树不在本模块（见 bsp_clock.c）。
 */

#include "bsp_system.h"

#define LOG_TAG "bsp_system"
#include "log_svc.h"

#include "board_config.h"
#include "stm32f4xx_hal.h"
#include "bsp_uart.h"

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>
#include <stdio.h>

static char g_chip_id[24 + 1];

const char *bsp_system_get_chip_id(void)
{
    memset(g_chip_id, 0, sizeof(g_chip_id));
    /* STM32F401xE 芯片唯一 ID 基地址（96 位，UID_BASE 见 stm32f401xe.h） */
    uint32_t uuid1 = *((uint32_t *)(UID_BASE));
    uint32_t uuid2 = *((uint32_t *)(UID_BASE + 4));
    uint32_t uuid3 = *((uint32_t *)(UID_BASE + 8));
    snprintf(g_chip_id, sizeof(g_chip_id), "%08X%08X%08X", uuid1, uuid2, uuid3);
    return g_chip_id;
}

void bsp_system_reset(void)
{
    LOG_I("system reset...");

    /* 等待日志刷新 */
    for (volatile int i = 0; i < 100000; i++) {
        __NOP();
    }

    NVIC_SystemReset();

    /* 不应到达 */
    while (1) {
        __NOP();
    }
}

const char *bsp_system_get_reset_reason_str(reset_reason_t reason)
{
    switch (reason) {
    case RESET_REASON_UNKNOWN:   return "UNKNOWN";
    case RESET_REASON_POWER_ON:  return "POWER_ON";
    case RESET_REASON_PIN:       return "PIN";
    case RESET_REASON_SOFTWARE:  return "SOFTWARE";
    case RESET_REASON_IWDG:      return "IWDG";
    case RESET_REASON_WWDG:      return "WWDG";
    case RESET_REASON_LOW_POWER: return "LOW_POWER";
    case RESET_REASON_BROWNOUT:  return "BROWNOUT";
    default:                    return "INVALID";
    }
}


reset_reason_t bsp_system_get_reset_reason(void)
{
    reset_reason_t reason;

    /* 芯片寄存器 → 通用语义映射（换芯片只改此处）。
       注：STM32F4 七类复位标志齐全，F1 时代缺的 BORRSTF（欠压复位）在此有效 */
    if      (__HAL_RCC_GET_FLAG(RCC_FLAG_BORRST))  reason = RESET_REASON_BROWNOUT;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST)) reason = RESET_REASON_IWDG;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_WWDGRST)) reason = RESET_REASON_WWDG;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_SFTRST))  reason = RESET_REASON_SOFTWARE;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PINRST))  reason = RESET_REASON_PIN;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_PORRST))  reason = RESET_REASON_POWER_ON;
    else if (__HAL_RCC_GET_FLAG(RCC_FLAG_LPWRRST)) reason = RESET_REASON_LOW_POWER;
    else                                           reason = RESET_REASON_UNKNOWN;

    /* 清除所有复位标志（写 RCC_CSR 的 RMVF 位），避免下次启动误判 */
    __HAL_RCC_CLEAR_RESET_FLAGS();

    return reason;
}

/* ================================================================
 *  VTOR / SRAM —— 芯片寄存器隔离
 * ================================================================ */

uint32_t bsp_system_get_vtor(void)
{
    return SCB->VTOR;
}

uint32_t bsp_system_get_sram_base(void)
{
    return SRAM_BASE;
}

uint32_t bsp_system_get_sram_size(void)
{
    return BOARD_RAM_SIZE;
}

/* ================================================================
 *  HAL 时基接管
 *
 *  HAL 的阻塞式超时（HAL_UART_Transmit / SDIO 命令响应等）统一由本模块提供毫秒计数：
 *  SysTick 完全归 FreeRTOS（port.c 按 configCPU_CLOCK_HZ 自行配置重载值），
 *  HAL 不再使用自己的 uwTick，避免两套 1ms 时基互相覆盖。
 * ================================================================ */

uint32_t HAL_GetTick(void)
{
    return bsp_system_get_tick_ms();
}

/* ================================================================
 *  系统引导初始化（必须在时钟树配置与启动调度器之前调用）
 * ================================================================ */

/**
 * @brief   系统级引导初始化：HAL 库引导 + DWT 周期计数
 * @retval  无
 * @note    HAL_Init()：Cache / NVIC 优先级分组 / 弱 MSP；
 *          随后使能 DWT 周期计数（bsp_delay_* 与 FreeRTOS 运行统计依赖它）。
 *          调用顺序：bsp_system_init() → bsp_clock_init() → 启动调度器。
 */
void bsp_system_init(void)
{
    /* ── HAL 库引导 ── */
    HAL_Init();

    /* ── DWT 周期计数（bsp_delay_* 与运行统计的时基） ── */
    bsp_system_tick_init();
}

/* ================================================================
 *  毫秒时基（DWT 周期计数，无状态）
 *
 *  只读 DWT 与一个初始化后不再改写的基准值：无需关中断，也无读改写竞态。
 *
 *  **调度无关**：vTaskSuspendAll()（os_svc_sched_lock）期间照样前进。这是硬要求 ——
 *  软件 I2C 等 bit-bang 驱动会在挂起调度器的临界区内用它做超时判断，时基被冻结
 *  则超时永不成立、驱动死循环。需要长时间量程的场景请用 os_svc_get_tick_ms()。
 *
 *  量程 = 2^32 / 每毫秒周期数 ≈ 51 秒（84MHz）：超时判断须用无符号差值
 *  （`now - start >= timeout`），且单次等待不得超过量程。
 * ================================================================ */

/* 毫秒时基基准（bsp_system_tick_init 写入一次，此后只读） */
static uint32_t s_tick_base = 0;

uint32_t bsp_system_get_tick_ms(void)
{
    uint32_t cycles = DWT->CYCCNT - s_tick_base;

    return cycles / (SystemCoreClock / 1000u);
}

/* FreeRTOS 运行统计时基：vTaskSwitchContext 会从 SysTick 上下文调用，故必须无状态。
   取 CYCCNT >> 16：分辨率 0.78ms（1kHz tick 下足够），32 位回绕周期 ≈ 38 天。 */
uint32_t bsp_system_get_run_time_counter(void)
{
    return DWT->CYCCNT >> 16;
}

/**
 * @brief   初始化 DWT 周期计数并锚定毫秒时基基准
 * @retval  无
 * @note    bsp_delay_*() / bsp_system_get_tick_ms() /
 *          bsp_system_get_run_time_counter() 均依赖本函数。
 */
void bsp_system_tick_init(void)
{
    /* 启用 DWT 周期计数；CYCCNT 复位值随机，须清零后再启用 */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    __DSB();                        /* 确保 TRCENA 生效再写 CYCCNT */
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();

    /* 锚定毫秒时基基准：取清零后的 CYCCNT（消除复位随机值），此后只读 */
    s_tick_base = DWT->CYCCNT;
}

/* ================================================================
 *  HardFault 诊断（由 stm32f4xx_it.c 的 HardFault_Handler 调用；暂未接线）
 * ================================================================ */

void bsp_system_hardfault_dump(uint32_t *stack_frame, uint32_t exc_return)
{
    uint32_t pc    = stack_frame[6];
    uint32_t lr    = stack_frame[5];
    uint32_t psr   = stack_frame[7];
    uint32_t cfsr  = SCB->CFSR;
    uint32_t hfsr  = SCB->HFSR;
    uint32_t mmfar = SCB->MMFAR;
    uint32_t bfar  = SCB->BFAR;

    LOG_E( "=== HARD FAULT ===");
    LOG_E("PC: 0x%08X  LR: 0x%08X  PSR: 0x%08X  EXC_RET: 0x%08X",
          pc, lr, psr, exc_return);
    LOG_E("R0: 0x%08X  R1: 0x%08X  R2: 0x%08X  R3: 0x%08X",
           stack_frame[0], stack_frame[1], stack_frame[2], stack_frame[3]);
    LOG_E("R12: 0x%08X", stack_frame[4]);
    LOG_E("CFSR: 0x%08X  HFSR: 0x%08X  MMFAR: 0x%08X  BFAR: 0x%08X",
           cfsr, hfsr, mmfar, bfar);

    /* 解码 CFSR */
    {
        uint8_t mfsr = cfsr & 0xFF;
        uint8_t bfsr = (cfsr >> 8) & 0xFF;
        uint16_t ufsr = (cfsr >> 16) & 0xFFFF;

        if (mfsr) LOG_E("MFSR: 0x%02X (MemManage)", mfsr);
        if (mfsr & 0x01) LOG_E("  IACCVIOL");
        if (mfsr & 0x02) LOG_E("  DACCVIOL");
        if (mfsr & 0x08) LOG_E("  MUNSTKERR");
        if (mfsr & 0x10) LOG_E("  MSTKERR");
        if (mfsr & 0x80) LOG_E("  MMARVALID, addr: 0x%08X", mmfar);

        if (bfsr) LOG_E("BFSR: 0x%02X (BusFault)", bfsr);
        if (bfsr & 0x01) LOG_E("  IBUSERR");
        if (bfsr & 0x02) LOG_E("  PRECISERR");
        if (bfsr & 0x04) LOG_E("  IMPRECISERR");
        if (bfsr & 0x08) LOG_E("  UNSTKERR");
        if (bfsr & 0x10) LOG_E("  STKERR");
        if (bfsr & 0x80) LOG_E("  BFARVALID, addr: 0x%08X", bfar);

        if (ufsr) LOG_E("UFSR: 0x%04X (UsageFault)", ufsr);
        if (ufsr & 0x0001) LOG_E("  UNDEFINSTR");
        if (ufsr & 0x0002) LOG_E("  INVSTATE");
        if (ufsr & 0x0004) LOG_E("  INVPC");
        if (ufsr & 0x0100) LOG_E("  UNALIGNED");
        if (ufsr & 0x0200) LOG_E("  DIVBYZERO");
    }

    if (hfsr & (1 << 30)) LOG_E("HFSR: FORCED (escalated)");
    if (hfsr & (1 << 1))  LOG_E("HFSR: VECTTBL");

    while (1);
}

/* ================================================================
 *  FreeRTOS 回调
 * ================================================================ */

/* 栈溢出钩子：轮询串口输出任务名后停摆（不取任何锁，可于切换上下文调用），
 * 交由看门狗复位 */
void vApplicationStackOverflowHook(TaskHandle_t x_task, char *task_name)
{
    static const char prefix[] = "\r\n!! STACK OVERFLOW: ";
    static const char suffix[] = "\r\n";

    (void)x_task;

    bsp_uart_send(BOARD_SHELL_0_UART_IDX,
                  (const uint8_t *)prefix, (uint16_t)(sizeof(prefix) - 1u), 100u);

    if (task_name != NULL) {
        uint16_t n = 0u;

        while (task_name[n] != '\0' && n < 31u)
            n++;
        bsp_uart_send(BOARD_SHELL_0_UART_IDX,
                      (const uint8_t *)task_name, n, 100u);
    }

    bsp_uart_send(BOARD_SHELL_0_UART_IDX,
                  (const uint8_t *)suffix, (uint16_t)(sizeof(suffix) - 1u), 100u);

    for (;;) {
        /* 停摆：等待 IWDG 复位 */
    }
}
