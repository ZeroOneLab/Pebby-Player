# Pebby-Player

Pebby-Player 是一款便携 SD 卡音乐播放器，支持 MP3、WAV 和 FLAC 播放、同步歌词、收藏与自建歌单，也可用作 USB 声卡和读卡器，支持通过 SD 卡升级固件。

设备内置 TXT 阅读、时钟和五款小游戏，另有音效调节、定时停止、亮屏提醒、自动休眠和中英文切换等设置。

![两台 Pebby-Player 实机，分别显示时钟首页和音乐播放界面](docs/视频图片/整机封面.jpg)

**[Pebby-Player GitHub 源码仓库](https://github.com/ZeroOneLab/Pebby-Player)**

固件基于 **FreeRTOS**，源码按应用、服务和驱动分层，方便定位和修改功能。可以从源码里看到界面刷新和音频解码如何分给不同任务、事件怎样通过队列分发，以及文件访问如何用互斥锁协调。

自己复刻或拿到成品后，可以从调整菜单、改按键交互或加一个小游戏入手，把修改后的固件刷入实机，亲手验证改动。

[菜单一览](#菜单一览) · [实机演示](#功能简述) · [固件发布页](https://github.com/ZeroOneLab/Pebby-Player/releases) · [快速开始](#快速开始) · [硬件设计](#硬件设计) · [复刻步骤](#复刻步骤) · [成品购买](#成品购买)

欢迎加入 QQ 交流群 `1063350748`，分享复刻经验，交流使用中遇到的问题。

完整实机演示计划在 B 站发布。

## 菜单一览

<details>
<summary>展开菜单树</summary>

```text
主菜单
├─ 时钟
│  ├─ 时钟显示
│  ├─ 时钟设置
│  ├─ 秒表
│  ├─ 倒计时
│  ├─ 闹钟
│  └─ 操作说明
├─ 音乐
│  ├─ 浏览音乐
│  ├─ 我的收藏
│  ├─ 我的歌单
│  ├─ 返回播放
│  ├─ 结束播放
│  ├─ 播放设置
│  ├─ 累计听歌时间
│  ├─ 音乐说明
│  └─ 按键说明
├─ 游戏
│  ├─ 贪吃蛇
│  ├─ 俄罗斯方块
│  ├─ 推箱子
│  ├─ 2048
│  └─ 打砖块
├─ 电子书
│  ├─ 浏览书籍
│  ├─ 最近阅读
│  ├─ 操作说明
│  └─ 格式说明
├─ SD卡
│  ├─ 文件浏览
│  ├─ 卡状态
│  ├─ 总容量
│  └─ 可用空间
├─ USB功能
│  ├─ 读卡器
│  ├─ 虚拟串口
│  ├─ 声卡
│  ├─ 设备音量
│  ├─ 立体声增强
│  ├─ 均衡器（测试）
│  └─ 操作说明
├─ 显示
│  ├─ 亮度
│  ├─ 暗屏时间
│  ├─ 熄屏时间
│  ├─ 屏幕帧率
│  ├─ 动画帧率
│  ├─ 立即熄屏
│  ├─ 事件亮屏
│  ├─ 长按中键唤醒
│  └─ 屏幕照明
├─ 系统设置
│  ├─ 语言/Language
│  ├─ 熄屏后自动休眠
│  ├─ 菜单循环
│  ├─ 性能显示
│  ├─ 设备信息
│  └─ 恢复出厂设置
└─ 重启
   └─ 确认重启
```

</details>

## 功能简述

### 时钟

开机显示日期、时间和电量。在「时钟」菜单可设置日期和时间、使用秒表和倒计时，或设置到点亮屏的闹钟。秒表用中键开始或暂停，右键清零。

![秒表实机演示，从时钟菜单进入秒表，开始计时后暂停](docs/视频图片/秒表演示.gif)

### 音乐

- **浏览音乐**　从 SD 卡目录播放 MP3、WAV 和 FLAC，退出播放界面后可继续后台播放。播放页支持实时频谱和同名 `.lrc` 歌词。
- **我的收藏与我的歌单**　在播放页双击中键收藏歌曲，也可把不同目录的歌曲加入自建歌单。
- **播放设置**　可设顺序、目录循环、单曲循环或随机播放，也可设置播放范围和定时停止。

本机音乐统一以 **16-bit PCM** 输出。WAV 支持 16-bit PCM，FLAC 支持最高 48 kHz 的 16/24-bit 单声道或双声道音源，24-bit FLAC 解码后转为 16-bit 播放。

![Pebby-Player 实机演示，从菜单浏览 SD 卡歌曲并进入播放界面](docs/视频图片/实机播放.gif)

### 游戏

内置贪吃蛇、俄罗斯方块、推箱子、2048 和打砖块。俄罗斯方块可竖握游玩，游戏支持查看历史成绩。

![实机竖握演示，通过实体按键操作俄罗斯方块](docs/视频图片/俄罗斯方块.gif)

### 电子书

阅读 SD 卡里的 TXT 文件，支持 UTF-8、GBK / GB2312 和带 BOM 的 UTF-16。可从「最近阅读」续读，使用章节目录或按百分比跳转，阅读时也能继续听歌。

![电子书实机演示，继续阅读 TXT、翻页并从章节目录跳转](docs/视频图片/电子书阅读.gif)

### SD卡

可浏览文件、查看卡状态和剩余空间。SD 卡也可用于固件更新，升级由 Bootloader 在开机时完成。 [SD 卡升级步骤](#sd-卡升级)

### USB功能

- **读卡器**　用 USB 数据线连接电脑，在「USB功能 → 读卡器」开启。USB Full Speed 链路速率为 12 Mbit/s，文件拷贝参考速度约 **400 KB/s**，会随 SD 卡和文件情况变化。拷贝完成后安全弹出，设备会重新挂载 SD 卡。
- **声卡**　在「USB功能 → 声卡」开启，再在电脑的声音设置里选择 **Pebby-Player USB Audio**。设备通过 3.5 mm 耳机口输出 48 kHz、16-bit 双声道音频。
- **虚拟串口**　供电脑查看设备日志。

开启读卡器或声卡前先结束本机音乐播放。切换到声卡前，先关闭读卡器。

### 显示、系统设置与重启

「显示」可调亮度及暗屏、熄屏时间。「系统设置」可切换中英文、设置熄屏后自动休眠、查看设备信息或恢复出厂设置。主菜单末尾可重启设备。

## 快速开始

1. 准备一张 FAT32 格式的 SD 卡，将仓库中的 [PEBBY_SYSTEM 文件夹](https://github.com/ZeroOneLab/Pebby-Player/tree/main/docs/SD%E5%8D%A1%E6%A0%B9%E7%9B%AE%E5%BD%95%E6%96%87%E4%BB%B6/PEBBY_SYSTEM)复制到 SD 卡根目录，以加载中文字库。
2. 将歌曲和 TXT 文件放入 SD 卡。配套歌词文件与歌曲放在同一目录。
3. 插卡并开机，从「音乐 → 浏览音乐」选歌，或从「电子书 → 浏览书籍」打开 TXT 文件。

### SD 卡升级

已安装 Bootloader 的设备可将新版 `UPDATE.BIN` 放到 SD 卡根目录，再从主菜单选择「重启 → 确认重启」或重新上电。OLED 会显示升级进度，等待升级完成并进入时钟首页即可。 [固件发布页](https://github.com/ZeroOneLab/Pebby-Player/releases)

![SD 卡升级实机演示，确认重启后显示升级与校验进度，完成后回到时钟首页](docs/视频图片/SD卡升级演示.gif)

需要覆盖同版本时，可按住中键开机进入强制升级。空白板可参照[复刻步骤](#复刻步骤)，先烧录 Bootloader，再用 SD 卡安装 App。

## 硬件设计

选屏、电池固定、外壳装配和首次烧录见文末。 [复刻步骤](#复刻步骤)

### 电路与 PCB

**硬件版本 v1.0** 采用 **STM32F401RET6** 主控和 **ES8388** 音频编解码器，配有 128×64 SSD1315 OLED 和五个实体按键。SD 卡通过 SDIO 接入，音频通过 3.5 mm 耳机口输出。

[嘉立创 EDA 专业版工程（.epro2）](https://github.com/ZeroOneLab/Pebby-Player/blob/main/docs/PCB%E6%96%87%E4%BB%B6/Pebby-Player-HW-v1.0-EDA.epro2) · [BOM 物料清单（Excel）](https://github.com/ZeroOneLab/Pebby-Player/blob/main/docs/PCB%E6%96%87%E4%BB%B6/Pebby-Player-HW-v1.0-BOM.xlsx) · [原理图 PDF](https://github.com/ZeroOneLab/Pebby-Player/blob/main/docs/PCB%E6%96%87%E4%BB%B6/Pebby-Player-HW-v1.0-Schematic.pdf)

| PCB 正面 | PCB 背面 |
| :---: | :---: |
| [<img src="docs/视频图片/PCB正面.png" alt="Pebby-Player PCB 正面渲染图" width="240">](docs/视频图片/PCB正面.png) | [<img src="docs/视频图片/PCB背面.png" alt="Pebby-Player PCB 背面渲染图" width="240">](docs/视频图片/PCB背面.png) |

### 外壳与装配

整机尺寸为 **41.5 × 22.5 × 3.7 mm**（长 × 宽 × 高）。

后壳、屏幕垫片、按键和前壳使用 **SolidWorks 2022** 设计，外壳使用 **M2×10** 螺丝组装。 [外壳模型（SolidWorks / STEP）](https://github.com/ZeroOneLab/Pebby-Player/tree/main/docs/3D%E5%A4%96%E5%A3%B3%E6%A8%A1%E5%9E%8B)

![SolidWorks 外壳分解动画，展示后壳、PCB、屏幕垫片、按键和前壳](docs/视频图片/外壳分解.gif)

### 电池与续航

电池容量为 **260 mAh**。屏幕保持点亮并通过耳机播放音乐时，预计续航超过 **4 小时**。

## 固件构建与首次烧录

使用 **Keil µVision 5 + Arm Compiler 5（AC5）**，安装 STM32F4 器件支持，并用 ST-Link 通过 SWD 烧录。

1. 分别打开 [Bootloader 工程](https://github.com/ZeroOneLab/Pebby-Player/blob/main/bootloader/MDK-ARM/bootloader.uvprojx) 和 [App 工程](https://github.com/ZeroOneLab/Pebby-Player/blob/main/board/MDK-ARM/Project.uvprojx)，执行 **Rebuild**。
2. 在两个工程的 Flash Download 设置中选择 **Erase Sectors**。
3. **先烧录 Bootloader，再烧录 App**，然后重启设备。

如需从源码制作 SD 卡升级包，在根目录运行 [升级包打包脚本](https://github.com/ZeroOneLab/Pebby-Player/blob/main/tools/package_sd_update.ps1)。脚本读取编译生成的 `build/app/output/Project.bin`，输出 `tools/UPDATE.BIN`。分区布局与升级说明见 [Bootloader 文档](https://github.com/ZeroOneLab/Pebby-Player/blob/main/bootloader/README.md)。

## 许可证

项目自有固件代码采用 [MIT 许可证](https://github.com/ZeroOneLab/Pebby-Player/blob/main/LICENSE)。第三方组件和字体遵循各自的许可证。

## 复刻步骤

### 选屏幕与安装垫片

请按 BOM 选择 **0.96 寸 SSD1315 OLED**，原设计用的面板型号为 **`X096-2864KSWPG01-H30`**，立创编号 **`C18723026`**。现有前壳开窗和垫片按这款屏的外形设计。换用 SSD1306 时，即使像素和显示区域相同，也要核对屏的外形长宽和排线，适配相应结构。也欢迎复刻的朋友贡献 SSD1306 版模型。 [屏幕规格](https://item.szlcsc.com/19915600.html)

1. 用少量纳米双面胶把屏幕垫片固定在 PCB 上，垫高屏幕，使它贴合前壳开窗。
2. 合上前壳试装，确认屏幕对齐。如果还有轻微滑动，可以稍微加厚垫片底部的胶层，再试装一次。

![PCB 正面，翻起 OLED 后可见屏幕垫片和排线的位置](docs/视频图片/PCB正面-屏幕与垫片.jpg)

### 选电池与安装

推荐 **301640** 电池，标称尺寸为 **长 40 × 宽 16 × 厚 3 mm**。样机使用 260 mAh 电池。长宽有 1–2 mm 偏差时可以先试装，以四个螺丝孔和合壳后的实际余量为准，厚度、引线和插头也要一起算进去。选购时按 PCB 丝印确认插头极性，并核对电池规格是否允许板上约 **196 mA** 的设定充电电流。 [TP4057 数据手册](https://www.toppwr.com/uploadfile/file/20230304/640302a47b738.pdf)

在 PCB 背面贴一小段纳米双面胶，把电池固定在四个螺丝孔之间。合壳前检查四个螺丝孔都能正常穿入，外壳、螺丝和排针与电池之间有余量，引线也留出走线空间。

![PCB 背面，电池固定在四个螺丝孔之间](docs/视频图片/PCB背面-电池安装.jpg)

### 裸板供电与电源指示灯

也可以做成裸板版，直接通过 USB Type-C 供电。使用一小条绝缘纳米双面胶把屏幕背面固定在 PCB 上，贴合前确认排线和焊点有余量。

焊接验证时可以装上蓝色电源指示灯 U8 和串联电阻 R28。装好后想把常亮灯调暗，可以加大 R28。希望关掉这颗灯时，可省略 U8 或 R28。

### 烧录连接

板上使用 **1.27 mm 间距的单排 6 针烧录接口**。可以用 1.27 mm 转 2.54 mm 的转接线配一根 1.27 mm 的 1×6 排针，按 PCB 丝印接好 SWD 信号，再把排针稳稳抵住焊孔完成烧录。永久焊接排针会占用电池旁的空间，使用 301640 也建议先试装。

如果 App 烧录后 ST-Link 连不上，可先按住板上的复位键，再点击连接或烧录，在软件尝试连接时松开复位键。

### 烧录 Bootloader，再用 SD 卡装 App

1. 下载对应硬件版本的 Release 附件。解压 SWD 烧录包，通过 ST-Link 烧入其中的 `bootloader.hex`。
2. 准备 FAT32 格式的 SD 卡，把 Release 里的 **`UPDATE.BIN`** 和 SD 卡资源包里解压出的 **`PEBBY_SYSTEM` 文件夹**放到卡的根目录。中文字库的完整路径应为 `PEBBY_SYSTEM/FONT/FONT12.BIN`。
3. 插卡并开机，等待 Bootloader 完成写入和校验。设备回到时钟首页后，就可以从菜单进入音乐播放。 [GitHub 固件下载](https://github.com/ZeroOneLab/Pebby-Player/releases)

#### 用 STM32CubeProgrammer 直接烧录 HEX

在 STM32CubeProgrammer 中选择 **ST-LINK** 和 **SWD**，连接后进入 **Erasing & Programming**。选择对应的 HEX 文件，勾选烧录验证，再点击 **Start Programming**。烧录地址由 HEX 文件携带，按对应扇区处理即可。若用 SWD 烧入完整固件，先烧 `bootloader.hex`，再烧 `Project.hex`。 [STM32CubeProgrammer](https://www.st.com/en/development-tools/stm32cubeprog.html)

## 成品购买

Pebby-Player 手工成品 **79 元/台**，带外壳和电池，每台都已刷好固件并完成调试。

目前由我小批量手工刷锡、贴片和焊接。售价包含物料和制作工时，其中人工是主要成本。

需要成品可以在 QQ 交流群 `1063350748` 联系我。数量较多时可以另行沟通，视需求安排批量 SMT 机贴。
