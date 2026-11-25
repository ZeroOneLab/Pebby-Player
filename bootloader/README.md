# Pebby Bootloader

32KB Bootloader（Sector 0-1），只负责：

- 校验 App 向量表 + 尾部 16B trailer；
- 正常启动不初始化 OLED，直接跳 App；
- 上电挂载 SD 卡并检查根目录 `UPDATE.BIN`，版本更新才升级；
- 按住中键（PC13）上电强制升级，忽略版本号；
- 升级时在 OLED 上显示版本、当前阶段和写入进度。写入每 1 KiB 等待 5 ms，成功提示停留 1 秒。
- 升级失败可重试；不做回滚。

## 分区

```text
0x08000000 ~ 0x08007FFF  32KB  Bootloader  Sector 0-1
0x08008000 ~ 0x0800FFFF  32KB  KV 参数区    Sector 2-3
0x08010000 ~ 0x0807FFFF  448KB App          Sector 4-7
```

App IROM：`0x08010000 / 0x6FFF0`，最后 16B 为 trailer。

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

将生成的 `tools\UPDATE.BIN` 放到 SD 卡根目录，重新上电即可自动检测。

每次检查升级文件最多等待约 1.5 秒，覆盖挂载、查找和读取文件头。挂载或读取提前失败时立即返回。普通开机失败、超时或拔卡后静默启动有效的 App，由 App 显示 SD 卡状态。无有效 App 时，坏卡会显示 `SD CARD ERROR`，并继续等待可用的升级卡。确认升级文件后，完整校验和 Flash 写入使用原有流程。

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
- 运行 `python tools/check_firmware_layout.py` 可检查手工维护的 App/Boot/Keil 布局。
