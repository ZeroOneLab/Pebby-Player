#ifndef OS_SVC_H
#define OS_SVC_H

#include <stdint.h>

/* ================================================================
 *  不透明句柄（隐藏 RTOS 具体类型）
 * ================================================================ */

typedef void *os_task_handle_t;          /**< 任务句柄       */
typedef void *os_queue_handle_t;         /**< 队列句柄       */
typedef void *os_semaphore_handle_t;     /**< 信号量句柄     */
typedef void *os_mutex_handle_t;         /**< 互斥锁句柄     */
typedef void *os_timer_handle_t;         /**< 软件定时器句柄 */
typedef void *os_event_group_handle_t;   /**< 事件组句柄     */

/* ================================================================
 *  任务优先级
 * ================================================================ */

#define OS_PRIO_IDLE      0  /**< 空闲       */
#define OS_PRIO_LOW       1  /**< 低优先级   */
#define OS_PRIO_NORMAL    2  /**< 普通优先级 */
#define OS_PRIO_HIGH      3  /**< 高优先级   */
#define OS_PRIO_CRITICAL  4  /**< 关键优先级 */

/* ================================================================
 *  超时常量
 * ================================================================ */

#define OS_WAIT_FOREVER   0xFFFFFFFF  /**< 永久等待         */
#define OS_NO_WAIT        0           /**< 不等待（0 ms）   */

/* ================================================================
 *  任务管理
 * ================================================================ */

/**
 * @brief   创建任务
 * @param   [in] name:       任务名称（调试用）
 * @param   [in] func:       任务入口函数
 * @param   [in] arg:        传递给任务函数的参数
 * @param   [in] stack_size: 栈大小（字）
 * @param   [in] priority:   优先级（OS_PRIO_xxx）
 * @retval  非 NULL  任务句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_task_handle_t os_svc_task_create(const char *name,
                                void (*func)(void *),
                                void *arg,
                                uint32_t stack_size,
                                uint32_t priority);

/**
 * @brief   删除任务
 * @param   [in] task: 任务句柄
 * @retval  无
 */
void os_svc_task_delete(os_task_handle_t task);

/**
 * @brief   取当前任务句柄
 * @retval  当前任务的句柄（非 NULL）
 * @note    用途：模块自检"本 API 是否在预期任务上下文被调用"，
 *          把跨任务误用挡在开发期，而不是靠注释约定。
 *          典型用法：模块自检"本 API 是否只在预期任务上下文被调用"。
 *          可在任意上下文调用（含中断，但中断内无任务语义）。
 */
void *os_svc_get_current_task(void);

/**
 * @brief   任务延时（至少 ms 毫秒）
 * @param   [in] ms: 延时毫秒数；内部向上取整到 tick 整数倍
 * @retval  无
 * @note    ms = 0 时仅让出一次 CPU（等价 vTaskDelay(0)）；时间精度为 1 个 tick。
 */
void os_svc_task_delay(uint32_t ms);

/**
 * @brief   精确周期延时（自动补偿执行时间）
 * @param   [in/out] prev_wake_ms: 上次唤醒时刻（ms）；使用前先初始化为 os_svc_get_tick_ms() 的返回值，再传入其地址
 * @param   [in]     period_ms:    周期（ms）；内部向上取整到 tick 的整数倍
 * @retval  无
 * @note    内部自动 ms ↔ tick 转换。prev_wake_ms 由本函数更新，调用方不应修改。
 * @note    精度为 1 个 tick；period_ms 小于 1 个 tick 时按 1 个 tick 处理。
 */
void os_svc_task_delay_until(uint32_t *prev_wake_ms, uint32_t period_ms);

/**
 * @brief   挂起任务
 * @param   [in] task: 任务句柄
 * @retval  无
 */
void os_svc_task_suspend(os_task_handle_t task);

/**
 * @brief   恢复任务
 * @param   [in] task: 任务句柄
 * @retval  无
 */
