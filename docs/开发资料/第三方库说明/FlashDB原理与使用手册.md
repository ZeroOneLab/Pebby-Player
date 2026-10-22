# FlashDB 原理与使用手册（KVDB 参数存储）

> 适用对象：本项目（zero-one-framework）中基于 FlashDB V2.2.0 的参数持久化服务
> 关联代码：`framework/services/settings/nvs_svc_flashdb.c`、`framework/middleware/FlashDB/`、`framework/middleware/FlashDB/port/fal/`、`application/app_config.h`

---

## 1. FlashDB 是什么

FlashDB 是一个**面向 Flash 的嵌入式 KV 数据库**，本框架用它做**参数持久化**（掉电保存配置）。

- 使用方式：像一张"键值表"，`set(key, value)` 存、`get(key)` 取。
- 底层介质：**单一 Flash 设备**（`flash0`；当前板为 STM32F401RET6 内部 Flash 512KB，KV 区 32KB），逻辑扇区（`sec_size`）= 16KB。
- 本框架封装：应用层不直接碰 FlashDB，而是通过 `framework/services/settings` 服务调用。

---

## 2. 为什么 FlashDB 要这样设计：NOR Flash 的物理特性

NOR Flash 有两个硬性特性，决定了 KV 存储必须用"日志式"方案：

| 特性 | 说明 |
|---|---|
| **编程只能 1→0** | 写入（programming）只能把 bit 从 1 写成 0；想把 0 恢复成 1 只能**整扇区擦除**（擦除后全 `0xFF`） |
| **擦除有最小单位** | 不能只擦一个字节/一条记录，至少按扇区（16KB）擦 |

所以"原地修改一个旧值"在物理上做不到（改 0 回 1 必须擦整个扇区，代价太大）。于是 FlashDB 采用 **append-only（只追加）** 方案：

> **只往末尾追加新值，旧值原地标记作废，等空间满了再整体擦除回收。**

---

## 3. 核心机制（五件套）

### 3.1 追加写入（append-only）

每次 `set(key, value)`：

1. 找到当前"使用中"扇区的空位置（`empty_kv`）；
2. 顺序写入：KV 头（含状态位）+ key 名 + value；
3. 状态先置 `PRE_WRITE`（写了一半），写完数据后置 `WRITE`（正式生效）。

> 地址只增不减（同一扇区内）。**其他 key 的数据完全不动**——不是"整个结构体序列化重写"。

### 3.2 状态位标记作废（利用 1→0 特性）

每条 KV 头部有一个 `status_table` 状态位数组：

```
Flash 初始（擦除后）:  1111_1111  (=0xFF)
写 PRE_WRITE（准备写）: 1111_1110   ← 清 1 个 bit
写 WRITE（正式有效）:   1111_1100   ← 再清 1 个 bit（状态"加深"）
标记作废（删除）:      1111_1000   ← 继续清 bit
```

- 状态**只能单向加深**（1→0），天然适配 Flash 特性；
- 更新同 key 时：先追加新记录，再把**旧记录的状态位**从 `WRITE` 加深到"作废"；
- 旧数据**仍然躺在 Flash 里**，只是状态变了，读取时跳过它。

### 3.3 扇区轮转（这是 FlashDB 的"磨损均衡"）

- 当前扇区写满 → 标记 `FULL` → **滚动到下一个空扇区**继续追加；
- 所有扇区轮流使用，**不会死磕同一个扇区**——这就是 FlashDB 的磨损均衡（内置，无需开关）。

### 3.4 GC 垃圾回收

- 扇区写满会积累大量"作废"记录（垃圾）；
- 当**空扇区数量 ≤ 阈值**（`FDB_GC_EMPTY_SEC_THRESHOLD`，默认 1，即始终保留 1 个空扇区）时触发 GC：
  1. 遍历所有记录，只把 `WRITE` 状态的**有效数据复制**到空扇区；
  2. 整扇区擦除（恢复 `0xFF`），重新投入使用。

### 3.5 磨损均衡小结

| 问题 | 答案 |
|---|---|
| 有独立的磨损均衡开关吗？ | **没有**，扇区轮转是内置行为 |
| 磨损均衡效果由什么决定？ | **扇区数量**（`max_size / sec_size`），扇区越多越分散 |
| 会一直擦同一个扇区吗？ | 不会。日常写不擦除，只有首次格式化（全擦）和 GC（擦最旧扇区）才擦，且轮转分散 |

---

