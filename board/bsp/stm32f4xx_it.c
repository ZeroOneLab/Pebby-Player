/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    stm32f4xx_it.c
  * @brief   Interrupt Service Routines.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */

/* Includes ------------------------------------------------------------------*/
#include "stm32f4xx_hal.h"
/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "FreeRTOS.h"
#include "task.h"

#include "board_config.h"
#include "bsp_uart.h"
#include "bsp_system.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN TD */

/* USER CODE END TD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
extern void vPortSVCHandler(void);
extern void xPortPendSVHandler(void);
extern void xPortSysTickHandler(void);

/* 异常现场导出：只做寄存器读写 + UART 裸发，不调用任何库函数（printf/memcpy 都不可用），
   以免故障处理过程中二次出错而丢失现场 */
static void fault_putc(char c)
{
    uint8_t b = (uint8_t)c;
    (void)bsp_uart_send_raw(BOARD_SHELL_0_UART_IDX, &b, 1u);
}

static void fault_puts(const char *s)
{
    while (*s) fault_putc(*s++);
}

static void fault_puthex(uint32_t val)
{
    static const char digits[] = "0123456789ABCDEF";

    fault_putc('0');
    fault_putc('x');
    for (int i = 28; i >= 0; i -= 4) {
        fault_putc(digits[(val >> (uint32_t)i) & 0xFu]);
    }
}

/* 异常栈帧挑选：异常返回地址（PC）落在 Flash 区的那一份才是真正的异常现场栈帧。
   不依赖 EXC_RETURN —— 进入 C 函数体后 LR 可能已被压栈覆盖，两种栈都取一次更稳。 */
static uint32_t *fault_stack_frame(void)
{
    uint32_t *sp_msp = (uint32_t *)__get_MSP();
    uint32_t *sp_psp = (uint32_t *)__get_PSP();

    if (sp_msp[6] >= 0x08000000u && sp_msp[6] < 0x08100000u) return sp_msp;
    if (sp_psp[6] >= 0x08000000u && sp_psp[6] < 0x08100000u) return sp_psp;
    return sp_msp;
}

static void fault_dump(const char *name, uint32_t *sp)
{
    fault_puts("\r\n!!! ");
    fault_puts(name);
    fault_puts(" R0=");    fault_puthex(sp[0]);
    fault_puts(" R1=");    fault_puthex(sp[1]);
    fault_puts(" R2=");    fault_puthex(sp[2]);
    fault_puts(" R3=");    fault_puthex(sp[3]);
    fault_puts(" R12=");   fault_puthex(sp[4]);
    fault_puts(" LR=");    fault_puthex(sp[5]);
    fault_puts(" PC=");    fault_puthex(sp[6]);
    fault_puts(" PSR=");   fault_puthex(sp[7]);
    fault_puts(" CFSR=");  fault_puthex(SCB->CFSR);
    fault_puts(" HFSR=");  fault_puthex(SCB->HFSR);
    fault_puts(" MMFAR="); fault_puthex(SCB->MMFAR);
    fault_puts(" BFAR=");  fault_puthex(SCB->BFAR);
    fault_puts("\r\n");

    for (;;) {
        __NOP();
    }
}
/* USER CODE END 0 */

/* External variables --------------------------------------------------------*/


/* USER CODE BEGIN EV */

/* USER CODE END EV */

/******************************************************************************/
/*           Cortex-M4 Processor Interruption and Exception Handlers          */
/******************************************************************************/
/**
  * @brief This function handles Non maskable interrupt.
  */
void NMI_Handler(void)
{
  /* USER CODE BEGIN NonMaskableInt_IRQn 0 */

  /* USER CODE END NonMaskableInt_IRQn 0 */
  /* USER CODE BEGIN NonMaskableInt_IRQn 1 */
   while (1)
  {
  }
  /* USER CODE END NonMaskableInt_IRQn 1 */
}

/**
  * @brief This function handles Hard fault interrupt.
  */
void HardFault_Handler(void)
{
  /* USER CODE BEGIN HardFault_IRQn 0 */
  fault_dump("HardFault", fault_stack_frame());
  /* USER CODE END HardFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_HardFault_IRQn 0 */
    /* USER CODE END W1_HardFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Memory management fault.
  */
void MemManage_Handler(void)
{
  /* USER CODE BEGIN MemoryManagement_IRQn 0 */
  fault_dump("MemManage", fault_stack_frame());
  /* USER CODE END MemoryManagement_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_MemoryManagement_IRQn 0 */
    /* USER CODE END W1_MemoryManagement_IRQn 0 */
  }
}

/**
  * @brief This function handles Pre-fetch fault, memory access fault.
  */
void BusFault_Handler(void)
{
  /* USER CODE BEGIN BusFault_IRQn 0 */
  fault_dump("BusFault", fault_stack_frame());
  /* USER CODE END BusFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_BusFault_IRQn 0 */
    /* USER CODE END W1_BusFault_IRQn 0 */
  }
}

/**
  * @brief This function handles Undefined instruction or illegal state.
  */
void UsageFault_Handler(void)
{
  /* USER CODE BEGIN UsageFault_IRQn 0 */
  fault_dump("UsageFault", fault_stack_frame());
  /* USER CODE END UsageFault_IRQn 0 */
  while (1)
  {
    /* USER CODE BEGIN W1_UsageFault_IRQn 0 */
    /* USER CODE END W1_UsageFault_IRQn 0 */
  }
}

/**
  * @brief This function handles System service call via SWI instruction.
  */
void SVC_Handler(void)
{
  /* USER CODE BEGIN SVCall_IRQn 0 */

  /* USER CODE END SVCall_IRQn 0 */
  /* USER CODE BEGIN SVCall_IRQn 1 */
  vPortSVCHandler();
  /* USER CODE END SVCall_IRQn 1 */
}

/**
  * @brief This function handles Debug monitor.
  */
void DebugMon_Handler(void)
{
  /* USER CODE BEGIN DebugMonitor_IRQn 0 */

  /* USER CODE END DebugMonitor_IRQn 0 */
  /* USER CODE BEGIN DebugMonitor_IRQn 1 */

  /* USER CODE END DebugMonitor_IRQn 1 */
}

/**
  * @brief This function handles Pendable request for system service.
  */
void PendSV_Handler(void)
{
  /* USER CODE BEGIN PendSV_IRQn 0 */

  /* USER CODE END PendSV_IRQn 0 */
  /* USER CODE BEGIN PendSV_IRQn 1 */
  xPortPendSVHandler();
  /* USER CODE END PendSV_IRQn 1 */
}

/**
  * @brief This function handles System tick timer.
  */
void SysTick_Handler(void)
{
  /* USER CODE BEGIN SysTick_IRQn 0 */

  /* USER CODE END SysTick_IRQn 0 */

  /* USER CODE BEGIN SysTick_IRQn 1 */
  bsp_system_tick_update();
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED)
  {
      xPortSysTickHandler();
  }
  /* USER CODE END SysTick_IRQn 1 */
}

/******************************************************************************/
/* STM32F4xx Peripheral Interrupt Handlers                                    */
/* Add here the Interrupt Handlers for the used peripherals.                  */
/* For the available peripheral interrupt handler names,                      */
/* please refer to the startup file (startup_stm32f4xx.s).                    */
/******************************************************************************/



/* USER CODE BEGIN 1 */

/* USER CODE END 1 */
