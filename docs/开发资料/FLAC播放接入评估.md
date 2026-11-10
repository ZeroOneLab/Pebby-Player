# FLAC 播放接入评估

> 历史资料：本文记录旧 LGPL 核心接入时的评估与实现，内存和定位描述不代表当前固件。v0.6.3 已改用 dr_flac；现行配置与验证结果见 [FLAC 解码器说明](<第三方库说明/FLAC解码器.md>)。

> 结论先行：**技术上可行，工作量中等，真正的约束是 RAM 而不是 CPU 和 Flash。**
> 参考工程 `USB-OTG/FLAC` 的解码核心可以复用，但它的内存模型是给 192KB RAM 的 F407 写的（静态 88.1KB），
> 必须改造成约 32KB 才能在 F401RE 上和现有固件共存；直接照搬一定链接失败。
>
> 本文其余部分是评估与设计取舍；**v1 已经按第 10 节的结论落地**，代码与验证情况见那一节。

---

## 0. 实施结果（v1）

| 项 | 结果 |
| --- | --- |
| 解码核心 | `framework/middleware/flac/flac_dec.c`，2.8KB 代码 + 56B RO（armcc `-Ospace`） |
| 上层封装 | `framework/services/audio/audio_dec_flac.c`，3.1KB 代码 |
| 静态 RAM 增量 | 32B（输入缓冲改走堆，见下） |
| 播放期堆占用 | 约 38～41KB，**一次 malloc**：输入（按 STREAMINFO 最大帧长，常见 4~14KB）+ 4×块长（4096→16KB，4608→18KB）+ 8KB staging + 上下文 |
| 音频任务栈 | 320 → 448 字 |
| 支持范围 | 16-bit、单/双声道、8k～48k、blocksize ≤4608、单会话堆占用 ≤42KB |

**为什么最终没有用"静态 8KB 输入缓冲"**：含 USB 的构建静态 RW+ZI 已到 87.9KB
（`cdc_only` map），链接后只剩约 10KB，再放 12KB 一定会溢出；8KB 又会让一部分
音乐帧（峰值 8～12KB）被拒绝。改为和块缓冲一起从堆申请，总量 40KB 仍在 MP3 会话
释放出的约 46KB 之内，静态 RAM 不动。

**已验证**（主机侧：armcc 编译目标代码 + Unicorn 执行，参考 PCM 来自 libsndfile 与手工构造的帧）：

- 12 个样本逐样本一致：44.1/48kHz、单/双声道、8kHz、blocksize 256/1024/1152/1234/2048/4096/4608、
  四种声道分配、CONSTANT/VERBATIM/FIXED/LPC、wasted bits、VORBIS_COMMENT 中文标签、SEEKTABLE/PADDING 跳过；
- 走完整 `audio_codec_ops`（probe → extract_info → init → decode_frame → seek → deinit）：
  1 秒处定位后输出与参考一致，时长/采样率/声道/码率与文件一致；
- 单帧超过 12KB 的白噪声样本按预期返回 `ERR_NOT_SUPPORT`。

**未验证**：Keil 全工程构建（本机 UV4 批处理返回 3，沙箱内没跑通）、实板播放、
长播、切歌、定位压测、`free`/`ps` 实测。这些必须在实板补做。

---

## 1. 现状资源盘点

### 1.1 SRAM（96KiB = 98,304B）

| 项 | 数值 | 来源 |
| --- | --- | --- |
| 静态 RW+ZI（v0.5.0 发布配置） | 83,496B | README |
| 静态 RW+ZI（`build/output/msc_profiles/usb_off` map，2026-10-24） | 84,320B（`RW_IRAM1` 0x14960 / Max 0x18000） | Project.map |
| 链接后剩余 SRAM | 13,984～14,808B | map / README |
| RTOS 堆预算 | 56KiB（57,344B） | `app_config.h` `APP_OS_HEAP_BYTES` |

### 1.2 你贴的 MP3 播放现场

- `free`：heap 56.0K，used 49.3K，free 6.7K，**min_free 5.7K**，88%。
- `ps`：`audio_svc` 33.4% CPU，`app_ui` 21.9%，IDLE 43.4%——MP3 解码约占单核三分之一。

把 49.3K 拆开看，播放期真正的"大件"是：

