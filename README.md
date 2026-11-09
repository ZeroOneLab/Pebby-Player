# Pebby-Player

基于 **STM32F401RET6 + ES8388 + SSD1306** 的开源 SD 卡音乐播放器。项目使用 FreeRTOS 调度，FatFs 管理 SD 卡，Helix 解码 MP3，WAV PCM 直通，WeGui 提供 128×64 单色界面；同时包含独立的 SD 卡升级 Bootloader。

这是面向当前 F401RE 板卡的嵌入式工程，不是任意 STM32 开发板的即插即用固件。功能宏和通用框架中保留了扩展入口，**宏存在不代表当前硬件或 Keil 工程已经接入该能力**。

## 硬件基线

| 项目 | 当前配置 |
| --- | --- |
| MCU | STM32F401RET6，Cortex-M4F，固定运行主频 84MHz |
| 存储资源 | 512KiB 内部 Flash、96KiB SRAM；默认 FreeRTOS 动态堆预算 56KiB，不是全部 SRAM |
| 时钟 | HSE 8MHz；PLL 提供 84MHz 系统时钟与 48MHz SDIO 时钟源；RTC 使用 32.768kHz LSE |
| 音频输出 | ES8388，软件 I²C 控制（PB8/PB9，7 位地址 0x10），I²S3 + DMA 输出；当前耳机通路为 LOUT1/ROUT1 |
| 音频数据线 | MCLK=PC7、LRCK=PA15、SCLK=PB3、SD=PB5；复用调试相关引脚，移植时核对 AF 与调试方式 |
| 显示 | SSD1306，128×64，四线 SPI；SCK=PB10、MOSI=PB15、CS=PB12、RES=PB13、DC=PB14 |
| SD 卡 | SDIO 四线：PC8～PC12、PD2；PC6 低有效卡检测；DMA 传输 6MHz，MSC 轮询 1MHz |
| 输入与电源 | 五个 GPIO 按键；PA6 经 10kΩ/10kΩ 分压采样 SYS 电压 |
| 调试 | USART1，PA9/PA10，1000000bps；日志与 Letter Shell 共用，建议 UTF-8 终端 |

硬件逻辑索引见 [board_config.h](<board/board_config.h>)，实际 GPIO/AF、DMA、IRQ 和通道表还需核对 [BSP 目录](<board/bsp/>)。不能只改配置宏就假定完成移植。

## 当前功能与预留

### 当前产品已接入的功能

- 浏览 SD 卡目录并播放 MP3 / WAV / FLAC（WAV 与 FLAC 为 PCM 16-bit，单/双声道；FLAC 支持 8～48kHz），支持播放/暂停、停止、音量 0～33、同目录上一曲/下一曲，以及顺序播放、目录循环、单曲循环和随机播放。播放范围可切换“当前文件夹 / 全部歌曲（含子文件夹）”：顺序和目录循环按深度优先跨目录，随机和单曲循环当前仍只在当前文件夹内生效。
- 退出播放页继续播放，可从“返回播放”返回；长按中键返回文件浏览器时定位到当前曲目所在目录；音乐菜单显式停止，浏览时选择其他歌曲会切歌。读卡器、菜单重启和恢复出厂在播放会话仍占用时只提示手动停止，不代用户停歌。
- 音乐菜单提供只读累计听歌时长，按已提交播放进度累计，定位跳转不计；暂停停稳或会话结束后保存。系统提供恢复出厂确认入口，恢复设置并清零时长成功后重启。
- 音乐设置新增 ES8388 硬件立体声增强：0～7、步长 1、默认关闭；确认后应用并保存，取消不生效，支持单独恢复音效默认值。
- 音乐设置支持一次性定时停止：0～90 分钟滑条显示并修改剩余时间，0 取消定时，可选择到时立即停止或播完当前曲；暂停到期直接停止，不保存定时任务。
- 左右长按预览快退/快进，松开后异步提交定位；MP3 为近似定位，WAV PCM 精确到采样帧。
- 展示标题、歌手、播放进度、RTC 时间和电源状态；解析 ID3v1、ID3v2.2/2.3/2.4 的部分文本字段。
- SD 热插拔与卷挂载管理、UTF-8 长文件名、中文/英文 UI、界面设置、播放器音量、播放范围和播放模式持久化。
- 系统显示设置新增“熄屏设置”：暗屏时间、熄屏时间、暗屏亮度三条滑条，均掉电保存；到时先降亮再关显示，暗屏或熄屏后的第一次按键只唤醒并恢复原亮度，全部松开后才接受下一次操作。默认关闭，仅关面板，不停止播放或定时。
- SYS 电压采样、电池百分比估算及外部供电推断；不是充电管理或电池在位检测。
- UART 与 USB CDC 日志、双输入合流 Shell、RTC 时间服务、片内 Flash KV 参数存储。
- 独立看门狗与周期喂狗任务（默认启用）；保留可选任务注册/签到能力，当前不监督业务任务。
- 独立 Bootloader 从 SD 根目录读取 `UPDATE.BIN`，校验 CRC 后更新 App；支持上电按住中键强制升级。

