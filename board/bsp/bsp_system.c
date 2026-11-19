/**
 * @file    bsp_system.c
 * @brief   芯片系统级控制实现（STM32F401RE / HAL）
 *
 * 本模块负责「库引导 + 时基 + 系统状态」：
 *   - bsp_system_init()：HAL 库引导（HAL_Init）+ DWT 周期计数
 *   - HAL 时基：启动期使用 SysTick，固定主频运行期使用扩展 DWT 周期计数
 *   - 复位原因 / 芯片唯一 ID / VTOR / SRAM 查询 / 软复位
 */

#include "bsp_system.h"

#include "board_config.h"
#include "error_code.h"
#include "stm32f4xx_hal.h"
#include "bsp_uart.h"
#include "bsp_clock.h"
#include "bsp_gpio.h"
#include "bsp_rtc.h"

#include "FreeRTOS.h"
#include "task.h"

#include <string.h>
#include <stdio.h>

static void bsp_system_tick_init(void);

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

/* 启动失败不进入正常业务；按实际时钟尽力输出诊断后等待重新上电。 */
void bsp_system_boot_fail(const char *reason, int error)
{
    static const char prefix[] = "\r\n[BOOT] fatal: ";
    static const char code_prefix[] = " code=0x";
    static const char digits[] = "0123456789ABCDEF";
    char code[10];
    uint16_t length = 0u;
    uint32_t value = (uint32_t)error;

    SystemCoreClockUpdate();
    /* 锁创建失败不影响 raw 故障输出；硬件初始化成功即可尝试发送。 */
    (void)bsp_uart_init(BOARD_LOG_0_UART_IDX);

    (void)bsp_uart_send_raw(BOARD_LOG_0_UART_IDX,
                            (const uint8_t *)prefix, sizeof(prefix) - 1u);
    if (reason) {
        while (length < 96u && reason[length] != '\0') length++;
        (void)bsp_uart_send_raw(BOARD_LOG_0_UART_IDX,
                                (const uint8_t *)reason, length);
    }
    for (uint32_t i = 0u; i < 8u; i++)
        code[i] = digits[(value >> (28u - i * 4u)) & 0xFu];
    code[8] = '\r';
    code[9] = '\n';
    (void)bsp_uart_send_raw(BOARD_LOG_0_UART_IDX,
                            (const uint8_t *)code_prefix, sizeof(code_prefix) - 1u);
    (void)bsp_uart_send_raw(BOARD_LOG_0_UART_IDX,
                            (const uint8_t *)code, sizeof(code));

    for (;;) { __WFI(); }
}

