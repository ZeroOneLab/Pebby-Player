# Pebby-Player

<img align="right" width="44%" alt="两台白色 Pebby-Player，一台显示时钟，另一台显示歌词和频谱" src="docs/项目展示/整机图片/时钟与播放封面.jpg">

**迷你多功能音乐播放器**

体积小巧，可单手握持，通过五颗实体按键进行操作。
插入 microSD 卡，接上 3.5 mm 有线耳机，即可离线播放 [MP3、FLAC 和 WAV](#音频格式与耳机适配)。
歌词与频谱同屏，支持收藏和自建歌单。听歌时可读小说、看时钟或玩五款小游戏。
电脑和支持 OTG 的手机均可[读写卡内文件](#连接电脑与手机)。播放器也可用作电脑的 USB 声卡。<br clear="right">

[实机视频](https://www.bilibili.com/video/BV1cukozQEAB/)　·　[功能介绍](#功能介绍)　·　[快速上手](#快速上手)　·　[硬件实测](#硬件设计与性能)　·　[复刻指南](#复刻指南)　·　[成品购买](#购买与交流)　·　[资料下载](#资料下载)

## 功能介绍

### 音乐播放

<table width="100%">
<tr>
<td width="33%" rowspan="3" align="center" valign="middle"><img width="248" style="max-width:100%;height:auto" alt="音乐播放实拍，从选歌、快进、收藏和切歌，到查看曲目信息、浏览播放设置、创建歌单并返回时钟" src="docs/项目展示/功能演示/音乐操作实拍.gif"></td>
<td valign="middle"><p><strong>歌词与频谱</strong><br>歌词和 16 段频谱同屏</p></td>
<td valign="middle"><p><strong>后台播放</strong><br>边听歌边阅读或玩游戏</p></td>
</tr>
<tr>
<td valign="middle"><p><strong>双击收藏</strong><br>双击中键收藏或取消</p></td>
<td valign="middle"><p><strong>跨目录歌单</strong><br>最多 8 张，每张 128 首</p></td>
</tr>
<tr>
<td valign="middle"><p><strong>三段 EQ</strong><br>4 种预设，可自定义</p></td>
<td valign="middle"><p><strong>定时停播</strong><br>最长 90 分钟，可播完本曲</p></td>
</tr>
</table>

- **播放方式**　文件夹、全卡、收藏、歌单支持顺序、循环、单曲循环和随机。随机时可回听 3 首。
- **播放显示**　可单独显示歌词、频谱或曲目信息，调整歌词偏移和滚动速度。
- **音效设置**　自定义 EQ 可 A/B 试听。支持立体声增强、单声道和左右声道互换。

[按键速查](docs/使用指南/使用手册.md)　·　[完整菜单](docs/使用指南/使用手册.md#完整菜单)

### 电子书

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain" alt="电子书实拍，打开 TXT、翻页、查看书籍信息、按章节跳转和切换阅读设置" src="docs/项目展示/功能演示/电子书翻页与选章实拍.gif"></td>
<td valign="middle">
<p><strong>章节识别</strong>　识别 TXT 中常见的中英文标题，自动生成目录。</p>
<p><strong>阅读跳转</strong>　从目录选章，或按阅读百分比定位。</p>
<p><strong>最近阅读</strong>　自动保存进度，可从最近 32 本书中选书续读。</p>
<p><strong>后台听歌</strong>　翻页、选章时音乐继续播放。</p>
<p><small>自动识别 UTF-8、GBK / GB2312 和带 BOM 的 UTF-16 LE / BE。</small></p>
</td>
</tr>
</table>

### 游戏

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain" alt="游戏实拍，转动播放器操作俄罗斯方块，暂停游戏并查看历史榜单和操作说明" src="docs/项目展示/功能演示/游戏与横握操作实拍.gif"></td>
<td valign="middle">
<p><strong>五款游戏</strong>　俄罗斯方块、贪吃蛇、推箱子、2048、打砖块。</p>
<p><strong>竖屏操作</strong>　俄罗斯方块支持两种握法，屏幕可在左侧或右侧。</p>
<p><strong>历史榜单</strong>　五款游戏各有独立榜单和操作说明，支持暂停和继续游戏。</p>
<p><small>推箱子可选关，双击中键可撤销一步。打砖块也能选关，2048 达标后可继续玩。</small></p>
</td>
</tr>
</table>

### 时钟

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain" alt="时钟实拍，设置亮屏闹钟、运行倒计时和秒表、切换时钟显示样式" src="docs/项目展示/功能演示/闹钟倒计时与秒表实拍.gif"></td>
<td valign="middle">
<p><strong>桌面时钟</strong>　显示日期、电量和播放状态</p>
<p><strong>亮屏闹钟</strong>　每日定时亮屏，不响铃</p>
<p><strong>倒计时</strong>　1–99 分钟，仅亮屏提醒</p>
<p><strong>秒表</strong>　显示到 0.01 秒，可暂停、清零</p>
<p><small>倒计时和秒表支持后台及熄屏计时。</small></p>
</td>
</tr>
</table>

### SD 卡

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain" alt="SD 卡实拍，浏览文件夹和文件，查看挂载状态、总容量和可用空间" src="docs/项目展示/功能演示/SD卡浏览与容量实拍.gif"></td>
<td valign="middle">
<p><strong>卡片状态</strong>　连接状态、容量和余量</p>
<p><strong>文件浏览</strong>　仅查看目录和文件</p>
<p><strong>固件升级</strong>　升级包放入根目录后<a href="#sd-卡固件升级">重启</a></p>
<p><small>不插卡也能使用时钟、游戏和 USB 声卡。</small></p>
</td>
</tr>
</table>

### 连接电脑与手机

电脑和手机传文件都选「连接电脑 → 读卡器」。启用读卡器或声卡会停止本机播放，切换前先关闭当前模式。

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain;background:#f5f7f9" alt="USB 读卡器演示，复制歌曲到卡内并安全弹出" src="docs/项目展示/功能演示/读卡器拷歌与弹出.gif"></td>
<td valign="middle">
<p><strong>USB 读卡器 · 免拔卡传歌</strong></p>
<p>用 USB 数据线连接电脑或已开启 OTG 的手机，即可读写卡内的歌曲、歌词、电子书和升级包。</p>
<p><small>传输完成后，安全弹出磁盘或卸载 USB 存储，等待播放器重新识卡。</small></p>
</td>
</tr>
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain;background:#f5f7f9" alt="USB 声卡演示，选择 Pebby-Player USB Audio 并调节电脑音量" src="docs/项目展示/功能演示/电脑选择USB声卡.gif"></td>
<td valign="middle">
<p><strong>USB 声卡 · 用播放器听电脑的声音</strong></p>
<p>把耳机接在播放器上，电脑的音频输出选择 <code>Pebby-Player USB Audio</code>。音量和 EQ 沿用本机设置。</p>
<p>勾选「连接时自动开启」，下次接入电脑时自动切换。</p>
<p><small>本机正在播放、暂停或使用读卡器时，声卡不会自动开启。</small></p>
</td>
</tr>
</table>

### 设置

<table width="100%">
<tr>
<td width="28%" align="center" valign="middle"><img width="192" style="max-width:100%;height:auto;aspect-ratio:1;object-fit:contain" alt="设置实拍，浏览显示与休眠、音量与音效、设备信息和调试选项" src="docs/项目展示/功能演示/系统设置与设备信息实拍.gif"></td>
<td valign="middle">
<p><strong>熄屏听歌</strong>　在播放面板手动熄屏，音乐继续播放。</p>
<p><strong>按键防误触</strong>　手动熄屏可锁键，长按中键解锁。</p>
<p><strong>界面自定义</strong>　秒钟大小、按键图标、菜单序号和主菜单图标可选。</p>
<p><strong>自动休眠</strong>　可分别设置自动调暗、熄屏和休眠时间。</p>
<p><small>亮度、屏幕帧率和动画帧率可调，支持中英文切换、菜单循环和屏幕照明。</small></p>
</td>
</tr>
</table>

低电量、接电、播放失败和插拔卡可分别设置亮屏提醒。「设备信息」可查看版本、电量和电压，扫码获取固件、字库和项目资料。

支持虚拟串口、性能显示、芯片温度和唯一 ID 查询。恢复出厂设置会清除游戏成绩、进度和累计听歌时间。

### 音频格式与耳机适配

| 来源 | 采样率 | 格式与限制 |
| --- | --- | --- |
| MP3 | 最高 48 kHz | 最高 320 kbps，支持固定和可变码率 |
| FLAC | 最高 48 kHz | 16 / 24 位音源，需含总采样数，最大块长 4608 |
| WAV | 最高 96 kHz | PCM 16 位，最高 3072 kbps |
| USB 声卡 | 固定 48 kHz | PCM 16 位，双声道 |

本机三种音乐格式都支持单声道和双声道，统一以 16 位输出。常见的 44.1 kHz / 16 位文件可以直接播放。遇到不兼容的文件，请先转换编码，单改扩展名无效。

**音频输出**　3.5 mm 立体声接口，可接有线耳机或有源音箱的 AUX 输入。音量 0–30 档，可选模拟、数字或混合调节。无内置扬声器，不支持蓝牙。

**耳机选择**　三段式和[常见四段式耳机](docs/使用指南/常见问题.md#耳机与声道)均可听歌，不支持麦克风和线控按键。

**耳机座**　从插孔向内依次为地（GND）、右声道（R）、左声道（L）。

## 快速上手

### 第一次装卡

1. **选卡**　推荐 128 GB 及以内的 microSD 卡（TF 卡），支持 FAT32 和 [exFAT](#sd-卡固件升级)。
2. **装字库**　解压[字库包](docs/使用指南/Pebby-Player-SD.zip)，将 `PEBBY_SYSTEM` 放到卡根目录，用于显示中文歌名、歌词和正文。
3. **拷歌和书**　歌曲和 TXT 可放在根目录或任意普通文件夹。LRC 歌词推荐与歌曲同目录、同名。可用电脑或开启 OTG 的手机通过[机内读卡器](#连接电脑与手机)直接拷入。

<p align="center"><img width="534" alt="歌曲和 TXT 直接放在卡根目录的示例，升级时才需要 UPDATE.BIN" src="docs/使用指南/图片/装卡示例.png"></p>

支持最多 10 层子目录，歌曲和书籍的完整路径最长 255 字节（UTF-8）。

**听歌**　插好卡和耳机，拨动侧面开关开机。在时钟页按中键，选「浏览音乐」，找到歌曲后按中键播放。

**读书**　在时钟页按右键，选「电子书 → 浏览书籍」，找到 TXT 后选「开始阅读」。

[按键速查](docs/使用指南/使用手册.md)　·　[完整菜单树](docs/使用指南/使用手册.md#完整菜单)　·　[常见问题](docs/使用指南/常见问题.md)

### 充电与电源

USB-C 接 5 V 电源，可关机充电，也可边充边听。装有电池时，**红灯表示充电中，绿灯表示充电完成**。蓝灯是电源指示灯，可选装。

### SD 卡固件升级

已装引导程序（Bootloader）的播放器可直接用 SD 卡更新应用（App）。

1. 备份 `PEBBY_SYSTEM`。将[新版固件](#资料下载) `UPDATE.BIN` 放到卡根目录。
2. 插卡开机。若用机内读卡器传输，先在电脑上安全弹出或在手机上卸载 USB 存储，等播放器重新识卡后选「设置 → 重启」。**写入和校验期间不要断电或拔卡。**
3. 在「设置 → 设备信息」核对版本，确认成功后移走升级包。

**能用 exFAT 听歌，却无法升级？** App 从 v1.5.0 起支持日常读写 exFAT，Bootloader 从 v1.1 起支持用 exFAT 卡升级。如果引导较旧，先用 FAT32 卡升级 App，再换回 exFAT 卡听歌。SD 卡升级不会更新引导程序。[换卡与升级排查](docs/使用指南/装卡与升级.md)

## 硬件设计与性能

### 机身尺寸与主板设计

机身约 **51 × 32 × 13 mm**，不含凸出的键帽。正面配有五颗按键和 0.96 英寸 OLED 屏幕（128 × 64，黑底白字）。侧边设有 3.5 mm 耳机口、卡槽和电源开关，USB-C 用于单节锂电池充电和数据传输。

| V2.0 主板正面 | V2.0 主板背面 |
| :---: | :---: |
| <img width="218" alt="V2.0 主板正面 3D 预览，已装 OLED 屏幕，屏幕下方是五颗十字排列的轻触按键" src="docs/硬件设计/PCB/主板图片/屏幕与按键面-带屏.png"> | <img width="218" alt="V2.0 主板背面 3D 预览，电池座、主控、蓝色电源灯和烧录孔" src="docs/硬件设计/PCB/主板图片/芯片与卡座面.png"> |
| OLED 屏幕、五颗轻触按键、安装孔 | 主控、音频芯片、卡座及接口 |

**STM32F401RET6** 负责读卡、显示和音频解码，其中 MP3 使用 Helix 软件解码。**ES8388** 通过 I²S 接收音频，驱动耳机输出。

### 外壳怎样装在一起

<p align="center"><img width="478" alt="V2.0 装配动画，前壳、连体键帽、屏幕垫片、主板和后壳依次展开" src="docs/硬件设计/装配图片/外壳装配顺序.gif"></p>

五颗键帽连成一件，对准主板的轻触开关。动画取自 SolidWorks 导出模型，绿色标出屏幕垫片，省略了 OLED 面板、电池和螺丝。打印前请按[主板版本](#版本说明)选后壳。

### 软件设计

音频解码和界面刷新分别运行在两个 FreeRTOS 任务中。切到电子书、游戏或时钟页面时，[播放器](application/app_player/app_player.c)仍在后台解码，音乐继续播放。

播放页从解码后的音频中采样，通过 256 点定点 FFT 计算 [16 段频谱](framework/services/audio/audio_spectrum.c)。[同步歌词](application/app_lyric/app_lyric.c)按播放进度更新，快进、快退后会跟着跳转。

### 亮屏听歌能用多久

样机电池标称 **260 mAh**，屏幕亮度 50% 时，实测可连续亮屏播放约 **4 小时**。

用 15 档音量播放同一段测试音，熄屏后平均电流**降低约 19%**。

<p align="center"><img width="632" alt="V2.0 实测，亮屏与熄屏播放、插卡时钟、休眠及关机电流对照，关机单独以微安计" src="docs/硬件实测/对比图表/整机电流对照.png"></p>

[查看各场景的测量条件和原图](docs/硬件实测/测试说明.md#关机和休眠相差多少)

### 耳机口的低频表现

用同一副耳机，以 20 档音量测量同一声道。**在 20 Hz 处，V2.0 主板的衰减比 V1.0 小约 11 dB**。

<p align="center"><img width="632" alt="两版主板的 21 点耳机口频响曲线，同一负载下低频 −3 dB 点约为 94 Hz 和 18 Hz" src="docs/硬件实测/对比图表/耳机口频率响应.png"></p>

[原始波形与条件](docs/硬件实测/测试说明.md#频响怎么比)　·　[交互频响曲线](docs/硬件实测/实测报告.html)

## 复刻指南

### 选板、备料与下单

首次制板可选 [V2.0 主板与配套外壳](docs/硬件设计/硬件复刻.md#直接取对应的文件)。按同版 BOM 备料，电池、打印件和螺丝另备。

**焊接要点**　0402 阻容、ES8388 底部焊盘、30 针 OLED 排线、USB-C 数据脚。[焊点图](docs/硬件设计/装配图片/焊点与连锡处理.png)

**裸板测试**　烧录后用 USB-C 供电，测试屏幕、按键、读卡和播放。

- **屏幕**　0.96 英寸、128 × 64、SSD1315，选 **30 针焊接排线裸屏**，核对排线顺序和外形。
- **电池**　样机用 301640。可接 **1.25 mm、2 针**电池座，或直焊至 U7 焊盘。[接法与极性](docs/硬件设计/硬件复刻.md#电池怎么接)
- **外壳**　前壳、后壳、连体按键和屏幕垫片。样机用 4 颗 **M2×10 mm** 螺丝，装配前核对孔深。
- **烧录**　ST-Link、**1.27 mm 单排 6 针**排针或转接线。临时固定的排针须断电后取下。

**PCB 下单**　两版 Gerber 压缩包同名，请分目录保存。PCB 约 **30 × 48.54 mm**，成品板厚选 **1.2 mm**，以便按键和接口对齐。

<p align="center"><img width="448" alt="PCB 下单时选择 1.2 mm 成品板厚的示意图" src="docs/硬件设计/装配图片/下单板厚.png"></p>

### 焊接与上电检查

1. **先认方向**　对照 PCB 标记，找准主控和 ES8388 的 1 脚。芯片上的圆点或缺口可帮助定位，二极管、LED 和电解电容的极性按对应型号核对。
2. **焊芯片和排线**　先焊低矮元件，再装接口。ES8388 底部焊盘锡量过多会顶起芯片，容易让四周引脚虚焊。板子冷却后对齐 OLED 排线的 1 脚，固定两端再逐脚焊。连锡处加少量助焊剂，用吸锡带去除多余焊锡。
3. **查 USB-C**　焊牢外壳固定脚，再放大检查尾部数据脚。断电测量时，A6 与 B6（D+）应相通，A7 与 B7（D−）也应相通，**D+ 与 D− 之间不能短路**。

<p align="center"><img width="592" alt="主控引脚、USB-C 插座尾部数据脚和 OLED 排线焊盘位置" src="docs/硬件设计/装配图片/焊点与连锡处理.png"></p>

**断电查短路**　断开 USB、烧录器和电池，确认无残余电压后，用万用表通断档分别测板端 3V3、USB 5V、电池座正极与 GND。若持续蜂鸣，改用电阻档复查。阻值持续接近零欧时先别上电。下图测点仅对应 **V2.0**，V1.0 的 CN1 第 1、2 脚与图中相反。

<p align="center"><img width="564" alt="V2.0 板端测点与蓝灯位置，标注 3V3、USB 5V、电池座、GND、U8 和 R28" src="docs/硬件设计/装配图片/断电检查与蓝灯.png"></p>

**首次上电**　先不接电池，用 USB-C 供电并打开开关。装有 U8 和 R28 的板子应亮蓝灯。用直流电压档确认 3V3 对地约为 3.3 V。若已装的灯不亮、电压异常、芯片迅速发热或有异味，立即断电。[测点与排查方法](docs/硬件设计/硬件复刻.md#2-焊接和裸板检查)

### 第一次烧录

使用[发行版固件](#资料下载)无需安装 Keil 或自行编译。**空板只需用 ST-Link 写入 `bootloader.hex`**，再用 SD 卡安装播放器应用。

**断电取卡，核对 CN1 再接线。** 图中 V2.0 的 1、2 脚依次为 GND、3V3，**V1.0 顺序相反**。用 USB-C 供电时，勿并接烧录器的电源输出。

<p align="center"><img width="506" alt="V2.0 主板 CN1 接线，DIO 接 SWDIO，CLK 接 SWCLK，GND 共地，3V3 仅接目标电压参考输入，SW6 为复位键" src="docs/硬件设计/装配图片/SWD接线图.png"></p>

接好线再供电，按 [STM32 ST-LINK Utility 图文教程](https://zhuanlan.zhihu.com/p/448660584) 写入并校验[引导程序](#资料下载)。本板主控为 **STM32F401RET6**。

| 文件或分区 | Flash 地址范围 | 用途 |
| --- | --- | --- |
| `bootloader.hex` | `0x08000000` – `0x08007FFF` | 首次烧录引导 |
| 设备参数区 | `0x08008000` – `0x0800FFFF` | **保留，勿擦写** |
| `Project.hex` | `0x08010000` – `0x0807FFFF` | 无卡时，刷完引导再写应用 |

HEX 自带地址，**不要全片擦除**。`UPDATE.BIN` 仅用于 SD 卡升级。

仅烧录引导时，无卡开机显示 **APP LOST / INSERT SD** 属正常现象。用电脑卡槽或外置读卡器将 `UPDATE.BIN` 复制到卡根目录。关机插卡，开机自动安装。写入期间勿断电、拔卡或复位。

| 等待插卡 | 安装成功 |
| :---: | :---: |
| <img width="204" alt="引导提示 APP LOST 和 INSERT SD" src="docs/硬件设计/装配图片/引导等待插卡.png"> | <img width="204" alt="安装完成提示 UPDATE DONE 和 SUCCESS" src="docs/硬件设计/装配图片/应用安装成功.png"> |
| 引导程序已运行 | 随后进入播放器 |

### 合壳前的检查

先在裸板上低音量试听左右声道，逐个试按五颗键，再收藏一首歌。重启后在「我的收藏」里找回它，然后测试两种 USB 模式。

1. **读卡器**　用电脑或开启 OTG 的手机拷入一首新歌。安全弹出或卸载后，等播放器重新识卡，再从「浏览音乐」选歌试听。
2. **声卡**　停播并关闭读卡器，启用 USB 声卡。确认电脑能选到 Pebby-Player USB Audio，耳机里能听到电脑的声音。

### 装配和验收

从配套外壳的「打印」目录取四个 STEP。前壳放好按键和屏幕垫片，再装主板。点亮检查窗口四角，断电后试放电池和后壳。下图为早期样机。

| 屏幕与垫片 | 电池与引线 |
| :---: | :---: |
| <img width="203" alt="装配实拍，OLED 屏幕翻开后的垫片位置与排线焊点" src="docs/硬件设计/装配图片/屏幕与垫片实拍.jpg"> | <img width="203" alt="装配实拍，电池插头、红黑引线和主板四角安装孔" src="docs/硬件设计/装配图片/电池与走线实拍.jpg"> |
| 排线留出弯曲余量，焊点不要顶住屏幕 | 断电试放，避开焊点、排针、螺柱和螺丝 |

断开 USB 和烧录器，核对[电池保护与充电规格](docs/硬件设计/硬件复刻.md#电池怎么接)。U7 第 1 脚接正极，第 2 脚接负极。直焊只焊主板端的引线，**不要直接焊电芯**。合壳时勿挤压电池。

合壳后再检查五键回弹、电源拨杆、插卡退卡和两个插头的行程，复测播放、收藏、读卡器和声卡。[物料、打印与装配详解](docs/硬件设计/硬件复刻.md)

## 版本说明

**V1.0 和 V2.0 主板的软件通用**，升级时都用同一个 `UPDATE.BIN`。制板或打印外壳时，请按主板丝印和卡座位置选配。

<table width="100%">
<tr><th width="70">主板</th><th width="32%">配套外壳</th><th>识别特征</th></tr>
<tr><td>V1.0</td><td>V1.0 原壳或整套 V1.1 改进壳</td><td>卡座靠外，后壳为直通卡窗。改进壳增加接缝挡边，键帽更突出。</td></tr>
<tr><td>V2.0</td><td>V2.0 外壳</td><td>卡座内移，后壳为弧形导向窗。耳机输出每声道一颗 220 µF 电解电容。</td></tr>
</table>

[PCB 电路对比](docs/硬件设计/PCB/PCB版本对比.html)　·　[外壳结构与打印记录](docs/硬件设计/外壳/外壳版本记录.html)

## 资料下载

| 要做什么 | 下载哪些文件 |
| --- | --- |
| 第一次装卡 | [字库包 ZIP](https://github.com/ZeroOneLab/Pebby-Player/releases/download/v2.0.0/Pebby-Player-SD.zip) · [Gitee 直下](https://gitee.com/ZeroOneLab/Pebby-Player/raw/v2.0.0/docs/%E4%BD%BF%E7%94%A8%E6%8C%87%E5%8D%97/Pebby-Player-SD.zip) · [百度网盘](https://pan.baidu.com/s/14Jd7RoKGBvY8IloU4HgeAQ?pwd=1234)，解压后把 `PEBBY_SYSTEM` 放到卡根目录 |
| 更新播放器 | [固件发行页](https://github.com/ZeroOneLab/Pebby-Player/releases) → **Assets** → `UPDATE.BIN`，按 [SD 卡升级](#sd-卡固件升级)操作 |
| 首次烧录空板 | 从[发行附件](https://github.com/ZeroOneLab/Pebby-Player/releases)取带 `bootloader.hex` 的烧录包和 `UPDATE.BIN`，按[第一次烧录](#第一次烧录)操作 |
| 制板和打印外壳 | [按主板版本下载](docs/硬件设计/硬件复刻.md#直接取对应的文件)原理图、BOM、Gerber 和外壳 STEP，也可打开[嘉立创开源工程](https://oshwhub.com/wang_2869902214/project_gnmvcrwa) |

**完整工程**　[GitHub](https://github.com/ZeroOneLab/Pebby-Player) 选 **Code → Download ZIP**，或在 [Gitee](https://gitee.com/ZeroOneLab/Pebby-Player) 选「克隆/下载 → 下载 ZIP」。源码压缩包不能直接用于升级。

[全部资料](docs/)　·　[编译与打包](docs/固件开发/构建与烧录.md)　·　[ST-LINK Utility 官方下载](https://www.st.com/en/development-tools/stsw-link004.html)

## 购买与交流

**[嘉立创优选购买成品](https://www.jlc-yx.com/products/detail/653095632723697665)**　主机已装好外壳、电池并刷好固件，随附 1 米 USB-C 数据线。自备 **microSD 卡和 [3.5 mm 有线耳机](#音频格式与耳机适配)**，按[第一次装卡](#第一次装卡)拷入字库和歌曲即可听歌。

也可以加入 QQ 群 **1063350748**，在群公告中查看闲鱼购买链接，或联系群主。

欢迎来群里晒晒自己做的播放器。遇到问题，可以附上主板版本、固件版本、操作步骤和屏幕提示，在群里交流或提交 [GitHub Issue](https://github.com/ZeroOneLab/Pebby-Player/issues)。

**零壹实验室 · ZeroOneLab**　[GitHub](https://github.com/ZeroOneLab/Pebby-Player)　·　[Gitee](https://gitee.com/ZeroOneLab/Pebby-Player)

[自有固件采用 MIT 许可](LICENSE)。第三方组件和字库遵循各自的许可。