| 占用 | 估算 | 说明 |
| --- | --- | --- |
| `mp3_ctx_t` | ≈13.3KB | 输入缓冲 4KB + PCM 双缓冲 2×4.5KB + 少量状态 |
| Helix 内部缓冲 | ≈27KB | `AllocateBuffers()` 里 8 次 `malloc`：IMDCT 11.6KB + Subband 8.7KB + Huffman 4.6KB + 其余约 2KB |
| 各任务栈 + FatFs 对象 + 日志 + 其他 | ≈9KB | 常驻，与格式无关 |

**关键推论**：MP3 会话结束后这 ≈40KB 会还回堆。播放 FLAC 时理论上可用
`6.7K（现有空闲）+ 40K（MP3 释放）≈ 46KB`，但这是"总量"，能否拿到**足够的连续块**取决于 heap_4 合并情况，必须实测。

> 也就是说：FLAC 解码器需要塞进 46KB 以内；建议按 32KB 以内设计，给碎片和后续功能留余量。

### 1.3 Flash

App 区 448KiB，当前 `Total ROM Size` 249.2KiB，`ER_IROM1` 只用了 0x3DFB4 / 0x6FFF0。
**约 149KiB 空闲**，FLAC 解码器 10～14KiB 指令完全放得下，Flash 不是问题。

---

## 2. 参考工程评估（`C:\Users\ww\Downloads\USB-OTG\USB-OTG\FLAC`）

### 2.1 组成

| 文件 | 大小 | 来源 / 许可 |
| --- | --- | --- |
| `flacdecoder.c/.h` | 8.3K + 1.7K | FFmpeg 派生（Alex Beregszaszi），**LGPL-2.1+** |
| `subframe_decoders.c/.h` | 5.9K + 1.1K | 同上，LGPL |
| `bitstreamf.c/.h` | 3.8K + 5.1K | FFmpeg 位读取（Fabrice Bellard / Michael Niedermayer），LGPL |
| `golomb.c/.h` | 1.5K + 2.9K | FFmpeg Rice 解码，LGPL |
| `crc8.c/.h` | 2.8K + 1K | LGPL |
| `flacplay.c/.h` | 8.3K + 1K | TRAXMOD（**GPL-2.0**）+ Sharpufo（**仅限非商业**） |
| `inttypes.h` | 2.9K | 兼容用 |

**许可结论：只有解码核心（LGPL-2.1+）能碰；`flacplay.c` 不能复制进本仓库**（GPL/非商业条款与 MIT 冲突）。
LGPL 静态链接进固件时，需要在仓库里保留完整许可与来源声明，并保证"可重新链接"（源码 + 构建脚本即可满足内部使用，对外分发二进制时要单独评估）。建议放在 `framework/middleware/flac/`，并在 `docs/开发资料/第三方库说明/` 里登记。

### 2.2 能力覆盖（读代码确认）

已实现：STREAMINFO 解析、CONSTANT/VERBATIM/FIXED(0-4)/LPC(1-32)、Rice 分区（method 0/1，含 escape）、
wasted bits、四声道分配（independent / left-side / right-side / mid-side）、帧头 CRC8。
不依赖浮点、不依赖 malloc、纯 C，AC5 可以编译。

### 2.3 不能直接用的地方（按严重程度）

1. **内存模型为 F407 设计**：
   `filebuf[MAX_FRAMESIZE=15KB]` + `decoded[2*4680] int32`（37.4KB）+ `PCM_buf0/1[2*4680] short`（各 18.7KB）
   = **静态 90,240B（88.1KB）**，是本机全部空闲 SRAM 的 6 倍多。
2. **`int coeffs[2048]` 是 8KB 栈上数组**（`subframe_decoders.c`），LPC 阶实际上限 32，应为 `coeffs[32]`。
   当前 `audio_svc` 任务栈只有 320 字（1.28KB），不改必炸。
3. **24-bit 是坏的**：内部按 int32 解，但拷到 `PCM_buf` 时直接截断成 int16（`PCM_buf1[k] = decoded[k]`），
   24-bit 源会变成噪声；同时它也不支持单声道以外的声道数。
4. **没有 seek、没有标签、没有时长之外的元信息**：只认 STREAMINFO，VORBIS_COMMENT 完全没解析；
   SEEKTABLE 只是被跳过（读了就丢），没有建立索引。
