# FreeRTOS + STM32：中断优先级配置错误导致的随机死锁

## 典型场景

你有一个外设 ISR，需要在中断里通知任务。比如：

```c
// DMA 传输完成中断 → 释放信号量，唤醒数据处理任务
void DMA_Complete_IRQHandler(void)
{
    BaseType_t higher_priority_woken = pdFALSE;
    xSemaphoreGiveFromISR(g_dma_done_sem, &higher_priority_woken);
    portYIELD_FROM_ISR(higher_priority_woken);
}
```

任务侧等待信号量：

```c
void DataProcess_Task(void *arg)
{
    while (1) {
        xSemaphoreTake(g_dma_done_sem, pdMS_TO_TICKS(100));  // 超时 100ms
        // 处理数据...
    }
}
```

**现象**：系统运行一段时间后（几秒到几分钟不等，完全随机），这个任务**永久卡死**——信号量超时 100ms 不生效，其他任务正常。

## 排查过程

### 典型调试路径

**第一步**：在信号量前后加打印，发现任务停在 `xSemaphoreTake()`，但设定的超时没有触发。→ 说明 FreeRTOS 内核内部状态已损坏。

**第二步**：做对照实验：

| 实验 | 结果 | 推论 |
|------|------|------|
| 信号量换成 `vTaskDelay(20ms)` 轮询 | 不卡死 | ISR / 外设本身没问题 |
| 去掉 ISR 中的 `portYIELD_FROM_ISR` | 不卡死 | **问题出在 ISR → 任务上下文切换** |

> ⚠️ **关键信号**：如果去掉 `portYIELD_FROM_ISR` 后问题消失，大概率是**中断优先级配置错误**。

**第三步**：检查 ISR 的优先级：

```c
// 常见于 STM32CubeMX 生成的代码
HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 0, 0);  // 优先级 = 0（最高！）
```

再对比 `FreeRTOSConfig.h`：

```c
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     0x50   // 4-bit = 5
```

**DMA 中断优先级 0 < configMAX_SYSCALL_INTERRUPT_PRIORITY 5 → 💥 这就是根因。**

## 根因分析

### 前置知识：Cortex-M 中断优先级

- STM32F4 使用 **4-bit** 优先级，共 16 级（0~15）
- **数值越小 = 优先级越高**（0 最高，15 最低）
- `HAL_NVIC_SetPriority(IRQn, x, 0)` 中的 `x` 直接对应这 16 级

### FreeRTOS 临界区如何保护内核数据？

FreeRTOS 修改内核数据结构（任务就绪链表、信号量队列等）时，使用 `BASEPRI` 寄存器做保护：

```c
// taskENTER_CRITICAL() 的实质
__set_BASEPRI(configMAX_SYSCALL_INTERRUPT_PRIORITY);
// ... 内核正在修改任务链表 ...
__set_BASEPRI(0);   // taskEXIT_CRITICAL()
```

**`BASEPRI` 的屏蔽规则**：

> 屏蔽所有优先级数值 **≥ BASEPRI** 的中断。**BASEPRI = 0 是特殊值，表示"不屏蔽任何中断"。**

因此存在一条分界线：

```
中断优先级（数值越小越高）
────────────────────────────────────────────────
 0 ──── 4      │   5 ──── 14      │    15
 ❌ 不受屏蔽    │   ✅ 受屏蔽      │  Kernel
 可闯入临界区  │   临界区安全     │  PendSV/SysTick
 不能调 API    │   可以调 API     │
               │                  │
      configMAX_SYSCALL_INTERRUPT_PRIORITY = 5
```

**在"不受屏蔽"区域的中断，可以在临界区内打断内核 → 如果此时调用 FreeRTOS API → 内核数据被并发破坏。**

### 崩溃时序还原

```
时间轴：

  T1: 任务 A 调用 xSemaphoreTake()，FreeRTOS 进入临界区（BASEPRI = 5）
  T2: 内核正在把任务 A 从"就绪链表"移到"信号量等待链表"
  T3: 💥 DMA 中断到达（优先级 0，BASEPRI 不屏蔽它）
  T4: ISR 调用 xSemaphoreGiveFromISR() → 又去操作"信号量等待链表"
  T5: 两个执行流同时修改同一个链表 → 指针断裂 / 节点丢失 / 循环引用
  T6: portYIELD_FROM_ISR → 尝试基于损坏的链表做上下文切换 → 死锁
```

### 为什么去掉 `portYIELD_FROM_ISR` 后"好了"？

**内核数据在第 4 步已经被破坏了。** 去掉 `portYIELD_FROM_ISR` 只是不做"立即上下文切换"，被破坏的数据暂时没被用到。下一次 SysTick 或下一次 API 调用时，炸弹迟早会引爆。

**这是延迟崩溃，不是修复。**

### 为什么信号量超时也失效了？

`xSemaphoreTake(100ms)` 的超时依赖 FreeRTOS 的 tick 计数器和阻塞任务链表。这两个数据结构都在崩溃时序中被损坏了，超时机制自然失效。

