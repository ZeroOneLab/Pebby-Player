# Pebby Bootloader

32KB Bootloader（Sector 0-1），只负责：

- 校验 App 向量表 + 尾部 16B trailer；
- 正常启动不初始化 OLED，直接跳 App；
- 上电只读挂载 FAT32 或 exFAT 卡，检查根目录的 `UPDATE.BIN`，正常启动只安装更高版本；
- 按住中键（PC13）上电强制升级，忽略版本号；
- 升级时在 OLED 上显示版本、当前阶段和写入进度。写入每 1 KiB 等待 5 ms，成功提示停留 1 秒。
- 升级失败可重试；不做回滚。

## 分区

```text
0x08000000 ~ 0x08007FFF  32KB  Bootloader  Sector 0-1
0x08008000 ~ 0x0800FFFF  32KB  KV 参数区    Sector 2-3
0x08010000 ~ 0x0807FFFF  448KB App          Sector 4-7
```

App 从 `0x08010000` 开始，最多可用 `0x6FFF0` 字节。分区最后 16 字节预留给升级元数据（trailer）。

## 版本识别和旧设备迁移

按正式发行版本划分，App v1.5.0 起支持日常读写 exFAT，Bootloader v1.1 起支持从 exFAT 卡升级。早于各自版本的程序只支持 FAT32。只更新 App 不会改变开机时能识别的文件系统。

首次更换 Bootloader 请取出卡，用 ST-Link 通过 SWD 按扇区擦除，先烧 `bootloader.hex`，再烧配套的 `Project.hex`。之后 FAT32 和 exFAT 卡可以使用同一份 App 升级包。建议使用 MBR 单分区，扇区大小为 512 字节。

| 设备上的 App | 启动时的版本判断 |
| --- | --- |
| 通过 SD 卡安装 | 优先校验尾部元数据和 App CRC32。校验失败进入恢复流程，不回退到直烧标记。 |
| 新版 ST-Link 直烧 | 无尾部元数据时读取 App 内的 `PBV1` 标记。只有升级包版本更高时才自动安装。 |
| 旧版直烧，版本未知 | 向量表有效时正常启动，跳过自动升级。确认卡中固件后按住中键开机可强制安装。 |
| 无有效 App | 等待可用的升级包，忽略版本限制。 |

App 版本由 [app_config.h](../application/app_config.h) 中的 `APP_FIRMWARE_VERSION` 定义，格式为三段十进制数，每段 0 至 255。Bootloader 版本由 [bootloader.h](Core/Inc/bootloader.h) 中的 `BOOT_FIRMWARE_VERSION` 独立定义，升级时会写入串口日志。自动升级只比较 App 版本。App、Bootloader 和打包脚本共用 [app_image.h](../board/app_image.h) 中的标记定义。

AC5 把标记放在 STM32F401xE 向量表后的 `0x08010194`，含 4 字节 `PBV1` 和 12 字节以零填充的版本字符串。AXF、HEX 和 BIN 都包含这个标记。直烧标记只提供版本信息，不包含整包 CRC。移植芯片或更换启动文件后，需在 `Project.map` 中核对 `__Vectors_End` 和 `g_app_image_version` 地址。

### Keil 5 工程与发行核对

- 两个工程都指定 Arm Compiler 5.06 update 7（build 960）。Keil 重新保存工程后，核对两个 `.uvprojx` 的 `pCCUsed` 和 `uAC6=0`。如果字段丢失，在 `Options for Target → Target → ARM Compiler` 中重新选择 AC5。全量编译后核对两份日志中的 `Using Compiler`。
- [app_main.c](../application/app_main.c) 用 AC5 的 `__attribute__((used, at(...)))` 固定标记位置。两个工程共用的头文件会拒绝非 AC5 编译器。检查 `Project.map` 中的 `g_app_image_version`，应位于 `0x08010194`，大小为 16 字节。
- 直烧版本识别无需新增 Keil 的 Before Build 或 After Build 命令。工程原有的 `fromelf.exe` 负责导出 BIN。生成 SD 卡升级包时再单独运行打包脚本。
- 提交源码时应包含 [app_image.h](../board/app_image.h) 和 [Bootloader 工程文件](MDK-ARM/bootloader.uvprojx)。后者在 FatFS 组中加入了 `ffunicode.c`，用于 exFAT 文件名处理。两个工程各用自己的 `ffconf.h`。检查 `.uvoptx` 的差异，排除仅涉及窗口焦点和文件编号的自动改动，保留有意修改的调试与下载设置。
- 发行说明应分别标明 App 和 Bootloader 版本。用 ST-Link 直烧后首次开机就会检查卡上的升级包。同版和低版本应跳过，更高版本应自动安装。测试强制覆盖时请单独按住中键开机。

## 目录

