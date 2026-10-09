# BSP 设计规范

> 本文档凝练 BSP 层（`board/bsp/`）的设计思维与新增 BSP 的检查清单。
> 经验来自 WS2812（单总线彩灯 PWM+DMA）驱动的实战打磨，后续新增 BSP 统一按此设计。
> 阅读对象为项目开发者与 AI 编程助手。

---

## 一、定位

> **BSP = 硬件是什么（换板才改的表 + 死的硬件事实）；使用方式 = 怎么用（驱动/应用决定）。**

BSP 负责把「具体芯片/板子的硬件能力」翻译成逻辑通道接口，上层只感知通道号（`BOARD_xxx_IDX`），不感知寄存器、引脚、时钟等细节。

### 参数归属判断

| 场景 | 落点 |
|---|---|
| 换板 / 换物料才变的值 | `board_config.h` 宏 + bsp 通道表表项 |
| 同一板运行期可能动态变的值 | 显式 setter（`bsp_xxx_set_xxx`），init 用表默认值 |
| 纯业务参数（阈值 / 周期 / 目标） | 留上层（驱动 / 应用），不塞 board_config.h |

---

## 二、五条核心原则

### 原则 1：表放「硬件绑定 + 目标频率/占空比分辨率」，分频系数由定时器时钟推导

- 表内存**目标频率**（`freq_hz`）与**占空比分辨率/周期**（`arr`，满量程 = arr+1）；**预分频 `psc` 由定时器时钟自动推导**（`psc = tim_clk/((arr+1)*freq) - 1`，目标不可达返回 `ERR_RANGE`）。
- 定时器时钟经 `RCC_GetClocksFreq()` 取**运行时真实值**；**TIM1/8 在 APB2、TIM2~4 在 APB1，APB 分频≠1 时定时器时钟 = PCLK×2**（bsp 内 helper 区分，参考 `bsp_pwm_tim_clock_hz`）。
- 时钟事实：`board_config.h` 只放晶振 `BOARD_HSE_HZ`；**主频/APB/定时器时钟不在 board_config.h 声明**，各 bsp 按外设所在总线取运行时时钟（APB 外设用 PCLK、定时器用 PCLK×2、AHB 外设用 HCLK/SystemCoreClock），改主频只需改 `system_stm32f10x.c`，BSP 全自动跟随。
- 历史（2026-09 修订）：早期 `bsp_pwm` 硬编码 psc/arr（不存频率）曾立为规范，因"改主频需手动重算每个 BSP"痛点，修订为存频率 + arr、psc 自动推导；FreeRTOS 的 `configCPU_CLOCK_HZ` 同步改为运行时 `SystemCoreClock`。

### 原则 2：死的硬件事实用「穷举 / 推导」内部处理，不塞进表

时钟使能、外设识别、中断号这类「不会变、纯映射」的东西，全部用 static helper 内部消化：

```c
/* bsp_gpio 先例：按端口穷举时钟（F1 所有 GPIO 在 APB2） */
static void bsp_gpio_enable_clock(GPIO_TypeDef *port);

/* bsp_pwm 本次：定时器按总线自动归属，高级定时器自动识别，DMA 中断号推导 */
static void bsp_pwm_tim_clock_enable(TIM_TypeDef *tim);  /* TIM1/8→APB2，TIM2~4→APB1 */
static uint8_t bsp_pwm_is_adv(TIM_TypeDef *tim);         /* TIM1/TIM8 → 自动开 MOE */
/* dma_irqn = DMA1_Channel1_IRQn + pwm_dma_ch_index(ch)  // 中断号推导 */
```

→ 表结构只剩：**硬件绑定（tim/port/pin/极性/remap）+ 分频系数 + 运行时状态**，干净可读。

### 原则 3：满量程 / 语义由底层推导，查询统一「int + 输出参数」

- 满量程由表项推导（如 `get_duty_max` 返回 `arr+1`），上层不再传量程。
- 查询类接口统一 `int bsp_xxx_get_xxx(idx, &out)` 返回 `ERR_*`，数据经指针传出（不返回裸 0 与合法值耦合）。
- 操作类（init / write / toggle）补返回 `ERR_*`。

### 原则 4：BSP 不感知设备，模块间互相独立

- BSP 只提供硬件能力原语，不感知挂在上面的是谁（`bsp_pwm` 不知道 WS2812，只负责按配置输出一段 CCR 值序列；设备协议编码全在驱动层）。
- **bsp 之间不互相引用**：时钟穷举等各自实现，不调用其他 bsp 模块的函数。

### 原则 5：API 极简，只暴露必须的，死代码即删

