/**
 * @file    os_svc_freertos.c
 * @brief   OS 适配层——FreeRTOS 实现
 */

#include "os_svc.h"

#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"
#include "event_groups.h"
#include "timers.h"

#include "error_code.h"

/* ================================================================
 *  内部工具：ms ↔ tick 转换
 * ================================================================ */

/* 永久等待单独映射为 portMAX_DELAY，不随 OS tick 频率进行毫秒换算。 */
static TickType_t timeout_ms_to_ticks(uint32_t timeout_ms)
{
    if (timeout_ms == OS_WAIT_FOREVER) {
        return portMAX_DELAY;
    }
    return pdMS_TO_TICKS(timeout_ms);
}

/* 周期参数转换：向上取整到 tick 整数倍，保证周期不被低报、最少 1 tick；
 * pdMS_TO_TICKS() 为向下取整，不足 1 个 tick 的周期会被截断为 0。 */
static TickType_t period_ms_to_ticks(uint32_t period_ms)
{
    TickType_t ticks = (TickType_t)(((uint64_t)period_ms * (uint64_t)configTICK_RATE_HZ + 999u) / 1000u);
    return (ticks > 0u) ? ticks : 1u;
}

/* ================================================================
 *  任务管理
 * ================================================================ */

/* 创建任务：封装 xTaskCreate，失败返回 NULL */
os_task_handle_t os_svc_task_create(const char *name,
                                void (*func)(void *),
                                void *arg,
                                uint32_t stack_size,
                                uint32_t priority)
{
    TaskHandle_t handle = NULL;

    if (xTaskCreate(func, name, (configSTACK_DEPTH_TYPE)stack_size,
                    arg, priority, &handle) != pdPASS)
    {
        return NULL;
    }
    return (os_task_handle_t)handle;
}

/* 删除任务 */
void os_svc_task_delete(os_task_handle_t task)
{
    vTaskDelete((TaskHandle_t)task);
}

/* 取当前任务句柄（供模块做"调用上下文自检"） */
void *os_svc_get_current_task(void)
{
    return (void *)xTaskGetCurrentTaskHandle();
}

/* 任务延时：至少 ms 毫秒；ms = 0 时仅让出一次 CPU */
void os_svc_task_delay(uint32_t ms)
{
    vTaskDelay((ms == 0u) ? 0u : period_ms_to_ticks(ms));
}

/* 挂起任务 */
void os_svc_task_suspend(os_task_handle_t task)
{
    if (task)
        vTaskSuspend((TaskHandle_t)task);
}

/* 恢复任务 */
void os_svc_task_resume(os_task_handle_t task)
{
    if (task)
        vTaskResume((TaskHandle_t)task);
}

/* 精确周期延时：ms 入参，内部 ms ↔ tick 转换，零 FreeRTOS 泄漏到上层 */
void os_svc_task_delay_until(uint32_t *prev_wake_ms, uint32_t period_ms)
{
    TickType_t prev = pdMS_TO_TICKS(*prev_wake_ms);
    TickType_t per  = period_ms_to_ticks(period_ms);

    vTaskDelayUntil(&prev, per);

    /* tick → ms 回写取四舍五入，减小往返转换误差 */
    *prev_wake_ms = (uint32_t)(((uint64_t)prev * 1000u + (uint32_t)configTICK_RATE_HZ / 2u)
                               / (uint32_t)configTICK_RATE_HZ);
}

/* ================================================================
 *  队列
 * ================================================================ */

/* 创建队列 */
os_queue_handle_t os_svc_queue_create(uint32_t item_count, uint32_t item_size)
{
    QueueHandle_t handle = xQueueCreate(item_count, item_size);
    return (os_queue_handle_t)handle;
}

