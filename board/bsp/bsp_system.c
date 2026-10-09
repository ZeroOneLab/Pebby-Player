/**
 * @file    bsp_system.c
 * @brief   芯片系统级控制实现
 */

#include "bsp_system.h"

#define LOG_TAG "bsp_system"
#include "log_svc.h"

#include "board_config.h"         
#include "stm32f10x.h"     
#include "stm32f10x_rcc.h" 
#include "stm32f10x_gpio.h"
#include "bsp_dwt.h"       
#include "bsp_uart.h"

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>
#include <stdio.h>

static char g_chip_id[24 + 1];

const char *bsp_system_get_chip_id(void)
{
    memset(g_chip_id, 0, sizeof(g_chip_id));
    #define CHIP_UID_WORD0_ADDR 0x1FFFF7E8U // STM32F10x 系列芯片唯一 ID 地址（96 位）
    uint32_t uuid1 = *((uint32_t *)(CHIP_UID_WORD0_ADDR));
    uint32_t uuid2 = *((uint32_t *)(CHIP_UID_WORD0_ADDR + 4));
    uint32_t uuid3 = *((uint32_t *)(CHIP_UID_WORD0_ADDR + 8));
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
    uint32_t csr = RCC->CSR;
    reset_reason_t reason;

    /* 芯片寄存器 → 通用语义映射（换芯片只改此处）。
       注：STM32F103 中等密度无 BORRSTF（欠压复位标志），故无 BROWNOUT 分支 */
    if      (csr & RCC_CSR_IWDGRSTF)  reason = RESET_REASON_IWDG;
    else if (csr & RCC_CSR_WWDGRSTF)  reason = RESET_REASON_WWDG;
    else if (csr & RCC_CSR_SFTRSTF)   reason = RESET_REASON_SOFTWARE;
    else if (csr & RCC_CSR_PINRSTF)   reason = RESET_REASON_PIN;
    else if (csr & RCC_CSR_PORRSTF)   reason = RESET_REASON_POWER_ON;
    else if (csr & RCC_CSR_LPWRRSTF)  reason = RESET_REASON_LOW_POWER;
    else                              reason = RESET_REASON_UNKNOWN;

    /* 清除所有复位标志（RCC_ClearFlag 写 RMVF 位），避免下次启动误判 */
    RCC_ClearFlag();
    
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
    return 20u * 1024u;  /* STM32F103C8: 20KB SRAM */
}

/* ================================================================
 *  系统引导初始化（app_main 最先调用）
 * ================================================================ */

/**
 * @brief   系统级引导初始化：DWT 时基 + 释放 JTAG 引脚
 * @retval  无
 * @note    必须在首次查询 tick / 使用 bsp_delay / 初始化复用 JTAG 引脚前调用一次。
 *          JTAG 释放：SWJ_CFG=010（JTAG-DP 关、SW-DP 开，SWD 调试保留），
 *          释放 PA15/PB3/PB4 供普通 GPIO / 外设复用（本板均改作他用）。
 *          直接读改写 AFIO->MAPR，只动 SWJ_CFG 字段，不影响其他重映射位。
 */
void bsp_system_init(void)
{
    /* ── DWT 周期计数时基（毫秒 tick 时间源） ── */
    bsp_system_tick_init();
    
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);
    GPIO_PinRemapConfig(GPIO_Remap_SWJ_JTAGDisable, ENABLE);
}

/* ================================================================
 *  DWT 周期计数 → 毫秒 tick（标准库无 HAL_GetTick，用 DWT 替代）
 *
 *  DWT->CYCCNT 为 32 位（72MHz 下约 59.6s 回绕一次）、复位值随机：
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

    /* 72MHz >> 16 ≈ 1.1kHz：分辨率 0.9ms（tick 的 11 倍），
       32 位回绕周期 ≈ 45 天，任何统计窗口内不会回绕 */
    cnt = (uint32_t)(cycles >> 16);
    return cnt;
}

/**
 * @brief   初始化 DWT 周期计数（毫秒 tick 时间源，与 RTOS SysTick 无关）
 * @retval  无
 * @note    标准库无 HAL 时基，tick 由 DWT 提供：bsp_system_get_tick_ms() /
 *          bsp_delay_us() 均依赖此处使能 DWT（TRCENA + CYCCNTENA）。
 *          名义频率取 board_config.h 的 BOARD_SYSTEM_TICK_HZ（仅日志）。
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

    RCC_ClocksTypeDef clk;
    RCC_GetClocksFreq(&clk);
    // LOG_I("sys tick ready: %lu Hz",
    //       (unsigned long)BOARD_SYSTEM_TICK_HZ);
    // LOG_I("core %lu MHz, HSE %lu MHz, PCLK1 %lu MHz, PCLK2 %lu MHz",
    //       (unsigned long)(SystemCoreClock / 1000000U),
    //       (unsigned long)(BOARD_HSE_HZ / 1000000U),
    //       (unsigned long)(clk.PCLK1_Frequency / 1000000U),
    //       (unsigned long)(clk.PCLK2_Frequency / 1000000U));
}

/* ================================================================
 *  HardFault 诊断（由 stm32f10x_it.c 汇编包装调用；暂未接线）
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
 *  FreeRTOS 中断接线（SVC / PendSV / SysTick）
 *
 *  startup 向量表指向的 CMSIS 名字，包装转发到 FreeRTOS 端口函数
 *  （portable/RVDS/ARM_CM3/port.c 提供的非 static 符号）。
 *  对应地，stm32f10x_it.c 不重复定义这三个函数，避免重名冲突。
 * ================================================================ */


void SVC_Handler(void)
{
		extern void vPortSVCHandler(void);
    vPortSVCHandler();
}

void PendSV_Handler(void)
{
		extern void xPortPendSVHandler(void);
    xPortPendSVHandler();
}

void SysTick_Handler(void)
{
		extern void xPortSysTickHandler(void);
    xPortSysTickHandler();
}

/**
  * @brief  This function handles Hard Fault exception.
  * @param  None
  * @retval None
  */
void HardFault_Handler(void)
{
  /* Go to infinite loop when Hard Fault exception occurs */
  LOG_E("HardFault_Handler!");
  while (1)
  {
  }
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
