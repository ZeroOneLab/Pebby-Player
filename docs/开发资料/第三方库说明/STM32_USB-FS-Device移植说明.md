# STM32_USB-FS-Device 库移植说明（USB 复合设备：MSC U 盘 + CDC 虚拟串口）

> 位置：`framework/middleware/STM32_USB-FS-Device/`
> 来源：STMicroelectronics STM32 USB-FS-Device Library V4.1.0（2017-05-26）
> 用途：STM32F103 USB 全速设备栈 + 复合设备（单配置三接口）——
>  MSC 类（Bulk-Only Transport + SCSI），单 LUN：SD 卡 U 盘；
>  CDC 类（ACM 虚拟串口），作为 shell / 日志的 I/O 通道，经 IAD 组为独立功能
> 相关实现：设备服务 `framework/services/usb/usb_svc.c`（上电/枚举/等待）、
>  MSC 策略 `framework/services/usb/msc/usb_msc_svc.c`（热插拔仲裁）、
>  介质适配 `framework/services/usb/msc/usb_msc_if.c`（MAL/几何/LUN 表）、
>  CDC 数据通路 `framework/services/usb/cdc/usb_cdc_if.c`（收发环形缓冲），板级 `board/bsp/bsp_usb.c`

## 一、文件分类（共 35 个）

### 1. 官方原版（未修改，24 个）

| 分组 | 文件 |
|---|---|
| USB 设备核心（协议栈） | `usb_core.c/h`、`usb_regs.c/h`、`usb_int.c/h`、`usb_istr.c/h`、`usb_init.c/h`、`usb_mem.c/h`、`usb_sil.c/h`、`usb_pwr.c/h`、`usb_def.h`、`usb_type.h` |
| 类请求声明 | `usb_prop.h` |
| MSC 类（BOT / SCSI） | `usb_bot.h`、`scsi_data.c`、`memory.c/h` |
| MAL 接口声明 | `mass_mal.h` |

### 2. 官方文件 + 本地适配修改（8 个）

| 文件 | 修改内容 | 理由 |
|---|---|---|
| `usb_lib.h` | 增加 `#include "stm32f10x.h"`、`#include "hw_config.h"` | 补类型链与钩子原型，消除隐式声明 |
| `usb_desc.h` / `usb_desc.c` | 设备描述符改 `0xEF/0x02/0x01`（IAD 复合设备）；配置描述符按 `APP_USB_VCP_EN` 切换：复合（IAD + CDC 通信/数据接口 + MSC 接口，`bNumInterfaces=3`，98 字节）或纯 MSC（原 32 字节） | 单口同时提供 U 盘与虚拟串口；关闭 VCP 可回到纯 MSC |
| `usb_prop.c` | ① `MASS_Reset` 增加 EP3/EP4/EP5 初始化；② `Mass_Storage_SetConfiguration` 增加 CDC 端点清翻转/接收就绪；③ `MASS_Data_Setup` / `MASS_NoData_Setup` 按接口号分派（CDC 接口 → 新增的 `CDC_Data_Setup` / `CDC_NoData_Setup`）；④ `MASS_Get_Interface_Setting` 放开接口号检查；⑤ MSC 类请求的 `wIndex` 改用 `USB_MSC_INTERFACE` 宏 | 复合设备类请求分派与端点管理 |
| `usb_endp.c` | 增加 `EP4_OUT_Callback` → `USB_CDC_Data_Out()`、`EP5_IN_Callback` → `USB_CDC_Data_In()`（`APP_USB_VCP_EN` 条件编译） | CDC 数据端点接线到服务层适配文件 |
| `usb_scsi.h` | 增加 `SCSI_SYNCHRONIZE_CACHE 0x35` | 主机安全弹出前先发同步缓存命令，需可应答 |
| `usb_bot.c` | `SYNCHRONIZE_CACHE` 分支直接回 `SCSI_Valid_Cmd`（PASS） | 介质为同步直写、无缓存可刷，需应答该命令完成弹出握手 |
| `usb_scsi.c` | ① `SCSI_Start_Stop_Unit_Cmd` 解析 CB[4]（LoEj/Start）→ 调 `USB_MSC_OnEject`；② `SCSI_Address_Management` 入口增加 `MAL_GetStatus` 检查 | 实现真实弹出握手；弹出后读写信道统一报“无介质”，防脏数据 |

### 3. 本地新建的移植文件（3 个）

| 文件 | 内容 |
|---|---|
| `hw_config.h` | 移植契约头：`BULK_MAX_PACKET_SIZE` + 全部"库调外部"的钩子/回调原型（含 CDC 的 `USB_CDC_Data_Out/In`，实现归属见下文）；引用 `app_config.h` 使产品功能宏（`APP_USB_VCP_EN`）对库可见 |
| `platform_config.h` | F103 芯片唯一 ID 地址（`ID1/ID2/ID3`），序列号生成用 |
| `usb_conf.h` | 端点/PMA 分配（EP0~EP5 六端点；EP1/EP2 = MSC，EP3/EP4/EP5 = CDC）+ 接口号宏（`USB_CDC_COMM_INTERFACE`/`USB_CDC_DATA_INTERFACE`/`USB_MSC_INTERFACE`/`USB_INTERFACE_NUM`）+ 中断掩码 `IMR_MSK` + 端点回调裁剪 |