void os_svc_task_resume(os_task_handle_t task);

/* ================================================================
 *  队列
 * ================================================================ */

/**
 * @brief   创建队列
 * @param   [in] item_count: 队列容量（元素个数）
 * @param   [in] item_size:  每个元素大小（字节）
 * @retval  非 NULL  队列句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_queue_handle_t os_svc_queue_create(uint32_t item_count, uint32_t item_size);

/**
 * @brief   向队列发送数据（任务上下文）
 * @param   [in] queue:      队列句柄
 * @param   [in] data:       数据指针
 * @param   [in] timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  ERR_OK       发送成功
 * @retval  ERR_TIMEOUT  超时（队列满）
 * @retval  ERR_FAIL     参数无效
 */
int os_svc_queue_send(os_queue_handle_t queue, const void *data, uint32_t timeout_ms);

/**
 * @brief   从队列接收数据（任务上下文）
 * @param   [in]  queue:      队列句柄
 * @param   [out] data:       接收缓冲区
 * @param   [in]  timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  ERR_OK       接收成功
 * @retval  ERR_TIMEOUT  超时（队列空）
 * @retval  ERR_FAIL     参数无效
 */
int os_svc_queue_recv(os_queue_handle_t queue, void *data, uint32_t timeout_ms);

/**
 * @brief   向队列发送数据（ISR 上下文）
 * @param   [in] queue: 队列句柄
 * @param   [in] data:  数据指针
 * @retval  ERR_OK    发送成功
 * @retval  ERR_FAIL  参数无效或队列满
 */
int os_svc_queue_send_isr(os_queue_handle_t queue, const void *data);

/* ================================================================
 *  信号量
 * ================================================================ */

/**
 * @brief   创建计数信号量
 * @param   [in] max_count:     最大计数值
 * @param   [in] initial_count: 初始计数值
 * @retval  非 NULL  信号量句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_semaphore_handle_t os_svc_semaphore_create(uint32_t max_count, uint32_t initial_count);

/**
 * @brief   获取信号量（任务上下文）
 * @param   [in] sem:        信号量句柄
 * @param   [in] timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  ERR_OK       获取成功
 * @retval  ERR_TIMEOUT  超时
 * @retval  ERR_FAIL     参数无效
 */
int os_svc_semaphore_take(os_semaphore_handle_t sem, uint32_t timeout_ms);

/**
 * @brief   释放信号量（任务上下文）
 * @param   [in] sem: 信号量句柄
 * @retval  ERR_OK    释放成功
 * @retval  ERR_FAIL  参数无效
 */
int os_svc_semaphore_give(os_semaphore_handle_t sem);

/**
 * @brief   释放信号量（ISR 上下文）
 * @param   [in] sem: 信号量句柄
 * @retval  ERR_OK    释放成功
 * @retval  ERR_FAIL  参数无效
 */
int os_svc_semaphore_give_isr(os_semaphore_handle_t sem);

/**
 * @brief   删除信号量
 * @param   [in] sem: 信号量句柄
 * @retval  无
 */
void os_svc_semaphore_delete(os_semaphore_handle_t sem);

/* ================================================================
 *  互斥锁
 * ================================================================ */

/**
 * @brief   创建互斥锁
 * @param   无
 * @retval  非 NULL  互斥锁句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_mutex_handle_t os_svc_mutex_create(void);

/**
 * @brief   加锁（任务上下文）
 * @param   [in] mutex:      互斥锁句柄
 * @param   [in] timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  ERR_OK       加锁成功
 * @retval  ERR_TIMEOUT  超时
 * @retval  ERR_FAIL     参数无效
 */
int os_svc_mutex_lock(os_mutex_handle_t mutex, uint32_t timeout_ms);

/**
 * @brief   解锁（任务上下文）
 * @param   [in] mutex: 互斥锁句柄
 * @retval  ERR_OK    解锁成功
 * @retval  ERR_FAIL  参数无效
 */
