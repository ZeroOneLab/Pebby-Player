/**
 * @file    bsp_system.c
 * @brief   芯片系统级控制实现（STM32F401RE / HAL）
 *
 * 本模块负责「库引导 + 时基 + 系统状态」：
 *   - bsp_system_init()：HAL 库引导（HAL_Init）+ DWT 毫秒时基
 *   - HAL 时基接管：HAL_GetTick() 统一走 DWT（SysTick 完全归 FreeRTOS）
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
 *  HAL 的阻塞式超时（HAL_UART_Transmit / HAL_RCC_OscConfig 等）统一走 DWT 毫秒 tick：
 *  SysTick 完全归 FreeRTOS（port.c 按 configCPU_CLOCK_HZ 自行配置重载值），
 *  不再依赖 HAL 的 uwTick，避免"两套 1ms 时基互相覆盖"。
 *  前置条件：bsp_system_init() 已调用；DWT 未使能时返回 0（超时判断不成立）。
 * ================================================================ */

uint32_t HAL_GetTick(void)
{
    return bsp_system_get_tick_ms();
}

/* ================================================================
 *  系统引导初始化（必须在时钟树配置与启动调度器之前调用）
 * ================================================================ */

/**
 * @brief   系统级引导初始化：HAL 库引导 + DWT 毫秒时基
 * @retval  无
 * @note    HAL_Init()：Cache / NVIC 优先级分组 / 弱 MSP；
 *          随后使能 DWT 时基（HAL 的 HSE 起振超时、bsp_delay、日志时间戳都依赖它）。
 *          调用顺序：bsp_system_init() → bsp_clock_init() → 启动调度器。
 */
void bsp_system_init(void)
{
    /* ── HAL 库引导 ── */
    HAL_Init();

    /* ── DWT 周期计数时基（毫秒 tick 时间源） ── */
    bsp_system_tick_init();
}

/* ================================================================
 *  DWT 周期计数 → 毫秒 tick（HAL 时基由本模块接管，不用 HAL_InitTick）
 *
 *  DWT->CYCCNT 为 32 位（84MHz 下约 51.1s 回绕一次）、复位值随机：
 *  用 64 位相位累加器做回绕补偿保证毫秒单调递增；基准由 bsp_system_tick_init
 *  在清零 CYCCNT 后显式锚定，时间从 0 起（毫秒约 49.7 天后溢出，可接受）。
 *  供超时检测、日志时间戳、bsp_delay_*（同源）使用。
 * ================================================================ */

/* DWT 相位累加器（bsp_system_tick_init 清零 CYCCNT 后显式重置基准） */
static uint64_t  s_tick_cycles      = 0;
static uint32_t  s_tick_last_cyccnt = 0;
static uint8_t   s_tick_first       = 1;   /* 早期调用兜底：首调以当前值为基准 */

uint32_t bsp_system_get_tick_ms(void)
{
    uint32_t ms;

    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0)
        return 0;              /* DWT 未使能（bsp_system_tick_init 未调用） */

    /* 回绕补偿累加：无符号差 (now-last) 在 now 回绕时自动 +2^32，保证单调递增。
       64 位状态更新须在临界区内；换算除法放临界区外，缩短关中断时长。 */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint32_t now = DWT->CYCCNT;
    if (s_tick_first) {             /* bsp_system_tick_init 前的早期调用：以当前值为基准 */
        s_tick_first = 0;
        s_tick_last_cyccnt = now;
    } else {
        s_tick_cycles += (uint64_t)(now - s_tick_last_cyccnt);
        s_tick_last_cyccnt = now;
    }
    uint64_t cycles = s_tick_cycles;
    __set_PRIMASK(primask);

    ms = (uint32_t)(cycles / (SystemCoreClock / 1000U));
    return ms;
}

uint32_t bsp_system_get_run_time_counter(void)
{
    uint32_t cnt;

    if ((CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0)
        return 0;              /* DWT 未使能（bsp_system_tick_init 未调用） */

    /* 推进 64 位相位累加器（与 get_tick_ms 同基准、同临界区保护） */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    uint32_t now = DWT->CYCCNT;
    if (s_tick_first) {             /* 兜底：以当前值为基准 */
        s_tick_first = 0;
        s_tick_last_cyccnt = now;
    } else {
        s_tick_cycles += (uint64_t)(now - s_tick_last_cyccnt);
        s_tick_last_cyccnt = now;
    }
    uint64_t cycles = s_tick_cycles;
    __set_PRIMASK(primask);

    /* 84MHz >> 16 ≈ 1.28kHz：分辨率 0.78ms，32 位回绕周期 ≈ 38 天，
       任何统计窗口内不会回绕 */
    cnt = (uint32_t)(cycles >> 16);
    return cnt;
}

/**
 * @brief   初始化 DWT 周期计数（毫秒 tick 时间源，与 RTOS SysTick 无关）
 * @retval  无
 * @note    HAL 时基由本模块接管（HAL_GetTick → bsp_system_get_tick_ms），
 *          故 SysTick 只服务 FreeRTOS；bsp_delay_us() 亦依赖此处使能 DWT。
 *          FreeRTOS 的 SysTick 频率由 configTICK_RATE_HZ 自行管理，互不影响。
 */
void bsp_system_tick_init(void)
{
    /* 启用 DWT 周期计数；CYCCNT 复位值随机，须清零后锚定基准 */
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    __DSB();                        /* 确保 TRCENA 生效再写 CYCCNT */
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();

    /* 基准锚定到清零后的 0（消除复位随机值导致的起始偏移） */
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    s_tick_cycles      = 0;
    s_tick_last_cyccnt = DWT->CYCCNT;
    s_tick_first       = 0;
    __set_PRIMASK(primask);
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
