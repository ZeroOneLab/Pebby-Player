# Pebby-Player 资料索引

[返回项目首页](../README.md)　·　[GitHub 仓库](https://github.com/ZeroOneLab/Pebby-Player)　·　[Gitee 国内仓库](https://gitee.com/ZeroOneLab/Pebby-Player)　·　[固件发布页](https://github.com/ZeroOneLab/Pebby-Player/releases)　·　[立创开源工程](https://oshwhub.com/wang_2869902214/project_gnmvcrwa)

| 现在想做什么 | 从这里开始 |
| --- | --- |
| 刚收到成品，想听第一首歌 | [准备卡](使用指南/装卡与升级.md) → [下载字库 ZIP](使用指南/Pebby-Player-SD.zip) → [按键速查](使用指南/使用手册.md) |
| 老设备要更新 | [备份和升级](使用指南/装卡与升级.md#升级固件) → [找不到升级画面](使用指南/装卡与升级.md#重启后版本没变) |
| 找菜单、解决使用问题 | [完整菜单树](使用指南/菜单树.md) · [常见问题](使用指南/常见问题.md) · [TXT 编码样例](使用指南/电子书测试文件/) |
| 准备制板或重打外壳 | [认主板、选外壳、取文件](版本与选型.md) → [复刻与验收](复刻指南.md) |
| 想看两版的差别 | [主板电路与布局](PCB文件/PCB版本对比.html) · [外壳结构与打印](3D外壳模型/外壳版本记录.html) · [实测条件](硬件实测/目录说明.md) |
| 修改程序 | [编译、打包和烧录](开发记录/构建与烧录.md) · [Bootloader](../bootloader/README.md) |

## v2.0 下载

V1.0、V2.0 主板共用 App 2.0.0。已装引导的播放器只需下载 `UPDATE.BIN`。空板先看[首次烧录](复刻指南.md#3-第一次写入程序)。

| 用途 | 下载 | 内容 |
| --- | --- | --- |
| 升级播放器 | [UPDATE.BIN](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/UPDATE.BIN) | SD 卡升级文件 |
| 首次烧录 | [固件包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-v2.0.0-Firmware.zip) | Bootloader 1.1 和 App 2.0.0 的 HEX |
| 首次装卡 | [字库包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-SD.zip) | 中文字库和许可，另有[仓库副本](使用指南/Pebby-Player-SD.zip) |
| 制板与打印 | [硬件包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-Hardware.zip) | 两版主板资料、三套外壳打印件 |
| 修改结构 | [CAD 包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-CAD.zip) | SolidWorks 总成与零件、两版 PCB STEP |
| 台架复测 | [测试音包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-Test-Audio.zip) | 23 个 WAV 文件 |
| 核对文件 | [SHA256.txt](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/SHA256.txt) | 以上六个附件的 SHA-256 |

**下载整个工程**　GitHub 主页点 Code → Download ZIP。访问不便时，打开 [Gitee](https://gitee.com/ZeroOneLab/Pebby-Player)，选择「克隆/下载 → 下载 ZIP」，按提示验证。解压后打开最外层的 README，再找 docs。镜像和发行附件可能不同，先核对版本。工程源码压缩包不能作为 SD 卡升级包。

## 硬件与测量

[PCB 工程](PCB文件/)按主板版本提供原理图、BOM、Gerber 和嘉立创源文件。[外壳](3D外壳模型/)的「打印」目录提供 STEP。V1.1 外壳配 V1.0 主板，V2.0 外壳配 V2.0 主板。编辑结构请另取 [CAD 包](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-CAD.zip)。

- [交互实测报告](硬件实测/硬件实测对比.html) 可选择频点、对照两张波形、查看电流与输出。网页引用相对路径，本地查看请保留目录结构。
- [数据记录](硬件实测/实测记录.json) 可导入[可填写的复测表](硬件对比测试.html)。请先导出自己的数据。[测试音包](#v20-下载)仅供台架复测。日常装卡使用[装卡模板](SD卡根目录文件/)。
- 查芯片引脚和电气特性时使用 [STM32F401](数据手册/C116978_单片机%28MCU-MPU-SOC%29_STM32F401RET6_规格书_WJ109844.PDF) 和 [ES8388](数据手册/C365736_ADC-DAC-专用型_ES8388_规格书_WJ233377.PDF) 的资料。芯片指标与整机实测分别引用。

## 开发记录

这些记录保留当时的固件、样机和试验条件。看当前样机数据请用上方的实测报告。

[运行功耗优化](开发记录/新版硬件功耗优化.md) · [低频杂音](开发记录/ES8388低频杂音排查.md) · [冷启动瞬态](开发记录/ES8388冷启动爆音排查.md) · [音量与切换 POP](开发记录/音频POP排查.md)

## 网页资料

[嘉立创工程图文](立创开源硬件平台工程/立创开源工程图文.html)与[项目首页](../README.md)共用实拍和配图。查看交互报告或图文排版时，下载并解压完整工程，保留目录结构，用浏览器打开对应 HTML。
