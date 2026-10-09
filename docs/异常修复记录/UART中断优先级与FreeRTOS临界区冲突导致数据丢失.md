# UART 接收丢数据：中断优先级与 FreeRTOS 临界区冲突

## 典型场景

你有一个外设 ISR，负责接收高速数据。比如：

```c
// USART2 接收中断 —— 每收到一个字节就写入环形缓冲
void USART2_IRQHandler(void)
{
    if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_RXNE)) {
        uint8_t byte = (uint8_t)(huart2.Instance->DR & 0xFF);
        ring_buf_push(&g_rx_buf, byte);
    }
    if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_ORE)) {
        __HAL_UART_CLEAR_OREFLAG(&huart2);  // 静默清除
    }
}
```

ISR 本身没问题，逻辑正确。波特率 115200（每字节 ~87μs），ISR 执行只需 ~1μs，完全跟得上。

**现象**：长时间接收大数据包时（几 KB 到几十 KB），实际收到的字节数**随机偏少**——丢了 0.1%~1% 的数据。数据包越大，丢得越多。每次丢的字节数不固定，重试几次可能又正常。

## 排查过程

| 实验 | 结果 | 推论 |
|------|------|------|
| 降低波特率到 9600 | 不丢 | 和 ISR 绝对速度无关 |
| 关闭其他外设中断 | 有时不丢 | 可能有中断互斥 |
| 在 ORE 中断加日志 | 看到 ORE 触发 | **确认是硬件溢出丢字节** |
| 检查 ISR 优先级配置 | USART2 = priority 10 | — |
| 检查 FreeRTOS 临界区屏蔽范围 | BASEPRI = 5（屏蔽 5-15） | **USART2 优先级 10 在屏蔽范围内！** |

## 根因分析

### 前置知识：Cortex-M 中断优先级

- STM32F4 使用 **4-bit** 优先级，共 16 级（0~15）
- **数值越小 = 优先级越高**（0 最高，15 最低）
- `HAL_NVIC_SetPriority(IRQn, x, 0)` 中的 `x` 直接对应这 16 级

### FreeRTOS 临界区怎么保护内核？

FreeRTOS 修改内核数据结构（任务就绪链表、信号量队列等）时，使用 `BASEPRI` 寄存器做保护：

```c
// taskENTER_CRITICAL() 的实质
__set_BASEPRI(configMAX_SYSCALL_INTERRUPT_PRIORITY);
// ... 内核正在修改任务链表、队列等 ...
__set_BASEPRI(0);   // taskEXIT_CRITICAL()
```

**`BASEPRI` 的屏蔽规则**：所有优先级 **≥ BASEPRI 值** 的中断被屏蔽。优先级 < BASEPRI 的中断不受影响。

### 你的系统中发生了什么？

假设 `configMAX_SYSCALL_INTERRUPT_PRIORITY = 0x50`（优先级 5）：

```
优先级数值: 0 (最高) ─── 4 ─── 5 (分界线) ─── 15 (最低)
                          ↑
              BASEPRI = 5 (屏蔽 >= 5)

USART2 = 10  →  在屏蔽范围内  →  临界区期间 ISR 被延迟
```

UART 在 115200 波特率下，**每 87μs 一个字节**。如果 ISR 被延迟超过 87μs，硬件移位寄存器收到新字节时 DR 还未被读取 → **ORE（Overrun Error）**→ 新字节丢失。

```
时间轴：
  T0:     字节 N 进入 DR，RXNE 置位
  T0+10μs: FreeRTOS 进入临界区，BASEPRI=5 → USART2 ISR 被屏蔽
  T0+87μs: 字节 N+1 移位完成，但 DR 仍被字节 N 占用 → ORE！
           └─ 字节 N+1 永久丢失
  T0+150μs: FreeRTOS 退出临界区，BASEPRI=0
  T0+151μs: USART2 ISR 终于执行，读取字节 N
           检查 ORE 标志 → 清除（静默）
```

**每个 FreeRTOS API 调用（`xQueueSend`、`xSemaphoreGive`、`vTaskDelay` 等）内部都会短暂进入临界区。** 大数据包传输时间更长，经历的临界区更多，丢字节概率更高。

### 为什么"重试几次就好"？

丢失纯属概率事件——取决于 UART 字节的到达时刻是否恰好落在某个临界区窗口内。每次重试，时序略有不同，可能就避开了。