5. **健壮性缺口**：`bitrate` 计算可能除以 0；帧头校验失败直接返回负值，没有重同步；
   没有校验 blocksize ≤ 缓冲；`init_get_bits` 要求缓冲区尾部有 4 字节 padding，否则可能越界读 1 个字。
6. **性能未优化**：`get_bits`/`get_sbits` 是跨文件函数调用，每样本至少一次；Rice 解码含逐 bit 循环。
   能用，但不是"能长时间稳定跑"的水平。

---

## 3. 与本项目框架的接入点（改动面很小）

现有 `audio_codec_ops_t` 已经把格式差异隔离干净了，FLAC 只需要实现 6 个回调：

| 位置 | 改动 |
| --- | --- |
| `framework/services/audio/audio_codec.h` | `AUDIO_FORMAT_FLAC = 4` |
| `framework/services/audio/audio_svc.c` | `extern flac_codec_ops` + `s_registry[]` 一行 |
| 新增 `framework/services/audio/audio_dec_flac.c` | probe / extract_info / init / decode_frame / deinit / seek |
| 新增 `framework/middleware/flac/*` | 解码核心（LGPL，保留原文件头） |
| `application/app_player/app_player.c` | `formats[]` 加 `{"flac", AUDIO_FORMAT_FLAC}`（浏览器过滤和播放判断共用） |
| `board/MDK-ARM/Project.uvprojx` | 新源文件登记（`framework/services/audio` 组 + 新组） |
| 文档 | README「已知限制」、`音乐播放器.md` 测试清单、第三方库说明 |

**不需要改**：UI（播放页只显示时长/码率/采样率）、歌词、频谱、播放范围、定时停止、累计时长——
它们都吃统一后的 16-bit 立体声 PCM，格式无关。现在 `.flac` 文件连浏览器都不显示、下一曲也会跳过，
唯一的原因就是 `player_format()` 里没有这个扩展名（`app_player.c:128`），加上一行即可。

---

## 4. 关键设计取舍

### 4.1 内存预算（推荐方案）

| 缓冲 | 尺寸 | 说明 |
| --- | --- | --- |
| 输入帧缓冲 | 8KB（**建议放静态区**） | 需 ≥ `STREAMINFO.max_framesize` + 4B padding；超出的文件拒绝并提示 |
| 块缓冲 | 16KB | 4096 帧 × 2ch × 16bit；`max_blocksize` 4608 的文件按 18KB 申请 |
| 输出 staging | 8KB | 最后一次 DMA 从这里取（见 4.2） |
| 解码上下文 | <1KB | 帧头、Rice 分区态、LPC 历史、帧号 |
| **合计** | **≈32.5KB** | 静态 8KB + 堆 24KB |

放静态区的好处：正好用掉链接后空着的 13.9KB，避免堆碎片导致"有时候能播有时候不能播"。
代价：链接余量从 13.9KB 降到约 5.8KB，后续再加静态大件就没空间了。

### 4.2 输出流水（这是最容易翻车的地方）

`audio_svc` 的模型是"`decode_frame` 返回一段 PCM → `audio_dev_write` 阻塞到上一段 DMA 完成后启动下一段"。
一个 FLAC 帧是 4096 个采样（44.1kHz 下 93ms），一次 DMA 发 16KB 会让块缓冲被占用整整 93ms，
期间无法解下一帧，所以必须**按小块喂**：

```
解整块到块缓冲并就地交织（约 15-25ms）
  → 依次写 8KB DMA（每块 46ms）
  → 最后一块先拷到 staging 再启动 DMA
  → 写最后一块返回后立刻解下一块：此时 staging 里还有 46ms 在播，块缓冲已经不被 DMA 占用
```

要点：
- **最后一块必须拷贝到 staging**，否则下一帧解码会覆盖正在被 DMA 读的块缓冲，表现为周期性爆音。
- 解码预算 = 最后一块的播放时长。8KB 块 = 46ms，按 25% CPU 估算 4096 帧约 23ms，约 2 倍余量；
  若用 4KB 块（23ms）就只有 1 倍，抖动一下就会断音。