## 4. 数据流转模拟（以音量参数为例）

设每条 KV 占 64 字节（头 + key + value，对齐后），操作序列：`volume: 50 → 80 → 30`。

### ① 初始（全新 / 刚擦除）

```
0x0000   FF FF FF FF ...      ← 全 0xFF，无记录
```

### ② `set("volume", 50)`

```
0x0000   [S=W][volume][50]
         ↑ 写头(状态 PRE_WRITE) → 写 key+值 → 状态置 WRITE
```

### ③ `set("volume", 80)` —— 更新

```
0x0000   [S=X][volume][50]    ← 旧值：状态从 WRITE 继续清位 → 作废
0x0040   [S=W][volume][80]    ← 新值：追加到末尾
```

> ⚠ 50 的数据还躺在 Flash 里**没搬走**，只是状态位被改了，读取时跳过。

### ④ `set("volume", 30)`

```
0x0000   [S=X][volume][50]
0x0040   [S=X][volume][80]
0x0080   [S=W][volume][30]    ← 当前有效值
```

### ⑤ 其他 key 完全不受影响

```
0x0000   [S=X][volume][50]
0x0040   [S=X][volume][80]
0x0080   [S=W][volume][30]
0x00C0   [S=W][brightness][75]   ← 另一个参数，全程没被动过
```

### ⑥ `get("volume")`

从地址 0 顺序扫描，只认 `状态==WRITE 且 CRC 正确` 的记录，取**最后一个**匹配的 = `30`。

### ⑦ 扇区写满 → 滚动；全满 → GC 压缩

```
GC 前  扇区0: [X vol=50][X vol=80][X vol=30][W bri=75]   ← 垃圾占大半
      扇区1: (空)
GC 后  扇区0: 整扇区擦除 → 全 0xFF（重新可用）
      扇区1: [W vol=30][W bri=75]                          ← 只搬有效数据
```

### 一句话总结

> FlashDB = **只追加、不搬旧、状态位标记作废、满则轮转、GC 才擦**。

---

## 5. 关键参数与硬性限制

### 5.1 三个核心参数

| 参数 | 含义 | 本项目当前值 | 来源 |
|---|---|---|---|
| `sec_size` | 每个逻辑扇区大小 | **16KB**（F401 内部 Flash 扇区） | FAL 设备 `blk_size`，无需配置 |
| `max_size` | KVDB 总容量（分区大小） | **32KB** | `APP_FLASH0_KV_SIZE` → FAL 分区 |
| 扇区数 | `max_size / sec_size` | **2 个** | 由上面两者决定 |

源码依据（`framework/middleware/FlashDB/src/fdb.c`）：

```c
db->sec_size = fal_flash_device_find(...)->blk_size;   // 未设置时默认 = FAL 块大小
db->max_size = fal_partition_find(path)->len;          // = FAL 分区长度
// 硬性校验：
if (db->max_size / db->sec_size < 2)                   // KVDB 至少 2 个扇区！
    FDB_INFO("db MUST has more than or equal 2 sectors");
```

### 5.2 硬性限制（源码级）

| 限制 | 值 | 超限后果 |
|---|---|---|
| key 名长度 | ≤ 64 字节（`FDB_KV_NAME_MAX`） | 报错拒绝 |
| 单个 KV（含 key+value+头） | ≤ `max_size`（32KB） | 报错拒绝 |
| 单个 KV 超过一个扇区 | 走 big KV（连续扇区模式） | 能用但效率低，**建议单值 < 16KB** |
| 存活数据总量 | ≤ `max_size - sec_size`（留 1 空扇区轮转） | 触发 GC |

### 5.3 首次格式化耗时（本项目实测调优）

FlashDB 初始化时若发现扇区头无效，会对**整个 KVDB 分区**做全量格式化（逐扇区擦除）。耗时 = 扇区数 × 单扇区擦除时间。

| 分区大小 | 扇区数 | 首启格式化耗时（F401 内部 Flash，按 20~40ms/16KB 扇区估算） |
|---|---|---|
| **32KB（当前值）** | **2** | **~几十 ms** ✅ |

> 旧的 W25Q64（8MB / 4KB 扇区 / 256KB KV）参数已过时，仅保留在 git 历史中。

> 注意：格式化只在**首次**（全新片 / 分区布局变化）发生，之后正常重启不会重复全擦；只有 Keil 下载勾选"全片擦除"才会重新触发。

---

## 6. 本项目接入方式（分层解耦）