具体按键操作、标签兼容和播放测试清单见 [音乐播放器说明](<docs/开发资料/音乐播放器.md>)。

### 保留但未完成接入

- USB CDC 与 SD 读卡器（MSC）已完成软件集成；默认编译两者，读卡器运行期开关上电关闭、不保存。复合枚举、收发、切换与重连仍需实板验收。
- 当前仓库保留音频、按键、存储、显示等产品路径；WAV PCM16 与 FLAC 已接入（单/双声道），WAV 24-bit 与 FLAC 24-bit 尚未接入，格式枚举存在不代表输出链路支持对应位宽。
- 收藏仍为占位；歌词、真实音频频谱和 ±2000ms 歌词偏移已接入。显示模式提供歌名歌手同行、显示歌词、显示频谱三个开关；同行时支持双行歌词、双行高度频谱或歌词与频谱各一行。后台和熄屏时停止频谱分析与绘制，播放页模式图标随实际设置变化；长时间稳定性与运行资源余量仍需实板验收。
- 默认启用 FreeRTOS tickless 空闲睡眠；调度器启动后 HAL/驱动超时改用 OS tick，tickless 睡眠由内核补偿，DWT 仅保留短延时和运行统计。电池供电不初始化 USB，插入 USB 后整机再初始化 CDC/MSC/读卡器；USB 外供判断使用 SYS 电压。

产品裁剪和默认值以 [app_config.h](<application/app_config.h>) 为准；预留功能宏用于表达后续接入入口，不代表对应实现当前可启用。

## 构建与首次烧录

### 环境

- Windows + Keil µVision 5，使用 **Arm Compiler 5（AC5）**。两个工程当前登记的是 V5.06 update 7（build 960）；需安装可用的 AC5 工具链及 STM32F4 器件支持/Flash 下载算法。
- ST-Link 或等效 SWD 下载器，匹配上述接线的 F401RE 板卡和 FAT 格式 SD 卡。
- Python 3 用于 `gen_keil_c_cpp_properties.py` 等工程辅助脚本；`make_update_bin` 为 PowerShell/批处理。主机脚本不替代 AC5 的固件构建。

### 构建

1. 打开 [App Keil 工程](<board/MDK-ARM/Project.uvprojx>)，选择 `Target 1`，执行 Rebuild。
2. 打开 [Bootloader Keil 工程](<bootloader/MDK-ARM/bootloader.uvprojx>)，选择 `bootloader`，执行 Rebuild。
3. 保持工程中的 `--split_sections -Ospace`、microLIB、启动文件、包含路径及预处理定义；不要直接改成 AC6/GCC 并假定 ABI、链接和内联汇编兼容。
4. 检查构建输出的错误、警告、ROM/RAM 使用量和链接地址。App 的 after-build 命令用 `fromelf` 导出二进制；若工具不可见，先修复 Keil 工具路径。

