# FreeRTOS Tick 频率与低功耗的两个关键约束

## 一、`configTICK_RATE_HZ` 直接决定 SysTick 硬件频率

### 现象

修改 `configTICK_RATE_HZ` 后，SysTick 中断频率自动跟随变化，**无需手动调用 `SysTick_Config()`**。如果手动再次配置 SysTick，反而会覆盖 FreeRTOS 的设置，导致 tick 异常。

### 原理

FreeRTOS 内核在启动调度器时，会调用 `vPortSetupTimerInterrupt()`，该函数内部直接写 SysTick 硬件寄存器：

```c
// port.c — 调度器启动时自动执行
portNVIC_SYSTICK_LOAD_REG = (configCPU_CLOCK_HZ / configTICK_RATE_HZ) - 1UL;
```

对于 Cortex-M 系列 MCU（STM32、GD32 等），SysTick 是 FreeRTOS **硬编码的系统时基**。结论：

- **`configTICK_RATE_HZ` 是 SysTick 硬件频率的唯一配置点**
- 修改此宏后，不需要再调用 `SysTick_Config()` 或 `HAL_SYSTICK_Config()`
- 如果在 FreeRTOS 启动后再次调用 `SysTick_Config()`，会覆盖调度器的配置，造成 tick 抖动或时间偏差

### 注意：HAL 时基 vs FreeRTOS 时基

如果使用了 STM32CubeMX 生成的 HAL 库，HAL 的时基（`HAL_GetTick`/`HAL_Delay`）可以与 FreeRTOS 共用 SysTick，也可以分离到独立定时器（如 TIM）。两者互不影响：

- HAL 时基频率 → 由 `HAL_InitTick()` 或 TIM 的 Period 决定
- FreeRTOS tick 频率 → 由 `configTICK_RATE_HZ` 决定
- SysTick 硬件频率 → 最终由 FreeRTOS 设置，覆盖 HAL 的初始化值

降低 `configTICK_RATE_HZ`（如从 1000Hz 降至 100Hz）可以显著减少 SysTick 中断开销，且不影响 `vTaskDelay`/`vTaskDelayUntil` 的毫秒语义——这些 API 内部通过 `pdMS_TO_TICKS()` 自动转换。

### 衍生问题：`os_get_tick_count()` 的语义变化

当 `configTICK_RATE_HZ = 1000` 时，1 tick = 1ms，`xTaskGetTickCount()` 的返回值在数值上恰好等于毫秒数。很多代码会无意识地依赖这个巧合，将 tick 值直接当作毫秒使用。

当 `configTICK_RATE_HZ` 改为 100 后，1 tick = 10ms，tick 值与毫秒值不再相等。所有将 tick 当作毫秒使用的代码（超时判断、时间戳、缓存有效期等）都会产生 10 倍偏差。

**建议**：在 OS 适配层提供一个明确的 `os_get_tick_ms()` 函数，内部自动根据 `configTICK_RATE_HZ` 将 tick 转换为毫秒。上层代码统一使用此 API 获取挂钟时间，原始 tick 值仅用于 FreeRTOS API 调用。

---

## 二、`configEXPECTED_IDLE_TIME_BEFORE_SLEEP` 与 Tickless 触发条件

### 现象

启用 `configUSE_TICKLESS_IDLE = 1` 后，系统并非每次空闲都进入低功耗模式。当某些任务以短周期频繁唤醒时，即使 CPU 使用率很低，MCU 仍然无法进入 Sleep 模式，功耗无明显下降。

### 原理

FreeRTOS 的 Tickless Idle 机制在 `port.c` 的 `vPortSuppressTicksAndSleep()` 中实现。该函数内部有判断：

```c
// FreeRTOS.h 中定义，默认值 = 2
#define configEXPECTED_IDLE_TIME_BEFORE_SLEEP    2
```

```c
// port.c — vPortSuppressTicksAndSleep 内部逻辑
if( xExpectedIdleTime > configEXPECTED_IDLE_TIME_BEFORE_SLEEP )
{
    // 停止 SysTick → 进入低功耗 → 唤醒后补 tick
    // ...
}
else
{
    // 空闲时间太短，不做 tickless，CPU 继续 busy-wait
}
```

**含义**：预期空闲时间必须**严格大于**此阈值（单位：tick），才会触发 tickless 休眠。默认值 2 意味着至少需要 2 个 tick 的空闲窗口。

### 与 `configTICK_RATE_HZ` 的耦合

这个阈值是 **tick 数**，不是毫秒。其实际的毫秒值取决于 `configTICK_RATE_HZ`：

| `configTICK_RATE_HZ` | 每 tick 时长 | 最小空闲（2 ticks） |
|---|---|---|
| 1000 Hz | 1 ms | 2 ms |
| 100 Hz | 10 ms | 20 ms |
| 10 Hz | 100 ms | 200 ms |

**因此，降低 tick 频率虽然减少了中断开销，但会拉高 tickless 的触发门槛。** 当 tick 频率较低时，系统中所有周期任务的 `vTaskDelay` 都必须足够长，才能让空闲窗口超过该阈值。

### 典型场景

假设系统中有以下任务：

- 任务 A：每 10ms 轮询一次（`vTaskDelay(10ms)`）
- 任务 B：每 100ms 上报一次（`vTaskDelay(100ms)`）
- 其他任务均为事件驱动，平时阻塞

**在 1000Hz tick 下**：10ms = 10 ticks，空闲窗口 ≈ 10 ticks > 2 → tickless 正常触发。

**在 100Hz tick 下**：10ms = 1 tick，空闲窗口 ≈ 1 tick < 2 → **tickless 永远不触发**，CPU 始终 busy-wait。

### 解决思路

| 方案 | 适用场景 | 副作用 |
|---|---|---|
| 提高 tick 频率（回到 1000Hz） | 需要高实时性 | 中断开销大 |
| `#define configEXPECTED_IDLE_TIME_BEFORE_SLEEP 1` | 空闲 ≥ 1 tick 即可休眠 | 极短空闲也会进 Sleep，增加唤醒延迟 |
| 短周期任务改为事件驱动 | 轮询改为等待信号量/队列 | 需要改造任务逻辑 |
| 合并多个短周期任务 | 统一调度、拉长周期 | 需要重构应用层 |