int os_svc_mutex_unlock(os_mutex_handle_t mutex);

/* ================================================================
 *  递归互斥锁（同一任务可重复加锁，用于回调嵌套）
 * ================================================================ */

/**
 * @brief   创建递归互斥锁
 * @param   无
 * @retval  非 NULL  互斥锁句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_mutex_handle_t os_svc_mutex_create_recursive(void);

/**
 * @brief   递归加锁（任务上下文）
 * @param   [in] mutex:      互斥锁句柄
 * @param   [in] timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  ERR_OK       加锁成功
 * @retval  ERR_TIMEOUT  超时
 * @retval  ERR_FAIL     参数无效
 */
int os_svc_mutex_lock_recursive(os_mutex_handle_t mutex, uint32_t timeout_ms);

/**
 * @brief   递归解锁（任务上下文）
 * @param   [in] mutex: 互斥锁句柄
 * @retval  ERR_OK    解锁成功
 * @retval  ERR_FAIL  参数无效
 */
int os_svc_mutex_unlock_recursive(os_mutex_handle_t mutex);

/**
 * @brief   删除互斥锁（普通锁 / 递归锁通用）
 * @param   [in] mutex: 互斥锁句柄（NULL 时无操作）
 * @retval  无
 * @note    调用前须确保没有任务持有或等待该锁
 */
void os_svc_mutex_delete(os_mutex_handle_t mutex);

/* ================================================================
 *  事件组
 * ================================================================ */

/**
 * @brief   创建事件组
 * @param   无
 * @retval  非 NULL  事件组句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_event_group_handle_t os_svc_event_group_create(void);

/**
 * @brief   等待事件位（任务上下文）
 * @param   [in] eg:         事件组句柄
 * @param   [in] bits:       等待的事件位掩码
 * @param   [in] clear:      1 = 满足后自动清除；0 = 不清除
 * @param   [in] wait_all:   1 = 等待全部位；0 = 等待任意位
 * @param   [in] timeout_ms: 超时（ms）；OS_WAIT_FOREVER / OS_NO_WAIT
 * @retval  当前事件位值（超时时可能不满足条件，调用方需自行判断）
 */
uint32_t os_svc_event_group_wait(os_event_group_handle_t eg,
                             uint32_t bits, int clear, int wait_all,
                             uint32_t timeout_ms);

/**
 * @brief   设置事件位（任务上下文）
 * @param   [in] eg:   事件组句柄
 * @param   [in] bits: 要设置的事件位掩码
 * @retval  设置后的事件位值
 */
uint32_t os_svc_event_group_set(os_event_group_handle_t eg, uint32_t bits);

/**
 * @brief   设置事件位（ISR 上下文）
 * @param   [in] eg:   事件组句柄
 * @param   [in] bits: 要设置的事件位掩码
 * @retval  设置后的事件位值
 */
uint32_t os_svc_event_group_set_isr(os_event_group_handle_t eg, uint32_t bits);

/* ================================================================
 *  软件定时器
 * ================================================================ */

/**
 * @brief   定时器回调函数类型
 * @param   [in] timer: 定时器句柄
 * @retval  无
 */
typedef void (*os_timer_callback_t)(os_timer_handle_t timer);

/**
 * @brief   创建软件定时器
 * @param   [in] name:        定时器名称（调试用）
 * @param   [in] period_ms:   周期（毫秒）；内部向上取整到 tick 整数倍
 * @param   [in] auto_reload: 1 = 自动重载（周期）；0 = 单次触发
 * @param   [in] id:          定时器 ID（回调中可通过 os_svc_timer_get_id 获取）
 * @param   [in] callback:    回调函数
 * @retval  非 NULL  定时器句柄
 * @retval  NULL     创建失败（内存不足）
 */
