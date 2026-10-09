# FreeRTOS Tick 频率与任务调度

> 澄清一个常见误区：tick 频率（`configTICK_RATE_HZ`）只影响**时间计量精度**，不影响**任务抢占的实时性**。

---

## 一、两种切换机制

任务切换分两条路径，机制完全不同：

```
┌──────────────────────────────────────────────────────────────┐
│  类型 1：API 驱动/ISR 唤醒 —— 立即抢占                          │
│  ─────────────────────────────────────                        │
│  触发：任务调用 FreeRTOS API（队列/信号量/延时/互斥锁 等）        │
│       或 ISR 中调用 FromISR 系列函数唤醒高优先级任务              │
│  延迟：微秒级，不等 tick                                       │
├──────────────────────────────────────────────────────────────┤
│  类型 2：Tick 中断（SysTick）—— 时间计量 + 被动兜底              │
│  ───────────────────────────────                               │
│  触发：硬件定时器固定周期中断                                    │
│  作用：                                                       │
│    · vTaskDelay / vTaskDelayUntil 的计时基准                   │
│    · 同优先级任务的时间片轮转（round-robin）                     │
│    · 软件定时器回调检查                                         │
│  延迟：最多 1 个 tick 周期                                     │
└──────────────────────────────────────────────────────────────┘
```

## 二、关键结论

> **任务能不能跑，取决于有没有更高优先级的 Ready 任务，不取决于 tick 到了没有。**

任务切换的推力来源：

| 推力来源 | 触发方式 | 切换延迟 |
|---|---|---|
| **主动让出** | 任务调用 `vTaskDelay` / `xQueueSend` / `xSemaphoreTake` 等 API | API 内部立即检查 |
| **ISR 唤醒** | ISR 调用 `xSemaphoreGiveFromISR` / `xQueueSendFromISR` 等 | ISR 退出时立刻检查 |
| **Tick 到期** | SysTick 中断，仅用于延时恢复 + 同优先级轮转 | 最多 1 tick |

实际系统中 90%+ 的切换走前两条路径，tick 只负责时间计量。

## 三、场景验证

以下场景均假设 **10Hz tick（100ms/周期）**，验证即使 tick 间隔很长，抢占仍然是立即的：

### 场景 1：API 触发抢占

```
Task_A (prio=0): 运行中
Task_B (prio=1): 阻塞在 xQueueReceive()，等 Task_A 发消息

  [0ms]     Task_A 调用 xQueueSend()
            └── FreeRTOS 内部：
                 1. 数据入队
                 2. 检查：谁在等这个队列？→ Task_B (prio=1)
                 3. Task_B 优先级更高 → 立即触发 PendSV
            └── Task_B 立刻开始运行  ← 不等 100ms tick
```

### 场景 2：主动休眠让出

```
Task_A (prio=0): 刚运行了 1ms，还剩 99ms 时间片
Task_A 调用 vTaskDelay(500)

  [1ms]     FreeRTOS 内部：
             1. Task_A 加入延时链表（500ms 后到期唤醒）
             2. Task_A 变为 Blocked
             3. 调度器遍历优先级表，选最高 Ready 任务运行
             4. 若无 Ready 任务 → 跑 Idle
            └── 立即生效，不等 100ms tick
```

### 场景 3：同优先级轮转才依赖 tick

```
Task_A (prio=1): 运行中，永不阻塞（死循环计算）
Task_B (prio=1): Ready

  Task_A 一直跑，Task_B 永远没机会 —— 因为没有 API 调用触发切换
  
  只有 SysTick 中断时，同优先级轮转才会发生：
  [100ms]   tick 中断 → 检查时间片 → Task_A 用完了 → 切到 Task_B
```

## 四、Tick 频率的实际影响

```
影响范围：
  ✅ vTaskDelay() 的时间分辨率 ← 低频率下短延时被截断，见第六节
  ✅ vTaskDelayUntil() 的周期精度
  ✅ 同优先级任务的时间片轮转粒度
  ✅ 软件定时器回调精度

不受影响：
  ❌ ISR → 高优先级任务的抢占延迟（微秒级，和 tick 无关）
  ❌ API 调用触发的抢占延迟（立即，和 tick 无关）
  ❌ 中断响应延迟
  ❌ taskYIELD() 的效果
```

### 频率对比

| | 10Hz | 100Hz | 1000Hz |
|---|---|---|---|
| Tick 周期 | 100ms | 10ms | 1ms |
| `vTaskDelay` 最小延时 | 100ms | 10ms | 1ms |
| 同优先级轮转粒度 | 100ms | 10ms | 1ms |
| ISR → 高优抢占 | 微秒级 | 微秒级 | 微秒级 |
| CPU 开销 | 极低 | 低 | 中等（F401@84MHz 通常无感） |

## 五、选频建议

| 系统类型 | 推荐频率 | 理由 |
|---|---|---|
| 低功耗 IoT 终端 | 100Hz | 10ms 分辨率够用，减少唤醒次数 |
| 常规嵌入式控制 | 100-1000Hz | 取决于延时精度需求 |
| 需要亚 ms 延时的场景 | 1000Hz | `vTaskDelay(1) = 1ms` 可用 |

## 六、`pdMS_TO_TICKS` 截断陷阱

这是本项目的真实踩坑记录。

### 问题公式

```
pdMS_TO_TICKS(ms) = (ms × configTICK_RATE_HZ) / 1000  （整数运算）
```

### 截断表

| `vTaskDelay(x)` | 10Hz (100ms) | 100Hz (10ms) | 1000Hz (1ms) |
|---|---|---|---|
| `delay(1)` | **0 tick = 0ms** | **0 tick = 0ms** | 1 tick = 1ms |
| `delay(5)` | 0 tick = 0ms | **0 tick = 0ms** | 5 tick = 5ms |
| `delay(10)` | 0 tick = 0ms | 1 tick = 10ms | 10 tick = 10ms |
| `delay(15)` | 0 tick = 0ms | **1 tick = 10ms** | 15 tick = 15ms |
| `delay(100)` | 1 tick = 100ms | 10 tick = 100ms | 100 tick = 100ms |

### 错误模式

```c
// ❌ 用累加虚拟延时做超时判断 —— tick 截断后就是 bug
uint32_t elapsed = 0;
do {
    vTaskDelay(5);          // 100Hz → 0ms ！你以为等了 5ms
    elapsed += 5;           // 变量却说过去了 5ms
    // ...
} while (elapsed < 100);   // 变量说等了 100ms，实际只过了 ~6ms
```

### 正确模式

```c
// ✅ 超时用真实时钟，delay 只负责让出 CPU
uint32_t start = os_get_tick_ms();
do {
    os_task_delay(5);       // 不在乎实际延迟多少，只让出 CPU
    // ...
} while ((int32_t)(os_get_tick_ms() - start) < timeout);
```

### 设计原则

- `vTaskDelay` 的语义是"把 CPU 让给别人"，不是"精确延时 N 毫秒"
- 延时用 `vTaskDelay`，**超时用 tick 时钟**，两者各司其职
- 不要在 `vTaskDelay` 底层静默加 floor——保持故障原子性，让问题在调用处暴露

## 七、一句总结

> **Tick 频率决定"时间计量"的刻度密度，不决定"任务抢占"的反应速度。抢占是 FreeRTOS API 内部机制 + PendSV 保证的，与 SysTick 周期无关。**