## 修复

### 核心原则

> **所有调用 `x...FromISR()` 系列 API 的中断，优先级必须 ≥ `configMAX_SYSCALL_INTERRUPT_PRIORITY`（即分界线右侧）。**

```c
// ❌ 错误：优先级 0，在禁飞区
HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 0, 0);

// ✅ 正确：优先级 14，在 API 安全区（5~14）
HAL_NVIC_SetPriority(DMA1_Stream5_IRQn, 14, 0);
```

### 推荐的标准配置

`FreeRTOSConfig.h`（STM32CubeMX 默认值）：

```c
#define configKERNEL_INTERRUPT_PRIORITY          255U   // 4-bit = 15（kernel 专用，不动）
#define configMAX_SYSCALL_INTERRUPT_PRIORITY     0x50   // 4-bit = 5（API 安全分界线）
```

修复后的中断布局：

```
               ❌ 禁飞区           ✅ API 安全区        🔒 Kernel
               ─────────         ──────────         ─────────
               0 ─── 4           5 ─── 14              15
              (5 个级别)        (10 个级别)         PendSV/SysTick
```

## 核心知识点

### 三个配置宏的含义

| 宏 | 典型值 | 作用 |
|----|--------|------|
| `configKERNEL_INTERRUPT_PRIORITY` | 255（15） | PendSV / SysTick 的优先级，**必须最低** |
| `configMAX_SYSCALL_INTERRUPT_PRIORITY` | 0x50（5） | API 安全分界线，≥此值才能调 FromISR |
| `configMAX_API_CALL_INTERRUPT_PRIORITY` | — | 已废弃，忽略 |

### 8-bit 寄存器值 ↔ 4-bit 实际优先级换算

```
8-bit 寄存器值      右移 4 位 = 4-bit 实际优先级
─────────────────────────────────────────────
255 = 0xFF  ──→  0xF = 15  （最低，PendSV/SysTick）
 80 = 0x50  ──→  0x5 = 5   （API 安全分界线）
  0 = 0x00  ──→  0x0 = 0   （最高）
```

`HAL_NVIC_SetPriority()` 的第一个参数是 4-bit 值。CubeMX / STM32 HAL 帮你做了 `<< 4` 换算后写入寄存器。

### `configKERNEL_INTERRUPT_PRIORITY` 为什么必须是 255（15）？

PendSV 和 SysTick 是 FreeRTOS 的"心脏"：
- **PendSV**：执行任务上下文切换（A → B）
- **SysTick**：提供系统心跳（tick 计数、延时到期）

如果 PendSV 不是最低优先级：

```
用户 ISR（优先级 10）正在执行
    ↓
PendSV 触发（优先级 8 > 10，抢占 ISR）→ 切换到另一个任务
    ↓
ISR 的后半段代码在错误的任务上下文中执行 → 💥
```

**PendSV 必须等所有 ISR 都处理完才执行**，所以它必须是全局最低优先级。这是 Cortex-M 与 FreeRTOS 协同工作的核心设计约定。

### `portYIELD_FROM_ISR` 的作用与必要性

```c
BaseType_t higher = pdFALSE;
xSemaphoreGiveFromISR(sem, &higher);
portYIELD_FROM_ISR(higher);
```

| `higher` 的值 | `portYIELD_FROM_ISR` 的行为 |
|--------------|---------------------------|
| `pdTRUE` | 设置 PendSV，ISR 返回后**立即**切换到被唤醒的高优先级任务 |
| `pdFALSE` | 无操作，等下一个 SysTick 再调度 |

**必须保留它**。不调用会导致被唤醒的高优先级任务延迟最多一个 tick（通常 1ms）才能执行。对实时外设（DMA、UART、SPI 等）来说，这意味着数据可能来不及处理。

## 诊断技巧

遇到类似问题时的快速定位方法：

1. **去掉 ISR 中的 `portYIELD_FROM_ISR` 试试** → 如果问题消失，99% 是中断优先级配置错误。
2. **检查 `HAL_NVIC_SetPriority` 的第一个参数** → 对比 `configMAX_SYSCALL_INTERRUPT_PRIORITY >> 4`。
3. **启用 `configASSERT`** 可以在开发阶段捕获这类错误：

```c
#define configASSERT( x )  if ((x) == 0) { taskDISABLE_INTERRUPTS(); for(;;); }
```

FreeRTOS 内核中的 `vPortValidateInterruptPriority()` 会在启动时检查，如果配置不合法会触发断言。

## 一句话总结

> **CubeMX 默认把 DMA 中断优先级设为 0（硬件最高），但 FreeRTOS 要求从此类中断中调用 API 时，优先级必须 ≥ `configMAX_SYSCALL_INTERRUPT_PRIORITY`。否则 ISR 可以闯入内核临界区，并发破坏内核数据结构，导致随机死锁。修法：把 ISR 优先级降到安全区（5~14）。**