- 分块不要太小：暂停/停止要等当前 DMA 排空，8KB 的停止延迟约 46ms，与 MP3 单帧（26ms）同一量级。
- `double_buffered = 1`（和 WAV 一致），服务不会在解码前 `drain`，上面这套顺序才成立。
- 23ms/46ms 都是**估算**，实板要用 `ps` 复测 FLAC 的 cpu%。

### 4.3 定位

FLAC 反而比 MP3 好做：
- `STREAMINFO` 有 `total_samples`，时长精确，进度条/歌词不会漂。
- 帧头里带帧号（固定块长）或采样号（变块长，UTF-8 编码），扫到同步字后解一帧就能算出**精确位置**。
- 策略：按 `目标ms/total_ms × 文件字节数` 估算偏移 → 向前找 `0xFFF8..0xFFFB` → 校验 CRC8 →
  解帧头取帧号 → 必要时前后微调。可以做到"帧级精确"，比 MP3 的近似定位更好。
- 注意 `SEEKTABLE` 可以直接忽略（参考工程也是这么干的），不要为它增加复杂度。

### 4.4 格式子集建议

| 项 | v1 建议 | 理由 |
| --- | --- | --- |
| 位宽 | 仅 16-bit（24-bit 明确报错，见 4.5） | 输出链路本来就只吃 16-bit；24-bit 需要 int32 块缓冲，多 16KB |
| 声道 | 1 / 2 | 单声道复制成双声道，和 WAV 一样的做法 |
| 采样率 | 8k～96k（12k/24k 设备层本来就拒绝） | ES8388 + I2S 分频表已覆盖 |
| blocksize | ≤4096（4608 允许，再大拒绝） | 内存 |
| max_framesize | ≤8KB | 输入缓冲 |
| 变块长 / 32-bit / 多声道 / Ogg-FLAC | 不支持，明确报错 | 极少数文件 |

对不支持的文件要给出明确提示（现在 `app_player` 只会报"不支持"，可以加一条日志带具体原因）。

### 4.5 24-bit 与 right-side 的坑

`right-side` 帧里通道 0 是 `side = L - R`，需要 **17 bit**，直接存 int16 会溢出成噪声。三种处理：

| 做法 | 内存 | 精度 | 复杂度 |
| --- | --- | --- | --- |
| (a) 通道 0 一律 int32 | 块缓冲 32KB（int32 通道 0 + 16KB 输出） | 精确 | 低 |
| (b) int16 + 512B 高位位图 | 块缓冲 16KB | 精确 | 中（热路径多一次位操作） |
| (c) side 整体右移 1 位存 int16 | 块缓冲 16KB | 误差 ≤1 LSB（约 -96dBFS） | 低 |

**v1 建议 (b)**；(c) 只在"完全不想碰位图"时用；(a) 留给 24-bit 源：
24-bit 的通道 0 本来就要 int32，块缓冲会变成 32KB + 8KB staging + 8KB 输入 = 48KB，**超过 46KB 可用量，v2 再说**。

**结论：v1 只做 16-bit**，遇到 24-bit 文件明确报"暂不支持 24-bit FLAC"，不要静默降位——降位在不同文件上表现不一致，用户会以为是 bug。

---

## 5. 方案对比

| | A. 移植参考解码核心 + 改造（推荐） | B. 按规范自研 | C. dr_flac（单文件，public domain） |
| --- | --- | --- | --- |
| RAM | 32KB（可裁剪） | 16～20KB | 约 40KB（内部固定 int32 帧缓冲，不可裁剪） |
| Flash | +10～14KB | +8～12KB | +25～35KB |
| 工期 | 7～10 人日 | 15～20 人日 | 4～6 人日 |
| 许可 | LGPL-2.1，需登记 | 干净 | 干净 |
| 正确性风险 | 中（要自己补 seek/标签/边界） | 高（自己写） | 低（成熟） |
| 内存可裁剪性 | 高 | 最高 | 无 |

C 的 40KB 虽然勉强能放进 46KB 的可用量，但余量只剩 6KB，且它一次吐整帧 int32 PCM、内部缓冲大小不可调，
和我们"8KB 分块喂 DMA"的模型对不上，排除；B 工期太长且没有收益；**A 是当前最均衡的路线**。

---

## 6. 风险清单

