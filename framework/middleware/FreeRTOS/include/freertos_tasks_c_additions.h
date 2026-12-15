#ifndef PEBBY_FREERTOS_TASKS_C_ADDITIONS_H
#define PEBBY_FREERTOS_TASKS_C_ADDITIONS_H

/* 由 tasks.c 包含，复用内核的就绪队列和空闲时间检查。
 * 仅剩一个节拍时保留 SysTick，多个节拍仍交给原 tickless 流程。 */
#if ( configUSE_IDLE_HOOK == 1 ) && ( configUSE_TICKLESS_IDLE == 1 )
void vApplicationIdleHook( void )
{
    if( ( prvGetExpectedIdleTime() == ( TickType_t ) 1 ) &&
        ( ( SCB->SCR & SCB_SCR_SLEEPDEEP_Msk ) == 0U ) )
    {
        __DSB();
        __WFI();
        __ISB();
    }
}
#endif

#endif