## 如何知道自己中了这个坑

1. **数据包越大越容易丢**——因为传输时间长，碰到的临界区多
2. **ORE 标志被静默清除**——检查 ISR 中是否有 `__HAL_UART_CLEAR_OREFLAG` 但没有日志
3. **ISR 优先级 ≥ FreeRTOS `configMAX_SYSCALL_INTERRUPT_PRIORITY`**（被屏蔽了）
4. **降低波特率或关掉其他功能后问题消失**——因为减少了临界区碰撞概率

快速验证方法：临时在 ORE 分支加日志/计数器，看丢数据时 ORE 是否在增长：

```c
if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_ORE)) {
    __HAL_UART_CLEAR_OREFLAG(&huart2);
    g_ore_count++;  // 加一个全局计数器，丢数据时观察它
}
```

## 解决方案

### 方案 1：提高 ISR 优先级（推荐，条件允许时）

把 ISR 优先级提到 FreeRTOS 屏蔽线**以上**（数值更小）：

```c
// 改前：优先级 10，被临界区屏蔽
HAL_NVIC_SetPriority(USART2_IRQn, 10, 0);

// 改后：优先级 4，不被临界区屏蔽
HAL_NVIC_SetPriority(USART2_IRQn, 4, 0);
```

**⚠️ 硬性约束**：优先级 < `configMAX_SYSCALL` 的 ISR **禁止调用任何 FreeRTOS FromISR API**（`xSemaphoreGiveFromISR`、`xQueueSendFromISR`、`portYIELD_FROM_ISR` 等）。因为此类 ISR 可以抢占内核临界区，闯入后调用 API 会破坏内核数据结构，导致随机死锁或崩溃。

如果 ISR 只做纯硬件操作（读寄存器、memcpy、翻转 GPIO、设置标志位），方案 1 是最简洁的。

### 方案 2：减少临界区时长

排查项目中是否有**长临界区**——常见嫌疑：

- 日志输出加锁用了 `taskENTER_CRITICAL()` 而非互斥锁 → 改为互斥锁
- Flash 写入在临界区内 → FlashDB 等库的锁是必要的，但确保不滥用
- HAL 库某些阻塞函数内部有关中断操作 → 检查 HAL 实现

### 方案 3：使用 DMA 接收（终极方案）

```c
// DMA 循环模式 + 空闲中断：硬件自动收数据到缓冲，CPU 零干预
HAL_UARTEx_ReceiveToIdle_DMA(&huart2, g_dma_buf, DMA_BUF_SIZE);
```

DMA 不依赖 ISR 响应速度，彻底消灭 ORE。适合高吞吐、长数据帧场景。

## 相关知识：FreeRTOS 中断优先级模型

```
优先级 0-4:   "不受限区" — 不被 FreeRTOS 临界区屏蔽
              ✅ 可做硬件操作（读寄存器、DMA、GPIO）
              ❌ 禁止调用 x...FromISR() API

优先级 5-15:  "安全区" — 被 FreeRTOS 临界区屏蔽
              ✅ 可调用 x...FromISR() API（安全，不破坏内核）
              ⚠️  临界区期间 ISR 被延迟 → 时效敏感外设可能丢数据
```

**选哪个区，取决于 ISR 的需求**：
- 需要通知任务的（信号量、队列）→ 安全区（5-15）
- 对延迟敏感的纯硬件操作（高速 UART、精确定时器）→ 不受限区（0-4）

> 参考 FreeRTOS 官方文档：[Interrupt Priority Management](https://www.freertos.org/RTOS-Cortex-M3-M4.html)

## 延伸：`taskENTER_CRITICAL` vs 互斥锁

| | `taskENTER_CRITICAL()` | 互斥锁 (`xSemaphoreTakeRecursive`) |
|---|---|---|
| 保护范围 | 中断 + 任务切换 | 仅任务间互斥 |
| 实现方式 | 设置 BASEPRI 屏蔽中断 | 信号量（不关中断） |
| 对 ISR 的影响 | 屏蔽 ≥ BASEPRI 的所有中断 | **无影响** |
| 适用场景 | Flash 写入等必须关中断的操作 | 防止多任务数据竞争 |
| 耗时 | 应极短（微秒级） | 可较长（毫秒级无影响） |

**原则**：能用互斥锁就不用临界区。临界区只用于真正需要关中断的场景（Flash 操作、极短的关键代码段）。