| 风险 | 影响 | 应对 |
| --- | --- | --- |
| 堆碎片导致大块 malloc 失败 | 某些机器/状态播不了 FLAC | 输入缓冲走静态区；块缓冲一次性申请、失败即报错并回退 |
| 解码慢于出块节奏 | 周期性爆音 | 最后一块放大到 8KB；必要时把 `get_bits` 内联、开 `-O2`/`-Otime` |
| `right-side` / 24-bit / 单声道边界 | 花音、噪声、崩溃 | 按 4.4 明确拒绝或按 4.5 处理，并用 `flac -0..-8` 生成样本覆盖 |
| 栈溢出 | 随机 HardFault | 去掉 `coeffs[2048]`；任务栈提到 384～448 字；看高水位 |
| 长播（>1 小时） | 漂移/内存泄漏/卡死 | 连续播放 + 反复快进快退 + 切歌压测 |
| 坏帧/截断文件 | 死循环 | 帧错误计数上限 + 重同步（参考 MP3 的 `MP3_MAX_DECODE_ERRORS`） |
| LGPL 合规 | 分发风险 | 保留文件头、LICENSE、第三方库说明；对外发二进制前单独评估 |

---

## 7. 验证清单（实板）

1. `flac -0/-5/-8 -b 1152/4096/4608` 生成的 16bit/44.1k 立体声；`-b 4608` 的 48k。
2. 单声道、24bit（v1 应明确报不支持）、96k、8k 极值。
3. 带 VORBIS_COMMENT 中文标签、带 PICTURE、带 ID3v2 前缀、带 SEEKTABLE 的文件。
4. 播放中左右长按快进/快退、暂停、切歌、退出播放页、熄屏、定时停止。
5. `free` 最小剩余、`ps` 的 FLAC cpu%、任务栈高水位；连续播放 ≥1 小时。
6. 拔卡/坏卡/半截文件；与 WAV、MP3 交替播放（验证堆是否归还干净）。

---

## 8. 工作量拆分

| 项 | 人日 |
| --- | --- |
| 解码核心移植 + 内存改造（去静态数组、去栈大数组、平面化、边界检查） | 2.5～3.5 |
| 容器解析：probe / STREAMINFO / VORBIS_COMMENT / 时长 / 数据偏移 | 1 |
| `audio_dec_flac.c` 封装 + 分块输出 + 双缓冲时序 | 1.5 |
| seek（估偏移 + 同步 + 帧号校验） | 1 |
| Keil 工程、文档、回归 | 0.5 |
| 实板调优（内存/栈/卡顿/长播） | 1～2 |
| **合计** | **7.5～10** |

---

## 9. 本版确认的取舍

1. **许可**：接受 LGPL-2.1+ 的解码核心，保留文件头与来源声明，登记到
   [第三方库说明](<第三方库说明/FLAC解码器.md>)。对外发二进制前需再确认再链接义务。
2. **位宽**：只做 16-bit；24-bit 在 `extract_info` 明确返回 `ERR_NOT_SUPPORT` 并打日志。
3. **输入缓冲**：原计划静态 8KB，实测静态剩余不足（含 USB 的构建约 10KB），改为和块缓冲
   一起从堆一次申请 12KB，静态 RAM 不动。
4. **采样率**：只保证 8k～48k（复用 ES8388 白名单，12k/24k 本来就被设备层拒绝）。

---

## 10. 实际落地清单

| 位置 | 改动 |
| --- | --- |
| `framework/middleware/flac/flac_dec.c/.h` | 新增解码核心（LGPL-2.1+，2.8KB 代码） |
| `framework/services/audio/audio_dec_flac.c` | 新增 codec 封装（probe/元数据/分块输出/定位） |
| `audio_codec.h` | `AUDIO_FORMAT_FLAC = 4` |
| `audio_svc.c` | 注册表加入 `flac_codec_ops` |
| `app_player.c` | 扩展名表加入 `flac`（浏览器显示、切歌识别） |
| `audio_svc.c` | 音频任务栈 320 → 448 字 |
| `board/MDK-ARM/Project.uvprojx` | 新增 `framework/middleware/flac` 组、`audio_dec_flac.c`、包含路径 |
| 文档 | 本文件、README、音乐播放器说明、第三方库说明 |