默认输出位置：

```text
build/output/Project.axf
build/output/Project.bin
build/bootloader/output/bootloader.axf
```

App 与 Boot 分开构建、分开输出，不共用同名产物。发布前应完整重建两工程并检查构建日志，不能用既有二进制代替当前源码的构建结果。

### 烧录顺序与擦除设置

1. **两个工程**均在 `Options for Target → Utilities → Settings → Flash Download` 选择 **Erase Sectors**，不要使用 **Erase Full Chip**，避免清掉另一固件或 KV 参数。
2. 首次安装按 **先烧 Bootloader，再烧 App** 的顺序。Boot 在 App 未安装时可能显示等待升级；仍可通过 SWD 连接并下载 App，不需要改动布局或整片擦除。
3. 两者烧完后复位或重新上电，由 Flash 基址的 Bootloader 跳转到 App。只烧 App 时，调试器可以设置 PC/SP 直启，但这不等同于正常冷启动。
4. App 必须链接到 `0x08010000`，不能把链接于 `0x08000000` 的镜像当作本项目 App 烧入或打包。

## Flash 布局与 SD 升级

容量单位 `KiB = 1024 bytes`。512KiB Flash 按 **32 + 32 + 448KiB** 分配：

| 区域 | 地址范围（含端点） | 容量 | 物理扇区 |
| --- | --- | --- | --- |
| Bootloader | `0x08000000`～`0x08007FFF` | 32KiB | Sector 0～1 |
| KV 参数 | `0x08008000`～`0x0800FFFF` | 32KiB | Sector 2～3 |
| App | `0x08010000`～`0x0807FFFF` | 448KiB | Sector 4～7 |
| App trailer（包含于 App 区） | `0x0807FFF0`～`0x0807FFFF` | 16B | App 尾部 |

App 可链接载荷上限为 **448KiB − 16B = `0x6FFF0`（458736 字节）**，不是额外多出一个 trailer 分区。App 配置、独立 Boot 布局、擦除扇区以及两个 Keil 工程需要手工同步；发布前必须人工核对 App/Boot/Keil 三处布局。

在仓库根目录运行以下命令，或把 App 二进制拖到 [打包入口](<tools/make_update_bin.cmd>)：

```bat
tools\make_update_bin.cmd build\output\Project.bin
```

默认生成 `tools\UPDATE.BIN`，复制到 SD 卡根目录后重新上电。打包脚本从 App Keil 工程读取链接载荷上限和 RAM 范围，从产品配置读取版本，不以文档中的容量或旧产物长度作为唯一依据。自动升级仅接受更高版本；按住中键 PC13 上电可忽略版本条件。

**没有双镜像回滚或断电原子保证**。升级擦除后掉电可能丢失 App，此时由 Boot 等待重新升级或使用 ST-Link 恢复。CRC 仅检查数据完整性，不是签名或来源认证。完整协议和移植边界见 [Flash 分区与 Bootloader](<docs/开发资料/Flash分区与Bootloader.md>)。

## 构建与打包检查

发布前至少执行：

```text
python tools/gen_keil_c_cpp_properties.py     # 可选：同步 VS Code IntelliSense
tools\make_update_bin.cmd build\output\Project.bin
```

- `make_update_bin.ps1` 从 App Keil 工程读取链接载荷上限和 RAM 范围，校验载荷大小、初始 SP、入口地址和版本，再生成 `tools\UPDATE.BIN`。
- 两个 Keil 工程必须分别 Rebuild；主机辅助脚本不能代替 AC5 构建、完整链接和实板测试。
- 布局一致性（App/Boot 宏、物理扇区、Keil 链接区）当前人工核对；打包脚本只校验载荷和向量表，不替代分区决策。