os_timer_handle_t os_svc_timer_create(const char *name,
                                  uint32_t period_ms,
                                  uint8_t auto_reload,
                                  void *id,
                                  os_timer_callback_t callback);

/**
 * @brief   启动定时器
 * @param   [in] timer:      定时器句柄
 * @param   [in] timeout_ms: 阻塞等待命令入队的超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_FAIL     参数无效
 * @retval  ERR_TIMEOUT  超时
 */
int os_svc_timer_start(os_timer_handle_t timer, uint32_t timeout_ms);

/**
 * @brief   停止定时器
 * @param   [in] timer:      定时器句柄
 * @param   [in] timeout_ms: 阻塞等待命令入队的超时（ms）
 * @retval  ERR_OK       成功
 * @retval  ERR_FAIL     参数无效
 * @retval  ERR_TIMEOUT  超时
 */
int os_svc_timer_stop(os_timer_handle_t timer, uint32_t timeout_ms);

/**
 * @brief   删除定时器
 * @param   [in] timer: 定时器句柄
 * @retval  无
 */
void os_svc_timer_delete(os_timer_handle_t timer);

/**
 * @brief   获取定时器 ID（在回调中使用）
 * @param   [in] timer: 定时器句柄
 * @retval  创建时传入的 id 指针
 */
void *os_svc_timer_get_id(os_timer_handle_t timer);

/* ================================================================
 *  系统控制
 * ================================================================ */

/**
 * @brief   启动调度器
 * @param   无
 * @retval  无
 * @note    调用后不会返回，RTOS 开始调度任务
 */
void os_svc_start_scheduler(void);

/**
 * @brief   停止调度器
 * @param   无
 * @retval  无
 */
void os_svc_stop_scheduler(void);

/**
 * @brief   获取系统 tick 计数
 * @param   无
 * @retval  系统启动以来的 tick 数
 */
uint32_t os_svc_get_tick_count(void);

/**
 * @brief   获取系统启动以来的毫秒数（tick → ms 转换）
 * @param   无
 * @retval  系统启动以来的毫秒数
 * @note    与 os_svc_get_tick_count() 不同，本函数自动根据 configTICK_RATE_HZ
 *          将 tick 转换为毫秒。适用于所有需要挂钟时间的场景（超时判断、时间戳、
 *          os_svc_task_delay_until 参数等）。os_svc_get_tick_count() 仅用于内部实现。
 */
uint32_t os_svc_get_tick_ms(void);

/**
 * @brief   获取 tick 频率
 * @param   无
 * @retval  tick 频率（Hz），即每秒 tick 数
 */
uint32_t os_svc_get_tick_rate(void);

/* ================================================================
 *  动态内存
 * ================================================================ */

/**
 * @brief   从 RTOS 堆分配内存
 * @param   [in] size: 请求字节数
 * @retval  非 NULL  分配的内存指针
 * @retval  NULL     内存不足
 */
void *os_svc_malloc(uint32_t size);

/**
 * @brief   释放 RTOS 堆内存
 * @param   [in] ptr: 待释放指针；NULL 时无操作
 * @retval  无
 */
void os_svc_free(void *ptr);

/* ================================================================
 *  临界区保护
 * ================================================================ */

/**
 * @brief   查询当前是否运行在中断上下文（含异常处理）
 * @param   无
 * @retval  0    任务上下文
 * @retval  非0  中断上下文
 * @note    中断上下文内不得调用任务级 API（阻塞等待、调度锁等）。
 */
int os_svc_in_isr(void);

/**
 * @brief   锁定调度器（禁止任务切换，中断仍响应）
 * @param   无
 * @retval  无
 */
void os_svc_sched_lock(void);

/**
 * @brief   解锁调度器
 * @param   无
 * @retval  无
 */
void os_svc_sched_unlock(void);