- 能省的查询不加（`is_busy` → 驱动自管；脉冲值 → 驱动内部推导）。
- 无调用方、反哲学的函数直接删（`pwm_calc_psc_arr`、`set_freq`）。
- 中断入口直接在 bsp 模块内定义（对齐 `bsp_uart.c` 的 `USART1_IRQHandler` 惯例），不动 `stm32f10x_it.c`。

### 原则 6：对外只暴露语义接口，平台细节收敛在实现内

- 接口按**动作 / 状态语义**命名（上电待命、断开、主机在线、设备状态），不带芯片名、库名、寄存器或实现技巧字眼；重连脉冲、中断开关这类手法属于**实现细节**，不进接口。
- **换芯片 / 换协议栈时接口不变，只换实现**；平台无对应能力时按“未支持 / 默认态”**降级**（返回 `ERR_NOT_READY` 或最近似状态），不得为个别平台新增特例接口。
- 查询类沿用原则 3（`int` + 输出参数）；真 / 假谓词用 `ERR_OK` / `ERR_NOT_READY` 表达（类比 `sd_dev_is_available`）。
- 先例：`bsp_usb`（`power_on` / `power_off` / `host_on_bus` / `get_device_state`），设备栈差异全部内藏。

---

## 三、通道配置表设计

### 应包含

| 类别 | 字段示例 |
|---|---|
| 硬件绑定 | `tim` / `tim_ch` / `port` / `pin` / `remap` / `on_level` |
| 分频系数 | `psc` / `arr`（满量程 = arr+1） |
| 扩展能力 | `dma_ch`（NULL = 不支持） |
| 运行时状态 | `duty` / `busy` / `done_cb` / `done_arg` |

### 不应包含（内部推导）

| 反例字段 | 处理 |
|---|---|
| `freq_hz` | 删，改存分频系数 |
| `tim_clk`（主频数字） | 删，由 board 主频 + 系数推导 |
| `rcc_clk` / `gpio_clk` / `apb2` | 删，按端口/定时器穷举 |
| `adv`（高级定时器） | 删，`is_adv(tim)` 推导 |
| `dma_rcc` / `dma_irqn` | 删，固定 DMA1 + 通道序号推导 |

---

## 四、新增 BSP 检查清单

| 决策点 | 判断 | 落点 |
|---|---|---|
| 这个值换板会变吗？ | 是 → 进 `board_config.h` + 表；否 → 驱动/应用 | 例：LED 灯数 |
| 这个值运行期会动态变吗？ | 会 → 显式 setter；不会 → 硬编码表项 | 例：频率 |
| 是"死的硬件事实"吗（时钟/极性/识别）？ | 是 → 穷举/推导内部处理 | 例：MOE、DMA IRQ |
| 底层能自己算出来吗？ | 能 → 不让上层传 | 例：满量程 arr+1 |
| 这个 API 有人用吗？ | 没有 → 删 | 例：set_freq |
| 这个接口换芯片后语义还成立吗？ | 不成立 → 重定语义或设计降级路径；成立 → 定稿 | 例：`bsp_usb_host_on_bus` |

---

## 五、实战对照（WS2812 战例）

| 项 | 旧思路 | 新思路 |
|---|---|---|
| 频率/分频 | 早期硬编码 `psc/arr`（改主频需手动重算） | 存 `freq_hz + arr`，psc 由定时器时钟自动推导 |
| 定时器主频 | `tim_clk=72M`（没地方起作用） | 删，频率由主频 + 系数推导 |
| 时钟使能 / APB 归属 | `rcc_clk/gpio_clk/apb2` 表字段 | 穷举 helper |
| 高级定时器 | `adv` 表字段 | `is_adv(tim)` 推导 |
| DMA 中断号 | `dma_irqn` 表字段 | 基址 + ch_index 推导 |
| 量程 | 上层传 duty_max | `get_duty_max = arr+1` |
| 无用 API | `set_freq` / `pwm_calc_psc_arr` | 删 |

---

## 六、参考实现

- `board/bsp/bsp_gpio.c`：`bsp_gpio_enable_clock` 按端口穷举（先例）
- `board/bsp/bsp_pwm.c`：本次精简后的通道表 + 穷举/推导 helper + `bsp_pwm_dma_start` + `DMA1_Channel2_IRQHandler`
- `board/bsp/bsp_uart.c`：`USART1_IRQHandler` 直接定义在 bsp 模块（中断入口惯例）
- `board/bsp/bsp_usb.c`：语义层接口（`power_on` / `power_off` / `host_on_bus` / `get_device_state`），设备栈细节收敛实现内