> 注：官方 MSC 示例中的 `mass_mal.c`（MAL 实现模板）未收录，`MAL_*` 由 `framework/services/usb/msc/usb_msc_if.c` 实现
> （策略服务 `usb_svc.c` 不引用介质驱动与产品宏，只按 LUN 表做“让出板端卷 → 接管介质”仲裁）。
>
> 单 LUN（当前仅 SD 卡，`MAX_LUN=1`）：添加介质时须同步——
> ① `usb_msc_if.c` 加介质适配块 + LUN 表项（下标用 `USB_LUN_xxx` 显式指定）+ `USB_LUN_MAX`；
> ② `mass_mal.h` 的 `MAX_LUN`；
> ③ LUN 数量超过 2 时，同步 `usb_scsi.c` / `memory.c` 内几何数组 `extern` 宽度（原版为 `[2]`）。

## 二、移植契约（库调用、工程实现）

| 符号 | 实现位置 | 说明 |
|---|---|---|
| `MAL_Init` / `MAL_GetStatus` / `MAL_Read` / `MAL_Write` | `usb_msc_if.c` | 介质访问层：按 LUN 表分发到介质块读写（当前 LUN0=SD 卡） |
| `Mass_Memory_Size` / `Mass_Block_Size` / `Mass_Block_Count` | `usb_msc_if.c` | 介质几何信息；宽度 `[MAX_LUN + 1]`（库内 `extern` 为原版 `[2]`） |
| `USB_MSC_OnEject` | `usb_msc_if.c` | 主机弹出通知（SCSI 中断上下文置标志，原型在 `hw_config.h`；由 `usb_msc_svc` 轮询查询） |
| `USB_CDC_Data_Out` / `USB_CDC_Data_In` | `usb_cdc_if.c` | CDC 数据端点事件（EP4 接收 / EP5 发送完成，USB 中断上下文，原型在 `hw_config.h`） |
| `USB_Cable_Config` / `Get_SerialNum` / `Led_RW_ON/OFF` / `USB_NotConfigured_LED` / `Enter_LowPowerMode` / `Leave_LowPowerMode` | `bsp_usb.c` | 板级钩子（本板无对应功能，空实现） |

## 三、功能裁剪（组合配置）

`APP_USB_MSC_EN`（= SD / FLASH 聚合）与 `APP_USB_VCP_EN` 可自由组合，四种配置均可独立编译：

| 配置 | 设备形态 | 配置描述符 | 备注 |
|---|---|---|---|
| MSC=1 + VCP=1 | CDC + MSC 复合（IAD） | 98 字节 | 设备类 0xEF/0x02/0x01 |
| MSC=1 + VCP=0 | 纯 MSC | 32 字节 | 回归纯 U 盘 |
| MSC=0 + VCP=1 | 纯 CDC | 75 字节 | MSC 接口不外露 |
| 全关 | 无 USB 功能（`APP_USB_EN=0`） | 9 字节 | app_main 不初始化 USB |

- 库层：接口号、端点初始化、类请求、端点回调均按功能宏裁剪；
- 服务层：`usb/msc/`、`usb/cdc/` 目录内文件整体由各自功能宏包裹（=0 时编译为空单元，
  可随宏关闭直接从工程移除文件，无外部残留引用）；
- 使用方（elog / shell / 命令 / UI / app_main）按功能宏包裹引用。

## 四、CDC（虚拟串口）数据通路

- 端点：EP4 OUT（主机→设备，64B 批量）、EP5 IN（设备→主机，64B 批量）、EP3 IN（通知，仅占描述符，不主动发送）。
- 接口：CDC 通信接口 0 + 数据接口 1（IAD 组），MSC 为接口 2；接口号宏在 `usb_conf.h`。
- 类请求：`GET/SET_LINE_CODING`（7 字节线路编码，仅记录，USB 链路无波特率语义）、
  `SET_CONTROL_LINE_STATE` / `SEND_BREAK`（应答成功，无动作），处理入口在 `usb_prop.c`。
- 数据面（`usb_cdc_if.c`）：
  - 接收：USB 中断写入环形缓冲（256B），单读者任务消费；缓冲满丢弃整包。
  - 发送：多任务写入环形缓冲（1KB，互斥锁串行化）；首包在关中断临界区触发，
    后续包由 EP5 发送完成中断续发；主机未配置或空间不足时按“能放多少放多少”丢弃。
  - USB 中断优先级高于内核可屏蔽阈值（`bsp_usb.c` 注释约定），中断内不调用 RTOS API：
    互斥仅存在于任务侧，中断侧只做环形缓冲读写与 PMA 搬运。
- 使用方：shell 单实例双源合流（`shell_svc.c`：read 轮询 UART 队列 + CDC 缓冲，write 双路输出），
  日志双路输出（`elog_port.c`：调试串口恒发 + CDC 就绪时同发）。

## 五、升级 / 重新导入指南

重新导入 ST 官方 V4.1.0 包时，**不要直接用官方文件覆盖**，需重新应用第 2 节表格中的 8 处本地适配，并保留 `hw_config.h`、`platform_config.h`、`usb_conf.h` 三个本地移植文件。

## 六、行为说明

- 传输策略：SD 卷同步直写、无缓存。
- 失败上报：当前为原版行为（介质失败不改变命令尾 CSW 状态）；BOT 特性限制为“不可中途中止数据阶段”。
- 弹出语义：主机弹出（SCSI START STOP UNIT, LoEj=1）后对主机保持"无介质"应答，直至总线断开（同真实 U 盘）。
- 数据搬运发生在 USB 中断上下文（ST MSC 架构），SDIO 侧由 `os_svc_in_isr()` 判定并跳过任务级调度锁。
- USB 设备常驻上电：`usb_msc_svc_start/stop` 仅控制 MSC 介质接管，不影响 USB 连接与 CDC；
  U 盘模式关闭时主机侧表现为“无介质读卡器”（INQUIRY RMB=1，走可移动介质热插拔路径）。
