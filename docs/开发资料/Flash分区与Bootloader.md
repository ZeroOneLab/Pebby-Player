# Flash 分区与 Bootloader

当前芯片：STM32F401RET6，内部 Flash **512KiB**、SRAM **96KiB**；Flash 扇区为 16KiB×4 + 64KiB + 128KiB×3。本文容量单位 `KiB = 1024 bytes`。

> 本轮清理只完成静态阅读与文档同步，**未运行构建、布局脚本、主机回归或实板测试**；会话 `pwsh` 启动失败，退出码为 `3221225794`。下文历史体积仅作预算参考，不是当前构建结果。

## 分区表

```text
0x08000000 ~ 0x08007FFF   32KiB  Bootloader   Sector 0-1
0x08008000 ~ 0x0800FFFF   32KiB  KV 参数区     Sector 2-3
0x08010000 ~ 0x0807FFFF  448KiB  App          Sector 4-7
0x0807FFF0 ~ 0x0807FFFF     16B  App trailer（包含在 App 区内）
```

配置职责：

- [board_config.h](<../../board/board_config.h>)描述芯片 Flash 起址、容量和编程/擦除能力；
- [app_config.h](<../../application/app_config.h>)明确 Boot=32KiB、KV=32KiB、`APP_FLASH_APP_SIZE = (448u * 1024u)`。KV 基址直接为芯片基址加 Boot 大小，App 基址为 KV 基址加 KV 大小，不增加额外的 KV 偏移宏；链接容量为 App 分区减 16B trailer；
- [boot_board.h](<../../bootloader/Core/Inc/boot_board.h>)独立硬编码 Boot/KV/App 布局，不包含 App 配置。

**修改分区时必须手工同步 App 配置、Boot 布局及擦除扇区、[App Keil 工程](<../../board/MDK-ARM/Project.uvprojx>)与[Boot Keil 工程](<../../bootloader/MDK-ARM/bootloader.uvprojx>)的链接区域。**
[打包脚本](<../../tools/make_update_bin.ps1>)从 App Keil 工程读取载荷上限（当前 `0x6FFF0` = 458736 字节），而不是从文档推算；没有产品 Boot 开关。调试器直启与基址冷启动是开发配置问题。
当前 KV 必须使用完整且等大小的两个或更多擦除块；本布局为 Sector 2–3，不能将 16KiB 逻辑块原样搬到 64KiB/128KiB 扇区。
布局检查脚本已移除；App/Boot/Keil 三处布局必须人工核对，打包脚本只校验载荷上限和向量表，不能替代分区决策。

## App 工程

- 使用 Keil µVision 5 + **Arm Compiler 5**，当前两个工程登记 V5.06 update 7（build 960）。先分别 Rebuild，再检查错误、警告及 ROM/RAM 占用；当前未构建。
- Keil IROM：`0x08010000, 0x6FFF0`；物理 App 区为 **448KiB**，链接载荷需扣除尾部 16B。
- VTOR：[main.c](<../../application/main.c>)启动时写 `SCB->VTOR = APP_FLASH_APP_BASE`。
- 两个工程的 Flash Download 均选 **Erase Sectors**，不要 Erase Full Chip，避免抹掉另一个固件和 KV。
- **先烧 Bootloader，再烧 App**。Boot 在无 App 时进入等待升级仍可通过 SWD 连接下载 App；两者烧好后复位，才验证从 Flash 基址冷启动。调试器直启 App 不能替代这一步。

## Bootloader 工程

- 32KiB，IROM `0x08000000, 0x8000`，产物位于 `build/bootloader/output/`，不会覆盖 App 产物
- 引用 `board/stm32f4xx_hal/` 下的 HAL/CMSIS/startup/system 源文件
- 自己实现 clock / UART / key / SDIO / OLED / Flash / FatFs diskio
- 不引用 App 的 `board/bsp`、FlashDB、WeGui

## SD 升级

- 文件：SD 根目录 `UPDATE.BIN`（固定 8.3，不开 LFN）
- 版本：文件头 16B 中的 `version`，与 App 尾部 trailer 比较
- 自动：每次上电短暂检查，版本更高才升级
- 强制：上电按住中键 PC13，忽略版本号
- 无回滚：升级失败/掉电后 App 可能无效；无有效 App 时 Boot 等待升级。为兼容直烧 App，向量有效且缺 trailer 时允许启动，不能视为严格断电原子保证。

### UPDATE.BIN 格式

```text
16B header:
  magic   uint32  'PBFW' (0x57464250)
  version uint32  major<<16 | minor<<8 | patch
  size    uint32  app bin size
  crc32   uint32  app bin CRC32
+ app bin
```