/* 向队列发送数据，超时返回 ERR_TIMEOUT */
int os_svc_queue_send(os_queue_handle_t queue, const void *data, uint32_t timeout_ms)
{
    if (!queue)
        return ERR_FAIL;
    BaseType_t ret = xQueueSend((QueueHandle_t)queue, data,
                                timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 从队列接收数据，超时返回 ERR_TIMEOUT */
int os_svc_queue_recv(os_queue_handle_t queue, void *data, uint32_t timeout_ms)
{
    if (!queue)
        return ERR_FAIL;
    BaseType_t ret = xQueueReceive((QueueHandle_t)queue, data,
                                   timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 从 ISR 向队列发送数据，必要时触发上下文切换 */
int os_svc_queue_send_isr(os_queue_handle_t queue, const void *data)
{
    if (!queue)
        return ERR_FAIL;

    BaseType_t higher_priority_woken = pdFALSE;
    BaseType_t ret = xQueueSendFromISR((QueueHandle_t)queue, data,
                                       &higher_priority_woken);
    portYIELD_FROM_ISR(higher_priority_woken);
    return (ret == pdPASS) ? ERR_OK : ERR_FAIL;
}

/* ================================================================
 *  信号量
 * ================================================================ */

/* 创建计数信号量 */
os_semaphore_handle_t os_svc_semaphore_create(uint32_t max_count, uint32_t initial_count)
{
    SemaphoreHandle_t handle = xSemaphoreCreateCounting(max_count, initial_count);
    return (os_semaphore_handle_t)handle;
}

/* 获取信号量，超时返回 ERR_TIMEOUT */
int os_svc_semaphore_take(os_semaphore_handle_t sem, uint32_t timeout_ms)
{
    if (!sem)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreTake((SemaphoreHandle_t)sem,
                                    timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 释放信号量 */
int os_svc_semaphore_give(os_semaphore_handle_t sem)
{
    if (!sem)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreGive((SemaphoreHandle_t)sem);
    return (ret == pdPASS) ? ERR_OK : ERR_FAIL;
}

/* 从 ISR 释放信号量，必要时触发上下文切换 */
int os_svc_semaphore_give_isr(os_semaphore_handle_t sem)
{
    if (!sem)
        return ERR_FAIL;

    BaseType_t higher_priority_woken = pdFALSE;
    BaseType_t ret = xSemaphoreGiveFromISR((SemaphoreHandle_t)sem,
                                           &higher_priority_woken);
    portYIELD_FROM_ISR(higher_priority_woken);
    return (ret == pdPASS) ? ERR_OK : ERR_FAIL;
}

/* 删除信号量 */
void os_svc_semaphore_delete(os_semaphore_handle_t sem)
{
    if (sem) {
        vSemaphoreDelete((SemaphoreHandle_t)sem);
    }
}

/* ================================================================
 *  互斥锁
 * ================================================================ */

/* 创建互斥锁 */
os_mutex_handle_t os_svc_mutex_create(void)
{
    SemaphoreHandle_t handle = xSemaphoreCreateMutex();
    return (os_mutex_handle_t)handle;
}

/* 加锁，超时返回 ERR_TIMEOUT */
int os_svc_mutex_lock(os_mutex_handle_t mutex, uint32_t timeout_ms)
{
    if (!mutex)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreTake((SemaphoreHandle_t)mutex,
                                    timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 解锁 */
int os_svc_mutex_unlock(os_mutex_handle_t mutex)
{
    if (!mutex)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreGive((SemaphoreHandle_t)mutex);
    return (ret == pdPASS) ? ERR_OK : ERR_FAIL;
}

/* ================================================================
 *  递归互斥锁（同一任务可重复加锁，用于回调嵌套）
 * ================================================================ */

/* 创建递归互斥锁 */
os_mutex_handle_t os_svc_mutex_create_recursive(void)
{
    SemaphoreHandle_t handle = xSemaphoreCreateRecursiveMutex();
    return (os_mutex_handle_t)handle;
}

/* 递归加锁，超时返回 ERR_TIMEOUT */
int os_svc_mutex_lock_recursive(os_mutex_handle_t mutex, uint32_t timeout_ms)
{
    if (!mutex)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreTakeRecursive((SemaphoreHandle_t)mutex,
                                              timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 递归解锁 */
int os_svc_mutex_unlock_recursive(os_mutex_handle_t mutex)
{
    if (!mutex)
        return ERR_FAIL;
    BaseType_t ret = xSemaphoreGiveRecursive((SemaphoreHandle_t)mutex);
    return (ret == pdPASS) ? ERR_OK : ERR_FAIL;
}

/* 删除互斥锁（普通锁 / 递归锁通用） */
void os_svc_mutex_delete(os_mutex_handle_t mutex)
{
    if (mutex) {
        vSemaphoreDelete((SemaphoreHandle_t)mutex);
    }
}

/* ================================================================
 *  事件组
 * ================================================================ */

/* 创建事件组 */
os_event_group_handle_t os_svc_event_group_create(void)
{
    EventGroupHandle_t handle = xEventGroupCreate();
    return (os_event_group_handle_t)handle;
}

/* 等待事件位：支持 AND/OR、自动清除、超时 */
uint32_t os_svc_event_group_wait(os_event_group_handle_t eg,
                             uint32_t bits, int clear, int wait_all,
                             uint32_t timeout_ms)
{
    if (!eg)
        return 0;

    EventBits_t ret = xEventGroupWaitBits(
        (EventGroupHandle_t)eg, bits,
        clear ? pdTRUE : pdFALSE,
        wait_all ? pdTRUE : pdFALSE,
        timeout_ms_to_ticks(timeout_ms));

    return (uint32_t)ret;
}

/* 设置事件位 */
uint32_t os_svc_event_group_set(os_event_group_handle_t eg, uint32_t bits)
{
    if (!eg)
        return 0;
    EventBits_t ret = xEventGroupSetBits((EventGroupHandle_t)eg, bits);
    return (uint32_t)ret;
}

/* 从 ISR 设置事件位，必要时触发上下文切换 */
uint32_t os_svc_event_group_set_isr(os_event_group_handle_t eg, uint32_t bits)
{
    if (!eg)
        return 0;

    BaseType_t higher_priority_woken = pdFALSE;
    BaseType_t ret = xEventGroupSetBitsFromISR(
        (EventGroupHandle_t)eg, (EventBits_t)bits, &higher_priority_woken);
    portYIELD_FROM_ISR(higher_priority_woken);
    return (uint32_t)ret;
}

/* ================================================================
 *  软件定时器
 * ================================================================ */

/* 定时器上下文：同时保存用户回调和用户 ID，通过 pvTimerID 传递 */
typedef struct {
    os_timer_callback_t callback;  /**< 用户回调函数 */
    void               *user_id;   /**< 用户自定义 ID */
} timer_ctx_t;

/* 内部包装函数：从 pvTimerID 取出上下文，调用用户回调 */
static void timer_callback_wrapper(TimerHandle_t xTimer)
{
    timer_ctx_t *ctx = (timer_ctx_t *)pvTimerGetTimerID(xTimer);
    if (ctx && ctx->callback) {
        ctx->callback((os_timer_handle_t)xTimer);
    }
}

/* 创建软件定时器：分配上下文保存回调 + 用户 ID */
os_timer_handle_t os_svc_timer_create(const char *name,
                                  uint32_t period,
                                  uint8_t auto_reload,
                                  void *id,
                                  os_timer_callback_t callback)
{
    timer_ctx_t *ctx = (timer_ctx_t *)pvPortMalloc(sizeof(timer_ctx_t));
    if (!ctx)
        return NULL;
    ctx->callback = callback;
    ctx->user_id  = id;

    TimerHandle_t handle = xTimerCreate(
        name,
        period_ms_to_ticks(period),
        auto_reload ? pdTRUE : pdFALSE,
        (void *)ctx,
        timer_callback_wrapper
    );
    if (!handle) {
        vPortFree(ctx);
        return NULL;
    }
    return (os_timer_handle_t)handle;
}

/* 启动定时器 */
int os_svc_timer_start(os_timer_handle_t timer, uint32_t timeout_ms)
{
    if (!timer)
        return ERR_FAIL;
    BaseType_t ret = xTimerStart((TimerHandle_t)timer, timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 停止定时器 */
int os_svc_timer_stop(os_timer_handle_t timer, uint32_t timeout_ms)
{
    if (!timer)
        return ERR_FAIL;
    BaseType_t ret = xTimerStop((TimerHandle_t)timer, timeout_ms_to_ticks(timeout_ms));
    return (ret == pdPASS) ? ERR_OK : ERR_TIMEOUT;
}

/* 删除定时器：释放上下文内存后删除 FreeRTOS 定时器 */
void os_svc_timer_delete(os_timer_handle_t timer)
{
    if (timer) {
        timer_ctx_t *ctx = (timer_ctx_t *)pvTimerGetTimerID((TimerHandle_t)timer);
        if (ctx) {
            vPortFree(ctx);
        }
        xTimerDelete((TimerHandle_t)timer, portMAX_DELAY);
    }
}

/* 获取定时器 ID：从上下文中取出用户 ID */
void *os_svc_timer_get_id(os_timer_handle_t timer)
{
    if (!timer)
        return NULL;
    timer_ctx_t *ctx = (timer_ctx_t *)pvTimerGetTimerID((TimerHandle_t)timer);
    return ctx ? ctx->user_id : NULL;
}

/* ================================================================
 *  系统控制
 * ================================================================ */

/* 启动调度器 */
void os_svc_start_scheduler(void)
{
    vTaskStartScheduler();
}

/* 停止调度器 */
void os_svc_stop_scheduler(void)
{
    vTaskEndScheduler();
}

/* 获取系统 tick 计数 */
uint32_t os_svc_get_tick_count(void)
{
    return (uint32_t)xTaskGetTickCount();
}

/* 获取系统毫秒计数（tick → ms 自动转换） */
uint32_t os_svc_get_tick_ms(void)
{
    return (uint32_t)(((uint64_t)xTaskGetTickCount() * 1000u) / (uint32_t)configTICK_RATE_HZ);
}

/* 获取 tick 频率 */
uint32_t os_svc_get_tick_rate(void)
{
    return (uint32_t)configTICK_RATE_HZ;
}

/* ================================================================
 *  临界区保护
 * ================================================================ */

/* 查询当前是否运行在中断上下文 */
int os_svc_in_isr(void)
{
    return (xPortIsInsideInterrupt() != pdFALSE) ? 1 : 0;
}

/* 锁定调度器：禁止任务切换 */
void os_svc_sched_lock(void)
{
    vTaskSuspendAll();
}

/* 解锁调度器：恢复任务切换，必要时让出 CPU */
void os_svc_sched_unlock(void)
{
    (void)xTaskResumeAll();
}

/* 进入临界区：屏蔽安全区中断（逻辑优先级 5~15），并防止内核数据被并发访问 */
void os_svc_enter_critical(void)
{
    taskENTER_CRITICAL();
}

/* 退出临界区 */
void os_svc_exit_critical(void)
{
    taskEXIT_CRITICAL();
}

/* ================================================================
 *  动态内存
 * ================================================================ */

/* 从 RTOS 堆分配内存 */
void *os_svc_malloc(uint32_t size)
{
    return pvPortMalloc(size);
}

/* 释放 RTOS 堆内存 */
void os_svc_free(void *ptr)
{
    if (ptr)
        vPortFree(ptr);
}

/* ================================================================
 *  系统信息（调试/监控）
 * ================================================================ */

/* 获取堆容量、余量及空闲块统计。 */
void os_svc_get_heap_info(os_heap_info_t *info)
{
    HeapStats_t stats;

    if (!info) return;

    /* 暂停任务分配，保证各字段来自同一次堆快照。 */
    vTaskSuspendAll();
    vPortGetHeapStats(&stats);
    info->total    = (uint32_t)configTOTAL_HEAP_SIZE;
    info->free     = (uint32_t)stats.xAvailableHeapSpaceInBytes;
    info->min_free = (uint32_t)stats.xMinimumEverFreeBytesRemaining;
    info->largest_free = (uint32_t)stats.xSizeOfLargestFreeBlockInBytes;
    info->free_blocks = (uint32_t)stats.xNumberOfFreeBlocks;
    (void)xTaskResumeAll();
}

/* 获取当前任务总数 */
uint32_t os_svc_get_task_count(void)
{
    return (uint32_t)uxTaskGetNumberOfTasks();
}

int os_svc_get_current_task_run_time(uint64_t *task_time, uint64_t *total_time)
{
    if (!task_time || !total_time) return ERR_PARAM;
#if (configGENERATE_RUN_TIME_STATS == 1)
    taskENTER_CRITICAL();
    *task_time = (uint64_t)ulTaskGetRunTimeCounter(NULL);
    *total_time = (uint64_t)portGET_RUN_TIME_COUNTER_VALUE();
    taskEXIT_CRITICAL();
    return ERR_OK;
#else
    return ERR_NOT_READY;
#endif
}

/* 获取任务列表快照字符串 */
void os_svc_get_task_list(char *buf, uint32_t buf_size)
{
    if (!buf || buf_size == 0) return;

    vTaskList(buf);
}

/* 获取任务状态、栈余量与运行计数快照。 */
uint32_t os_svc_get_task_info_array(os_task_info_t *info, uint32_t max_count,
                                uint64_t *total_run_time)
{
    UBaseType_t  task_count;
    TaskStatus_t *status;
    UBaseType_t  actual_count;
    uint32_t     count;
    TaskHandle_t current;

    if (!info || max_count == 0) return 0;

    task_count = uxTaskGetNumberOfTasks();
    if (task_count == 0) return 0;

    status = (TaskStatus_t *)pvPortMalloc(task_count * sizeof(TaskStatus_t));
    if (!status) return 0;

    /* 嵌套挂起覆盖采集和转换，避免其他任务在转换时改变栈或删除任务。 */
    vTaskSuspendAll();
    current = xTaskGetCurrentTaskHandle();
#if (configGENERATE_RUN_TIME_STATS == 1)
    {
        configRUN_TIME_COUNTER_TYPE total;
        actual_count = uxTaskGetSystemState(status, task_count, &total);
        if (total_run_time) *total_run_time = (uint64_t)total;
    }
#else
    actual_count = uxTaskGetSystemState(status, task_count, NULL);
    if (total_run_time) *total_run_time = 0;
#endif

    count = (uint32_t)(actual_count < (UBaseType_t)max_count ? actual_count : (UBaseType_t)max_count);

    for (uint32_t i = 0; i < count; i++) {
        info[i].name             = status[i].pcTaskName;
        info[i].stack_hwm        = (uint32_t)status[i].usStackHighWaterMark;
        info[i].stack_min_bytes  = info[i].stack_hwm * sizeof(StackType_t);
        info[i].stack_total_bytes = 0u;
        info[i].stack_free_bytes = 0u;
#if (configRECORD_STACK_HIGH_ADDRESS == 1) && (portSTACK_GROWTH < 0)
        {
            uintptr_t base = (uintptr_t)status[i].pxStackBase;
            uintptr_t end = (uintptr_t)status[i].pxEndOfStack;
            uintptr_t sp = (uintptr_t)status[i].pxTopOfStack;
            /* CM4F 初始栈顶向下对齐；补回顶部对齐保留，容量按端口对齐计。 */
            uintptr_t limit = (end + sizeof(StackType_t) + portBYTE_ALIGNMENT - 1u) &
                              ~((uintptr_t)portBYTE_ALIGNMENT - 1u);

            /* 当前任务的 TCB 保存的是上次切出时的 SP，必须读取正在使用的 PSP。 */
            if (status[i].xHandle == current) sp = (uintptr_t)__get_PSP();
            if (limit > base && sp >= base && sp <= limit) {
                info[i].stack_total_bytes = (uint32_t)(limit - base);
                info[i].stack_free_bytes = (uint32_t)(sp - base);
            }
        }
#else
        (void)current;
#endif
        info[i].priority         = (uint32_t)status[i].uxCurrentPriority;
        info[i].run_time_counter = (uint64_t)status[i].ulRunTimeCounter;

        switch (status[i].eCurrentState) {
        case eRunning:   info[i].state = OS_TASK_STATE_RUNNING;   break;
        case eReady:     info[i].state = OS_TASK_STATE_READY;     break;
        case eBlocked:   info[i].state = OS_TASK_STATE_BLOCKED;   break;
        case eSuspended: info[i].state = OS_TASK_STATE_SUSPENDED; break;
        case eDeleted:   info[i].state = OS_TASK_STATE_DELETED;   break;
        default:         info[i].state = OS_TASK_STATE_INVALID;   break;
        }
    }

    (void)xTaskResumeAll();
    vPortFree(status);
    return count;
}