实板至少覆盖：冷热启动、无卡/坏卡/热插拔、持续播放、暂停与定位时拔卡、切歌时停止、中文长路径、设置掉电保存、RTC 跨日、串口异常输出，以及升级成功/坏 CRC/升级中断电恢复。新的 DWT 时间基准还需覆盖约 51 秒计数回绕、调度前后衔接和长时间运行；不能用主机 stub 测试代替。

## 移植清单

### 更换硬件音频 codec（例如替换 ES8388）

1. 实现现有 [audio_dev 接口](<framework/drivers/audio/audio_dev.h>)的虚表和设备生命周期；不另造服务或抽象层。播放驱动须实现 `write/drain/enable` 的缓冲完成语义，同步输出的 `drain` 可直接返回成功；不支持的录音等可选能力返回 `ERR_NOT_SUPPORT`。
2. 核对寄存器控制总线/地址、上电与静音顺序、MCLK/LRCK/BCLK 比例、I²S 格式、有效位宽、声道、采样率范围及耳机输出通路。
3. 同步 BSP 的引脚/AF、I²S 与 DMA/IRQ、发送完成等待及停止/排空行为，不能只替换寄存器表。
4. 在 [应用装配](<application/app_main.c>)注入新的 `audio_dev_base_t`，保留错误传播和单点报告；核对 Keil 源文件、包含路径及资源预算。
5. 在实板验证静音、音量上下限、不同采样率、停止尾音、失败恢复及持续播放。

若更换的是**文件格式解码器**，实现 [audio_codec 操作表](<framework/services/audio/audio_codec.h>)，通过 read/seek 回调访问数据，在 [播放器业务](<application/app_player/app_player.c>)登记；无定位能力就明确返回不支持。当前 MP3/WAV/FLAC 输出统一为 16 位双声道 PCM，不可把格式枚举存在当作整个输出链路已支持所有位宽。

### 更换 MCU 或板卡

- 同系列换引脚：同步硬件配置、BSP 通道表、GPIO AF、DMA stream/channel、IRQ 及调试引脚占用。
- 换 MCU：同步 CMSIS/HAL、startup 向量表、系统时钟/PLL、FPU/ABI、RTOS 移植层与中断优先级、Keil 器件/下载算法/ROM/RAM，不仅是 [board_config.h](<board/board_config.h>)。
- 重新核定 Flash 擦除几何与编程粒度、FAL/KV 连续等大擦除块、App/Boot/trailer/链接区、打包边界和 SRAM 向量合法性；独立 Boot 的时钟、串口、OLED、SDIO、按键也要同步。
- 重新核定时基：当前方案固定主频；启动期 HAL 用临时 SysTick，调度器启动后 HAL 超时改用 OS tick，tickless 睡眠由内核补偿；DWT 保留短延时与运行统计。没有 DWT 或需要计数停走的低功耗时必须提供等价时基，不能默认为兼容。
- 搜索项目维护的 middleware config/port 和 `board/USB_DEVICE` 中的平台依赖，保留上游许可证。

## USB CDC 调试控制台