void bsp_system_reset(void)
{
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

    /* 多个标志同时存在时，按欠压、看门狗、软件及外部复位顺序判定。 */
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
 *  启动时基与固定主频运行时基
 * ================================================================ */

static volatile uint32_t s_last_cycles;
static volatile uint64_t s_total_cycles;
static uint64_t s_stats_base;
static uint32_t s_cycles_per_ms;
static uint32_t s_boot_ms;
static volatile uint8_t s_tick_ready;
static volatile uint8_t s_os_tick_active;
static volatile uint32_t s_os_tick_offset;

int bsp_system_stop(uint16_t max_ms, uint8_t *key_wake)
{
    static uint8_t fraction;
    uint32_t systick, lines, elapsed;
    uint16_t before, after;
    uint8_t pressed;
    int rc;

    if (!key_wake || max_ms < 20u || max_ms > 2000u) return ERR_PARAM;
    if (!s_os_tick_active || __get_IPSR() || __get_PRIMASK() || __get_BASEPRI()) return ERR_NOT_READY;
    rc = bsp_rtc_set_wake_timer(max_ms);
    if (rc != ERR_OK) return rc;
    __disable_irq();
    /* 感测任务正在用 ADC，或者内核有未分派的调度/时基事件时稍后重试。 */
    if ((ADC1->CR2 & ADC_CR2_ADON) || (FLASH->SR & FLASH_SR_BSY) ||
        (SCB->ICSR & (SCB_ICSR_PENDSTSET_Msk | SCB_ICSR_PENDSVSET_Msk))) {
        __enable_irq();
        bsp_rtc_clear_wake_timer();
        return ERR_BUSY;
    }
    lines = bsp_gpio_key_wake_begin();
    systick = SysTick->CTRL;
    SysTick->CTRL = systick & ~SysTick_CTRL_ENABLE_Msk;
    before = bsp_rtc_cycle_stamp();
    pressed = bsp_gpio_keys_pressed();
    if (!pressed) {
        __DSB();
        HAL_PWR_EnterSTOPMode(PWR_LOWPOWERREGULATOR_ON, PWR_STOPENTRY_WFI);
        if (bsp_clock_resume_from_stop() != ERR_OK) bsp_system_reset();
    }
    pressed |= bsp_gpio_key_wake_end(lines);
    after = bsp_rtc_cycle_stamp();
    elapsed = ((uint32_t)after + 15360u - before) % 15360u;
    elapsed = elapsed * 1000u + fraction;
    fraction = (uint8_t)(elapsed % 256u);
    if (elapsed >= 256u) (void)xTaskCatchUpTicks((TickType_t)(elapsed / 256u));
    SysTick->CTRL = systick;
    __enable_irq();
    bsp_rtc_clear_wake_timer();
    *key_wake = pressed;
    return ERR_OK;
}

/* 每次采样间隔必须小于 CYCCNT 一圈；84MHz 下约 51.13 秒。 */
static uint64_t time_sample_cycles(void)
{
    uint32_t saved = __get_PRIMASK();
    uint32_t now;
    uint64_t total;

    __disable_irq();
    __DMB();
    now = DWT->CYCCNT;
    s_total_cycles += (uint32_t)(now - s_last_cycles);
    s_last_cycles = now;
    total = s_total_cycles;
    __DMB();
    __set_PRIMASK(saved);
    return total;
}

uint32_t bsp_system_get_tick_ms(void)
{
    uint64_t cycles;

#if configUSE_TICKLESS_IDLE
    /* 调度器启动后改用 OS tick：tickless 睡眠期间 FreeRTOS 会补 tick，
       DWT 停走不会影响 HAL/驱动超时。 */
    if (s_os_tick_active) {
        uint32_t ticks = (uint32_t)((__get_IPSR() != 0u) ?
                         xTaskGetTickCountFromISR() : xTaskGetTickCount());

        return s_os_tick_offset + ticks * portTICK_PERIOD_MS;
    }
#endif

    if (!s_tick_ready) return uwTick;
    cycles = time_sample_cycles();
    return s_boot_ms + (uint32_t)(cycles / s_cycles_per_ms);
}

/* 调度器启动后切到 OS tick；只在主任务入口调用一次。 */
void bsp_system_set_os_tick_active(void)
{
    if (s_os_tick_active) return;

    /* 保留启动阶段已累计的毫秒，避免切换时 HAL 时间倒退。 */
    s_os_tick_offset = bsp_system_get_tick_ms() -
                       (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    s_os_tick_active = 1u;
}

uint32_t HAL_GetTick(void)
{
    return bsp_system_get_tick_ms();
}

/* 启动期维护 HAL tick，运行期只维护 DWT 扩展，不提交 OS tick。 */
void bsp_system_tick_update(void)
{
    if (!s_tick_ready) {
        HAL_IncTick();
        return;
    }
    (void)time_sample_cycles();
}

/* PLL 配置完成且没有活动的 HAL 等待后，建立运行期基准。 */
int bsp_system_tick_start(void)
{
    uint32_t saved;

    if (s_tick_ready) return ERR_OK;
    if (SystemCoreClock < 1000u || (SystemCoreClock % 1000u) != 0u)
        return ERR_RANGE;
    if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0u ||
        (CoreDebug->DEMCR & CoreDebug_DEMCR_TRCENA_Msk) == 0u)
        return ERR_NOT_READY;

    saved = __get_PRIMASK();
    __disable_irq();
    s_last_cycles = DWT->CYCCNT;
    s_total_cycles = 0u;
    s_stats_base = 0u;
    s_cycles_per_ms = SystemCoreClock / 1000u;
    s_boot_ms = uwTick;
    __DMB();
    s_tick_ready = 1u;
    __set_PRIMASK(saved);
    return ERR_OK;
}

/* 统计起点独立于系统时基，不重置仍被延时和 HAL 使用的 DWT。 */
void bsp_system_run_time_init(void)
{
    uint32_t saved = __get_PRIMASK();

    __disable_irq();
    s_stats_base = s_tick_ready ? time_sample_cycles() : 0u;
    __set_PRIMASK(saved);
}

uint64_t bsp_system_get_run_time_counter(void)
{
    if (!s_tick_ready) return 0u;
    return (time_sample_cycles() - s_stats_base) >> 8;
}

/* HAL 启动阶段由 SysTick 计时，DWT 同时用于短延时。 */
void bsp_system_init(void)
{
    HAL_Init();
    bsp_system_tick_init();
}

/* 仅在系统引导时调用，运行期不能清零共享周期计数器。 */
static void bsp_system_tick_init(void)
{
    s_tick_ready = 0u;
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    __DSB();
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    __DSB();
}

/* ================================================================
 *  FreeRTOS 回调
 * ================================================================ */

/* 栈溢出诊断不依赖普通日志、HAL 超时或共享时基，输出后停机。 */
void vApplicationStackOverflowHook(TaskHandle_t x_task, char *task_name)
{
    static const char prefix[] = "\r\n!! STACK OVERFLOW: ";
    static const char suffix[] = "\r\n";

    (void)x_task;
    (void)bsp_uart_send_raw(BOARD_SHELL_0_UART_IDX,
                            (const uint8_t *)prefix, sizeof(prefix) - 1u);
    if (task_name != NULL) {
        uint16_t n = 0u;

        while (n < 31u && task_name[n] != '\0') n++;
        (void)bsp_uart_send_raw(BOARD_SHELL_0_UART_IDX,
                                (const uint8_t *)task_name, n);
    }
    (void)bsp_uart_send_raw(BOARD_SHELL_0_UART_IDX,
                            (const uint8_t *)suffix, sizeof(suffix) - 1u);
    for (;;) { __NOP(); }
}
