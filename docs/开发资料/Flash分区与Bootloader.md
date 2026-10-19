# Flash 分区与 Bootloader

当前芯片：STM32F401RET6，内部 Flash 512KB，扇区 16KB×4 + 64KB + 128KB×3。

## 分区表

```text
0x08000000 ~ 0x08007FFF  32KB  Bootloader   Sector 0-1
0x08008000 ~ 0x0800FFFF  32KB  KV 参数区     Sector 2-3
0x08010000 ~ 0x0807FFFF  448KB  App          Sector 4-7
0x0807FFF0 ~ 0x0807FFFF   16B  App trailer
```

唯一事实来源：`board/partition_map.h`。App 和 Bootloader 都包含该头文件。

## App 工程

- Keil IROM：`0x08010000, 0x6FFF0`
- VTOR：`application/main.c` 启动时写 `SCB->VTOR = FLASH_APP_START`
- 烧录：Flash Download 选 **Erase Sectors**，不要 Erase Full Chip
- 先烧 Bootloader，再烧 App

## Bootloader 工程

- 32KB，IROM `0x08000000, 0x8000`
- 引用 `board/stm32f4xx_hal/` 下的 HAL/CMSIS/startup/system 源文件
- 自己实现 clock / UART / key / SDIO / OLED / Flash / FatFs diskio
- 不引用 App 的 `board/bsp`、FlashDB、WeGui

## SD 升级

- 文件：SD 根目录 `UPDATE.BIN`（固定 8.3，不开 LFN）
- 版本：文件头 16B 中的 `version`，与 App 尾部 trailer 比较
- 自动：每次上电短暂检查，版本更高才升级
- 强制：上电按住中键 PC13，忽略版本号
- 无回滚：升级失败/掉电后 App 可能无效，Boot 保持升级模式重试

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

## 32KB 预算

本地用 Keil AC5（`armcc` + `armlink`，`-Ospace`，标准库）验证；Keil 工程 `useUlib=1`，microLIB 通常还会更小：

```text
Code 28208 + RO Data 824 + RW init 28 = 29060 bytes
32KB 剩余约 3.7KB
```

必须保持：

- FatFs `_FS_READONLY=1`、`_FS_MINIMIZE=3`、`_USE_LFN=0`、`_FS_TINY=1`
- OLED 5×7 字库，无 framebuffer
- 不用 printf、不用 WeGui、不引 App BSP
- Keil AC5 `-Ospace`（工程已加在 Misc Controls）

## 448KB App 预算

App 工程已加 `--split_sections -Ospace`，让链接器删除未引用函数并优先压缩体积；否则原工程链接会超出 448KB。

本地 armcc 验证（shell 保留、日志 VERBOSE、标准库；Keil 工程用 microLIB）：

```text
Code 133484 + RO Data 301084 + RW init 1268 = 435836 bytes
448KB 剩余约 22.9KB
```

以下 F1 遗留/未启用文件已从 App 工程排除：

- `dout_pwm.c`：当前无引用，且 F4 PWM BSP 尚未实现
- `wdt_svc.c`：`APP_WDT_EN=0`
- `bsp_wdg.c`：`APP_WDT_EN=0`

如果以后启用看门狗或 PWM，需要先补 F4 的 `bsp_wdg` / `bsp_pwm` 实现，再把对应文件加回工程。

## 移植边界

- `bootloader/Core/Inc/boot_board.h`：时钟、调试串口、OLED、SDIO、按键、卡检测、SRAM 边界、App 擦除扇区；
- `board/partition_map.h`：Boot/KV/App 的地址和大小；
- `bootloader/Core/Inc/bootloader.h`：升级文件名、等待/重试时间、成功/失败提示停留时间；
- 流程和驱动不直接写引脚、SRAM 边界或扇区号。

## 已知限制

- 没有回滚；坏固件只能重新升级/ST-Link。
- 正常启动会多约 100~300ms 的 SD 检查。
- `UPDATE.BIN` 必须是根目录固定 8.3 名称，不支持中文/长文件名。
- USB 升级暂未实现。