- 默认启用 CDC，日志镜像到 UART/CDC，Shell 保持同一个实例的双输入合流和双路输出；两端同时输入可能拼成一条命令，目前不提供独立会话。UART 仍是 USART1、1000000bps。
- `APP_LOG_USB_CDC_EN`、`APP_SHELL_USB_CDC_EN` 手动设置为 0/1；`APP_USB_VCP_EN` 由两者逻辑或派生，`APP_USB_EN` 再汇总 CDC/MSC。两条 CDC 通路均关闭时裁掉 CDC；后续新增使用者时加入派生条件。对应服务总开关关闭时，USB 选项可以保留为 1，CDC 仍会开启，但不会产生该服务的输入/输出，不改变 UART 通路。
- App 通过 `usb_device_init()` 统一准备 CDC 并启动设备栈。电池供电不初始化 USB；检测到外供后才启动，USB 就绪后 CDC 日志/Shell 和读卡器可用。仅当日志及其 USB 通路都开启时，才等待已枚举且 DTR 有效，默认 `APP_USB_BOOT_WAIT_MS=3000` ms；电池启动和外供热插拔不等这个预算。终端如有 DTR 选项可启用以提前结束等待，但运行期收发不强制要求 DTR。超时继续启动，无历史日志回放；电池启动和运行中热插拔不等待该预算，电池期间也不缓存日志。
- CDC 波特率设置只保留 CDC 类请求，不修改 UART；使用 UTF-8 终端。日志 USB 输出非阻塞，Shell USB 输出预算为 `APP_SHELL_USB_WRITE_TIMEOUT_MS=50` ms；主机不读、缓冲满或拔线不能无限阻塞输出。发送接口返回实际进入队列的字节数，不等于电脑应用已接收；统计通过 `usb_cdc_if_get_stats` 查询。
- USB 等待接口的 `timeout_ms` 均表示有限毫秒预算：0 立即查询/尝试，其他值按给定预算等待，条件满足提前返回；不设额外的 5s 或 2^31ms 上限，`UINT32_MAX` 也不解释成永久等待。写接口的等锁和等队列空间共用一份预算，受 RTOS 调度与 tick 精度影响。
- 项目 USB 接入集中在 `board/USB_DEVICE`：`App/usb_device.c` 管理生命周期和状态，`App/usbd_cdc_if.c` 管理 CDC 回调/缓冲；厂家名、产品名、VID/PID 集中在 `App/usbd_desc.c` 顶部配置，序列号在该文件读取芯片 UID。`Target/usbd_conf.c/h` 管理 HAL PCD 适配、协议栈参数和 CDC 队列容量，`bsp_usb` 只准备 GPIO、时钟和 IRQ。`Target/usbd_sources.c` 是 Keil 的上游源码裁剪入口，不重复登记其中包含的源文件。
- 硬件使用 PA11/DM、PA12/DP，不占用 UART 的 PA9/PA10。现板无 VBUS 检测，使用 HAL 的关闭 sensing 模式；供电自动切换并不提供物理插拔状态，不能保证完整 USB 电气接入合规。挂起只暂停通信，复位/重新枚举清理旧收发状态；主机断电、Hub、休眠恢复与反复插拔需实板验证。
- 默认复合描述符为 `Pebby-Player CDC + SD Reader`，芯片 UID 为序列号，VID/PID 暂用 ST 示例 `0483:5740`，不是本产品的量产标识授权。声明可独立供电、最大 USB 取电 500mA；这只是开发描述符，不控制充电/限流，真实电路（含充电电流、配置前取电）仍需核对。由单 CDC 升级后，如主机缓存旧描述符，需清理旧设备记录再复测。
- 中间件采用 ST 官方 `stm32-mw-usb-device v2.11.6` 的未修改 Core、CDC、MSC 与 CompositeBuilder 子集，来源：`https://github.com/STMicroelectronics/stm32-mw-usb-device/tree/v2.11.6`；完整上游许可证保留在 `framework/middleware/STM32_USB_Device/LICENSE.md`，该组件有 ST 芯片使用等限制，不按项目自有代码重新许可。项目适配在 `board/USB_DEVICE` 与 `bsp_usb` 中维护。
- 软件回归不能替代实板：验证上电已插线、后插线、终端关闭重开、DTR 未启用、63/64/65 字节边界、长数据、传输中拔线、主机不读与挂起恢复，并回归 UART、音频播放和看门狗。未接入 USB 升级功能。

## SD 读卡器（USB MSC）