```text
bootloader/
├─ MDK-ARM/
│  └─ bootloader.uvprojx   # 首次打开 Keil 会自动生成 .uvoptx
├─ Core/
│  ├─ Inc/
│  │  ├─ bootloader.h
│  │  ├─ fw_meta.h
│  │  ├─ boot_clock.h
│  │  ├─ boot_uart.h
│  │  ├─ boot_key.h
│  │  ├─ boot_sdio.h
│  │  ├─ boot_oled.h
│  │  ├─ boot_flash.h
│  │  ├─ boot_fw.h
│  │  └─ stm32f4xx_hal_conf.h
│  └─ Src/
│     ├─ main.c
│     ├─ boot_clock.c
│     ├─ boot_uart.c
│     ├─ boot_key.c
│     ├─ boot_sdio.c
│     ├─ boot_diskio.c
│     ├─ boot_oled.c
│     ├─ boot_flash.c
│     └─ boot_fw.c
├─ FatFs/
│  ├─ ff.c
│  ├─ ff.h
│  ├─ diskio.h
│  └─ ffconf.h
└─ README.md
```

HAL/CMSIS/startup/system 引用 `board/stm32f4xx_hal/` 下的同一份源文件，不复制。
Boot 与 App 共用 `framework/middleware/FATFS/source/ffunicode.c`，各自使用工程包含路径中的 `ff.h` 和 `ffconf.h`。Boot 使用静态长文件名缓冲区，不依赖 RTOS 堆。
Boot 不引用 `board/bsp` 或 App 服务层。

## 构建

1. 打开 `bootloader/MDK-ARM/bootloader.uvprojx`（Keil 会生成 `.uvoptx`）；
2. Target 的 IROM 应为 `0x08000000, 0x8000`；
3. Debug 选 **ST-Link Debugger**（工程已配置 ST-Link，不要选 ULINK）；
4. Flash Download 选 **Erase Sectors**，不要 Erase Full Chip；
5. 编译，产物为 `build/bootloader/output/bootloader.hex` 和 `bootloader.bin`，链接映射在 `build/bootloader/listing/`，确认固件不超过 32KB；
6. 先烧 Bootloader，再烧 App（App 在 `0x08010000`）。

## 生成 UPDATE.BIN

构建 App 后，从仓库根目录运行 [打包脚本](../tools/package_sd_update.ps1)，自动读取 `build/app/output/Project.bin`。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\package_sd_update.ps1
```

默认打包要求 App 在约定位置包含完整的 `PBV1` 标记，版本与 `APP_FIRMWARE_VERSION` 一致。缺失、位置错误或版本不符都会停止打包，原有 `UPDATE.BIN` 保持不变。请先确认编译和打包成功，再使用新文件。

仅为 **v1.5.0 之前且没有标记的旧 App** 补打升级包时，显式指定原始 BIN 和它的真实版本。示例将结果另存到独立目录。

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\tools\package_sd_update.ps1 -InputPath .\legacy\Project.bin -LegacyVersion 1.4.1 -OutputPath .\build\legacy\UPDATE.BIN
```

旧版模式会拒绝带有 `PBV1` 的镜像和 v1.5.0 及以上的版本号。旧镜像本身没有标记，打包时请根据原始构建记录确认版本。

将生成的 `tools\UPDATE.BIN` 放到 SD 卡根目录，重新上电即可自动检测。按住中键开机会忽略版本限制，包括允许降级。

每次检查升级文件最多等待约 1.5 秒，覆盖挂载、查找和读取文件头。挂载或读取提前失败时立即返回。普通开机失败、超时或拔卡后静默启动有效的 App，由 App 显示 SD 卡状态。无有效 App 时，坏卡会显示 `SD CARD ERROR`，并继续等待可用的升级卡。升级时先核对文件头、校验完整 CRC32，并在同一文件上定位到正文起点。全部成功后才擦除 App。写入期间请保持供电，勿拔卡。

文件格式：

```text
16B header:
  magic   uint32  'PBFW' (0x57464250)
  version uint32  major<<16 | minor<<8 | patch
  size    uint32  app bin size
  crc32   uint32  app bin CRC32
+ app bin
```

## OLED 显示

仅在以下情况初始化 OLED：

- 自动发现新版本；
- 按住中键强制升级；
- App 无效。

正常启动不刷屏。显示内容全大写英文/数字：

```text
APP LOST / INSERT SD
FORCE UPDATE / INSERT SD
CUR 0.0.5 / NEW 0.0.6
UPGRADING 42%
UPDATE DONE / SUCCESS
UPDATE FAILED / ...
```

## 移植入口

- `Core/Inc/boot_board.h`：时钟、调试串口、OLED、SDIO、按键、卡检测、SRAM 边界、App 擦除扇区；
- `Core/Inc/boot_board.h` 中的 `BOOT_*` 布局宏为独立硬编码；分区变化须手工同步 App 配置、Boot 擦除扇区及两个工程链接区域；
- `Core/Inc/bootloader.h`：升级文件名、等待/重试/提示停留时间等流程参数；
- 其余 `boot_*.c` 只消费上述配置，不直接写引脚或扇区号。

## 注意

- 正常启动会短暂检查 SD（约 100~300ms），没卡只读 PC6。
- 中键强制升级 30s 内没有 `UPDATE.BIN`，若 App 有效则回 App。
- App 无效时无限等待 SD 升级。
- 没有回滚；升级失败会重试，Bootloader 本身不会被 App 擦除。
- USB 升级暂不实现。
- 没有产品 Boot 开关；独立 App 测试属于开发配置。
- 构建后核对两个工程的 map 文件。Boot 不能超过 32 KiB，App 不能覆盖末尾的 16 字节元数据。