生成：

```bat
tools\make_update_bin.cmd C:\path\to\Project.bin
```

也可以直接把 `Project.bin` 拖到 `tools\make_update_bin.cmd` 上。
输入任意 `Project.bin` 路径，输出固定为脚本所在目录：

```text
tools\UPDATE.BIN
```

### 升级流程

1. 读 App 向量表 + 尾部 trailer，得到当前版本；
2. 读 SD 卡检测 PC6；没卡直接跳 App；
3. 打开 `0:/UPDATE.BIN`，读 16B 文件头；
4. App 有效且文件版本 <= 当前版本：跳 App；
5. 需要升级时：初始化 OLED，显示 CUR/NEW；
6. 先完整校验文件 CRC，再擦除 App 区；
7. 分块写入、显示进度、回读 CRC；
8. 最后写 16B trailer；跳新 App。

## Bootloader 入口

- 正常：App 有效、无更新、未按中键 → 不初始化 OLED，直接跳 App
- 自动升级：App 有效、文件版本更高 → OLED 显示升级
- 强制升级：上电按住中键 → 忽略版本，30s 没文件且 App 有效则回 App
- App 无效：OLED 显示 `APP LOST / INSERT SD`，无限等待重试

## 32KiB 预算

以下为**既有历史记录**：使用 Keil AC5（`armcc` + `armlink`，`-Ospace`，标准库）所得体积；工程 `useUlib=1`，但不能由此推断当前体积。本轮未重新构建，余量以实际 map/链接结果为准：

```text
Code 28208 + RO Data 824 + RW init 28 = 29060 bytes
32KiB 剩余约 3.7KiB
```

必须保持：

- FatFs `_FS_READONLY=1`、`_FS_MINIMIZE=3`、`_USE_LFN=0`、`_FS_TINY=1`
- OLED 5×7 字库，无 framebuffer
- 不用 printf、不用 WeGui、不引 App BSP
- Keil AC5 `-Ospace`（工程已加在 Misc Controls）

## 448KiB App 预算

App 工程配置 `--split_sections -Ospace`，以删除未引用函数并优先压缩体积；需关注字库、解码器和新功能增加后的实际链接余量。

以下同样是**历史 armcc 体积记录，非本轮结果**（shell 保留、日志 VERBOSE、标准库；Keil 工程用 microLIB）：

```text
Code 133484 + RO Data 301084 + RW init 1268 = 435836 bytes
448KiB 剩余约 22.9KiB
```

以下 F1/未使用实现已从产品仓移除：

- `dout_*`：当前无引用，F4 PWM BSP 尚未接入；
- 原 F1 SPL `bsp_wdg.c` 已移除；当前使用 F401 HAL 实现，沿用 `wdt_svc.c` 与 `bsp_wdg.h` 接口；
- 原 F1 `bsp_usb.c`、`STM32_USB-FS-Device`、F1 USB port `.c` 已移除；当前 F401 CDC 使用新的 `bsp_usb` 和 `board/USB_DEVICE`，设备生命周期统一由 `usb_device` 管理，MSC 服务与接口仍保留待接入。

USB CDC 默认开启，功能选择、描述符入口和验证边界见主 README 的 USB 章节；MSC 默认关闭，启用前仍需补齐适配并同步 Keil 源文件及资源预算，不能只改宏。WDT 默认启用独立喂狗任务，要求 Option Bytes 使用软件启动模式，当前不注册业务监督任务；Boot 不负责启动或续期 IWDG，复位恢复路径仍需实板验证。PWM 的历史实现存在不代表当前板卡已支持。

## 移植边界

- [boot_board.h](<../../bootloader/Core/Inc/boot_board.h>)：时钟、调试串口、OLED、SDIO、按键、卡检测、SRAM 边界、App 擦除扇区；
- [app_config.h](<../../application/app_config.h>)：App 分区策略、明确的 448KiB App 容量、KV 基址和 App 链接容量；
- [bootloader.h](<../../bootloader/Core/Inc/bootloader.h>)：升级文件名、等待/重试时间、成功/失败提示停留时间；
- 流程和驱动不直接写引脚、SRAM 边界或扇区号。

## 已知限制

- 没有回滚；坏固件只能重新升级/ST-Link。
- 正常启动会增加 SD 检查耗时，取决于卡和重试；历史参考约 100～300ms，本轮未实测。
- `UPDATE.BIN` 必须是根目录固定 8.3 名称，不支持中文/长文件名。
- USB 升级暂未实现。