- `APP_USB_MSC_SD_EN=1` 编译 SD 读卡器；在“存储 → SD读卡器”手动开启。开关只保存在 RAM，上电/复位默认关闭；USB 未插入或主机未配置时不可开启，避免无意义占用本地卷。
- 开启时先关闭本地文件、卸载卷并暂停本地挂载。卡插拔检测和消抖复用现有卷监测任务；读卡器模式、卷交接、识卡/释放和主机弹出集中在 `usb_msc_svc`，`usbd_storage_if` 只做 LUN0 就绪/容量/读写转发，UI 只调用开关接口。MSC 使用标准存储回调同步轮询读写，不创建专用任务。BSP 将轮询时钟暂限为 1MHz，为 FIFO 搬运预留余量，返回前恢复原档位，本地音乐读取仍用 6MHz SDIO DMA。CDC 与 MSC 同时编译时使用复合设备，切换介质不会断开 CDC；SD 轮询期间可能延迟 CDC 和界面响应。
- 读卡器开启时，进入文件浏览/音乐浏览显示空列表，提示“关USB读卡器”，用户手动返回；提示使用现有基础字库，不修改 WeGUI 字体资源。退出播放页不停止音乐；开启读卡器前必须由用户手动停止播放，并等待会话资源释放。关闭读卡器不弹确认框，停止 MSC 访问后恢复本地自动挂载，重新进入浏览器时重新扫描目录。
- 主机发送介质弹出命令后锁存弹出状态（页面显示 `Ejected`），保持开关开启和本地卷暂停；USB 复位、挂起或重新插线不清除弹出状态，须手动关闭再开启才能重新导出。CDC 仍可用，系统可能保留空读卡器设备节点，主机界面的呈现由操作系统决定。
- 设备侧关闭相当于移除介质，不能替主机提交尚未发出的缓存写入。实板需核对大文件复制及校验、CDC 日志延迟、主机弹出、写入中关闭、传输中拔线/复位、无卡开关与插拔卡，以及关闭后浏览和播放。MSC 不增加任务栈或事件队列；轮询读写的响应延迟及 USB 中断栈余量须实测。

## 电脑端歌词准备