```
应用层  app_config.h        → 只声明"参数存储"能力，不暴露 FlashDB
        │   APP_STORAGE_PARAM_EN = 1
        │   APP_FLASH0_DEV_EN = 1（单 Flash 语义，芯片由 board 选型）
        │   APP_STORAGE_PARAM_STORE_NAME = "param"
        │   APP_STORAGE_PARAM_PARTITION = "kv"
        ▼
服务层  services/settings/nvs_svc_flashdb.c
        │   nvs_svc_store_open(db_name, partition)
        │   → fdb_kvdb_init(&kvdb, "param", "kv", NULL, NULL)
        ▼
中间件  middleware/FlashDB/port/fal/   （FAL 抽象层）
        │   fal_cfg.h：分区表 "kv" = flash0 @ offset, size（单设备单分区）
        │   fal_flash0.c：单 Flash 适配器 → flash_dev 注册表
        ▼
驱动层  flash_dev 抽象：当前产品使用 flash_internal（bsp_flash）；外部 SFUD 路径已从产品仓移除
```

- **分区表**（`fal_cfg.h`，单 Flash 语义，硬件由 board_config.h 选型）：

```c
{FAL_PART_MAGIC_WORD, "kv", "flash0", 0, APP_FLASH0_KV_SIZE, 0}
```

- **配置入口**：芯片容量、起址和擦除能力在 `board_config.h`；分区预留策略和 `APP_FLASH0_KV_SIZE` / `APP_FLASH0_KV_BASE` 在 `app_config.h`；Boot 独立硬编码布局，修改时须手工同步；`flash0` 设备只覆盖 KV 区，FAL 分区偏移固定为 0，避免误擦 Boot/App。

- **封装层语义**（`framework/services/settings/`）：
  - `nvs_svc`：store = 一个 KVDB 实例 = 一个 FAL 分区；`nvs_svc_store_open` 幂等
    （同名返回已有句柄，引用计数与 close 配对），按名查找用 `nvs_svc_store_find`，
    首个打开的成为默认（`nvs_svc_store_get_default`）
  - 初始化时机：由首个使用方按名 open 触发（FAL 由 FlashDB 在 `fdb_kvdb_init`
    内部初始化，应用层无需显式调用）
  - `nvs_svc`：定长读取（u32 / i32 / float）要求记录长度与请求一致：长度不符按"无记录"
    处理（回退默认值），避免旧格式 / 脏数据被截断使用；字符串读取保证 '\0' 结尾
  - `settings_svc`：管理"参数组"（每组 = 一张静态表 + 绑定的存储），由所属模块
    在初始化时绑定与加载；register 仅校验并绑定 store/table/count，不建立全局组表、不分配内存或自动加载。表是只读描述，group 是运行期上下文；save/reset 支持按项，整组操作逐项执行而不是事务

---

## 7. 常见问题（FAQ）

**Q1：改了一个参数，会把整个参数表重写吗？**
不会。只追加这一条，其他 key 数据原地不动。

**Q2：FlashDB 会一直擦同一个扇区吗？**
不会。扇区轮转，写满才滚到下一个；GC 只擦最旧的扇区。

**Q3：所有参数加起来超过 16KB（一个扇区）怎么办？**
没问题。16KB 只是"扇区"，总容量是 `max_size`（32KB），数据跨扇区存放。真正要管的是：单值别超 16KB、key 名别超 64、存活数据别逼近 32KB。

**Q4：每次上电都全擦一遍，慢？**
不会。全擦只在首次格式化发生；之后重启 FlashDB 能识别扇区头，秒开。

**Q5：为什么更新旧值不直接改，而要"追加 + 标记作废"？**
因为 NOR Flash 编程只能 1→0、擦除只能整扇区。"原地改"在物理上不可行，追加 + 状态位标记是唯一高效方案。

**Q6：高频写会怎样？**
每次 `set` 都追加一条，脏记录会挤占空间、频繁触发 GC（GC 有搬移+擦除开销）。参数这种低频场景不担心；若高频写大值，建议减小写入频率或增大分区。

---

## 8. 参考资料

- 源码：`framework/middleware/FlashDB/src/fdb_kvdb.c`、`fdb.c`、`inc/fdb_kvdb.h`
- 本仓库异常修复记录：`docs/异常修复记录/`（Flash 相关踩坑）
- 本仓库日志：`docs/日志/`（FlashDB 首次格式化 21s 的实测日志 `临时log.txt`）