/**
 * @brief   进入临界区（屏蔽"安全区"中断 5~15，并防止内核数据被并发访问）
 * @param   无
 * @retval  无
 * @note    逻辑优先级 0~4 的"免屏蔽"中断仍会响应；可调用 API 的 ISR 必须配在 5~14；
 *          临界区内禁止阻塞操作和冗长日志。
 */
void os_svc_enter_critical(void);

/**
 * @brief   退出临界区
 * @param   无
 * @retval  无
 */
void os_svc_exit_critical(void);

/* ================================================================
 *  系统信息（调试/监控专用）—— 堆内存
 * ================================================================ */

/** @brief 堆内存统计信息 */
typedef struct {
    uint32_t total;        /**< 堆容量（字节） */
    uint32_t free;         /**< 当前空闲量（字节） */
    uint32_t min_free;     /**< 启动以来最低空闲量（字节） */
    uint32_t largest_free; /**< 当前最大空闲块字节，含分配器元数据 */
    uint32_t free_blocks;  /**< 当前空闲块数量 */
} os_heap_info_t;

/**
 * @brief   获取堆内存统计信息
 * @param   [out] info: 堆信息结构体指针
 * @retval  无
 */
void os_svc_get_heap_info(os_heap_info_t *info);

/* ================================================================
 *  系统信息（调试/监控专用）—— 任务列表
 * ================================================================ */

/**
 * @brief   获取当前任务总数
 * @param   无
 * @retval  任务数量
 */
uint32_t os_svc_get_task_count(void);

/**
 * @brief   获取任务列表快照（可读字符串）
 * @param   [out] buf:      输出缓冲区
 * @param   [in]  buf_size: 缓冲区大小（字节）
 * @retval  无
 * @note    输出为多行文本，每行一个任务（Name\tState\tPrio\tStackFree\tTask#）
 */
void os_svc_get_task_list(char *buf, uint32_t buf_size);

/* ================================================================
 *  系统信息（调试/监控专用）—— 结构化任务快照
 * ================================================================ */

/** @brief 任务状态枚举（RTOS 无关） */
typedef enum {
    OS_TASK_STATE_RUNNING   = 0,  /**< 正在运行 */
    OS_TASK_STATE_READY     = 1,  /**< 就绪     */
    OS_TASK_STATE_BLOCKED   = 2,  /**< 阻塞     */
    OS_TASK_STATE_SUSPENDED = 3,  /**< 挂起     */
    OS_TASK_STATE_DELETED   = 4,  /**< 已删除   */
    OS_TASK_STATE_INVALID   = 5,  /**< 无效     */
} os_task_state_t;

/** @brief 单个任务的运行时快照 */
typedef struct {
    const char      *name;              /**< 任务名称                       */
    uint32_t         stack_hwm;         /**< 栈高水位（字）                 */
    uint32_t         stack_total_bytes; /**< 栈容量，含端口顶部对齐保留（字节） */
    uint32_t         stack_free_bytes;  /**< 栈指针快照下的剩余量（字节） */
    uint32_t         stack_min_bytes;   /**< 填充值扫描估算的最低剩余量（字节） */
    uint32_t         priority;          /**< 当前优先级                     */
    os_task_state_t  state;             /**< 任务状态                       */
    uint64_t         run_time_counter;  /**< 累计运行计数，单位由统计时基定义 */
} os_task_info_t;

/**
 * @brief   获取所有任务的运行时快照
 * @param   [out] info:           任务信息数组
 * @param   [in]  max_count:      数组最大容量
 * @param   [out] total_run_time: 系统总运行时间计数器（可为 NULL；需启用运行统计）
 * @retval  实际填充的任务数量（0 表示失败）
 */
uint32_t os_svc_get_task_info_array(os_task_info_t *info, uint32_t max_count,
                                uint64_t *total_run_time);

/** @brief 在任务上下文采集当前任务和系统总运行计数，使用同一运行时钟。 */
int os_svc_get_current_task_run_time(uint64_t *task_time, uint64_t *total_time);

#endif /* OS_SVC_H */