电脑端歌词工具已独立成仓库：[ZeroOneLab/pebby-lyrics](https://github.com/ZeroOneLab/pebby-lyrics)，从 QQ 音乐（优先）和 LRCLIB（兜底）批量生成与音频同名的标准 `.lrc`，提供图形界面、命令行和单文件 EXE，安装与参数见该仓库 README。设备端提供真实 PCM 频谱和 ±2000ms 歌词偏移（100ms 步进，掉电保存）；“显示模式”可配置歌名歌手同行、显示歌词、显示频谱。同行标题合并滚动，歌词独占两行时预览下一句，频谱独占两行时增高柱条；分行时歌词和频谱互斥，两项都关闭时显示提示。

固件版本为 0.6.0（内部使用，未打 tag）：新增原生 FLAC 无损播放。解码器位于 `framework/middleware/flac/`，无动态内存、无浮点，参考 FFmpeg 的 FLAC 解码器实现并按 LGPL-2.1+ 分发；支持 16-bit、单/双声道、采样率 32/44.1/48kHz、块长不超过 4608，24-bit 源降到 16-bit 输出，单声道展开为立体声，超出范围的文件在取元数据阶段拒绝并记录日志。`audio_dec_flac.c` 负责容器解析（STREAMINFO 与 VORBIS_COMMENT，取时长、标题、艺术家、专辑）、按 8KB 分块输出以及按 PCM 帧索引的采样级定位；解码缓冲一次性从 RTOS 堆申请（约 38~41KB，含输出 staging），与 MP3/WAV 解码器互斥，堆峰值不会叠加。`audio_codec.h` 增加 `AUDIO_FORMAT_FLAC`，`audio_svc` 注册该解码器，播放器按 `.flac` 扩展名识别。保留 v0.5.0 的内存布局与全部既有功能。已知问题：44.1kHz 高码率文件播放时存在间歇卡顿，尚未定位；96kHz、24-bit 源、长时间连续播放与快速定位仍需实板验收。本版为内部版本，未生成正式升级包；完整验收范围见[音乐播放器说明](<docs/开发资料/音乐播放器.md>)。

## 计划接入能力

CDC、MSC 与看门狗已接入，任务监督作为可选能力保留。

- 看门狗：要求 Option Bytes 使用软件启动模式（`IWDG_SW=1`），不由固件改写。硬件标称约 8 秒，按 LSI 上限查询的保守预算为 5446ms，喂狗任务每 2723ms 续期；实际复位时间受 LSI 偏差影响。无注册时不检测业务任务独立卡死；如后续接入监督，须覆盖合法阻塞和退出生命周期。初始化失败终止正常启动；硬件启动后不可软件停止。未默认设置调试暂停冻结，暂停过久可能复位；启动窗口、复位后 Boot 恢复及实板时序仍需验证。

## 已知限制

- MP3 定位是估算，不是采样级精确；VBRI、缺有效 TOC 的已识别 VBR 等可能不支持定位，未探测到的码率变化可能产生偏差。WAV PCM 定位按帧精确，但仅支持 16-bit PCM。
- WAV 24-bit、8-bit、float、ADPCM 尚未接入；WAV 不解析 LIST/INFO 标签，标题/歌手回退文件名；12kHz、24kHz 采样率仍被当前设备层白名单拒绝。
- FLAC 只支持 16-bit、单/双声道、8～48kHz，输入缓冲按文件声明的最大帧长动态分配，单个会话堆占用超过 42KB 时拒绝并提示；24-bit、多声道、Ogg-FLAC 和变块长暂不支持。FLAC 解码核心采用 LGPL-2.1+，对外分发二进制前需按 [第三方库说明](<docs/开发资料/第三方库说明/FLAC解码器.md>) 处理许可与再链接义务。
- 播放范围“全部歌曲”当前只对顺序播放和目录循环生效；随机与单曲循环仍只在当前文件夹内，随机暂不提供全卡洗牌。
- 完整路径最多 127 字节；UTF-8 中文常占 3 字节，界面字库也不覆盖全部 Unicode。ID3v2 文本探测范围为文件开头 4096 字节，部分复杂帧不处理。
- SYS 电压无法可靠区分充电中/充满/无电池；外部供电和电池电压重叠时可能误判，估算曲线与阈值需实测校准。
- Flash/RAM 余量有限；裁剪宏通过编译不代表尚未接入的 USB 或新外设已具备实现，也不能替代完整链接后的空间检查。
- 当前产品固定 1kHz OS tick，使毫秒周期相位与原生 tick 同步回绕；其他频率须先调整周期接口。DWT 扩展要求固定主频、周期采样间隔严格小于约 51 秒，不支持计数停止的低功耗；异常输出须使用独立有界串口通路，不得依赖普通日志锁或 RTOS tick。实际器件时序和异常输出仍需实板验证。
- 软件 I2C 仅在 ACK 阶段等待 SCL 实际变高，不提供完整的时钟拉伸支持；该等待期间挂起任务调度但仍响应中断，更换器件时需验证时序与音频任务影响。
- 当前没有联网、蓝牙、USB 升级、签名校验和双镜像回滚能力。

## 文档与贡献

- [AI 任务提示词编写指南](<docs/设计规范/05-AI-任务提示词编写指南.md>)：功能需求、修改边界、待确认事项和验收要求的写法，附可复制模板。
- [框架设计](<docs/设计规范/01-框架设计.md>)、[编码规范](<docs/设计规范/02-编码规范.md>)、[日志规范](<docs/设计规范/03-日志规范.md>)、[AI 编码助手约束](<docs/设计规范/04-AI-编码助手约束.md>)、[BSP 设计规范](<docs/设计规范/06-BSP设计规范.md>)。
- 提交问题时请附 MCU/板卡、固件版本、复现步骤、串口日志、音频文件格式及卡信息；区分“静态审查”“主机测试”“完整构建”“实板验证”，未运行就明确写未运行。
- 自有代码按根目录 [MIT 许可证](<LICENSE>)使用。随仓库提供的 HAL、RTOS、Helix、FatFs、WeGui 等第三方组件遵循各自目录中的许可证/版权声明；根许可证不替代第三方授权。再分发或商用前应逐项确认许可证条件并保留来源声明。
