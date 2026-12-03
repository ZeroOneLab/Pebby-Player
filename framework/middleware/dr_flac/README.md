# dr_flac

本目录提供播放器当前使用的 FLAC 解码核心。项目选择上游提供的 **MIT No Attribution（MIT-0）** 许可，全文见 `LICENSE`；`dr_flac.h` 中的原始双许可声明完整保留。旧 LGPL 核心已移出当前源码与 Keil 编译列表。

## 固定源码

- 上游：`mackron/dr_libs`，`dr_flac.h`，David Reid。
- 获取地址：`https://raw.githubusercontent.com/mackron/dr_libs/master/dr_flac.h`
- 获取日期：2026-11-10。
- 源码头部版本：`dr_flac - v0.13.5 - TBD`。这是经过本工程验证的快照，不将其表述为正式发布版。
- 上游原始 SHA256：`3f010d3142a5b9df80a0bd8b325de54317468b1aff85abb257c86dbfefe9bd2a`。
- 当前补丁后 SHA256：`886395c1320958dd65dd5c227e624ed6c233da3b7ffb6628f4673e48c3911665`。
- 上述 SHA256 按 LF 换行源码计算。
- 本地补丁：为 `drflac__clz()` 增加可选 `DRFLAC_CLZ` 钩子，由 AC5 实现单元绑定 `__clz()`；CRC、掩码、前导零和固定预测系数等不变查找表加 `const`；移除无效元数据分支中 `return` 后不可达的 `break`，消除 AC5 警告。当前整机链接减少 984B 静态 RAM，Rice 读取路径的反汇编确认使用硬件 CLZ。升级时保留或重新评估这些补丁，并重新验证。

## 工程配置

`dr_flac_impl.c` 是唯一实现单元；调用方统一包含 `dr_flac_config.h`，保持结构体布局一致。配置为 512B 读取缓存，关闭 stdio、Ogg、SIMD，保留 CRC。默认 C 堆分配已禁用，适配层必须提供 RTOS 分配回调。

产品适配位于 `framework/services/audio/audio_dec_flac.c`：

- Native FLAC，16/24-bit 源，单/双声道，8/11.025/16/22.05/32/44.1/48kHz，STREAMINFO 最大块长 16～4608，已知总采样数。通过 `drflac_read_pcm_frames_s16()` 统一输出 16-bit PCM，24-bit 丢弃低 8 位，保留源采样率；元数据仍报告源位深。
- 提取阶段将位深、采样率、声道、块长和缺少采样总数的拒绝详情传给音频服务；界面显示已识别的具体原因。
- 先用 256B 小缓冲读取 TITLE/ARTIST/ALBUM；向 dr_flac 提供“末尾 STREAMINFO + 原始音频数据”的虚拟数据源。所有 seektable、封面及其他元数据均不进入解码器分配，定位通过 dr_flac 的搜索实现。
- PCM 双缓冲按流选择：双声道声明块长 4097～4608 时每块 1536 帧（6KiB），其余每块最多 2048 帧（8KiB）；采样率低于 16kHz 时改为 1024 帧。单声道原地扩成双声道。
- 16/24-bit 固定块长可等分为至少 512 帧分片时，统一使用两块 PCM FIFO：4096 块分成 2×2048，4608 双声道块分成 3×1536。工程扩展 `pebby_drflac_prefetch_frame()` 只解码到核心已有的 int32 存储，不消费采样、不改写 PCM；服务先预解码，再等待最老的输出缓冲释放，最后搬运当前块的 PCM。DMA 完成 ISR 接续已经排队的下一块。可变块长及不能等分的流在输出可写后直接解码，仍使用同一个 DMA 队列；排队能力独立于输入预读缓存。
- 堆余量足够时，24-bit 流会分配 2 KiB 顺序预读缓存，按物理文件扇区边界读取。其余情况使用核心的 512 B 读取缓存。两者保留源位深元数据，统一输出 16-bit。44.1 kHz 下，4096/4608 双声道流的两块排队预算分别约 92.88/69.66 ms，48 kHz 下分别约 85.33/64 ms。低采样率下两块最长 256 ms，输出等待上限为 400 ms。
- 只允许打开时的一次核心分配；会话合计上限 52KiB（含 PCM、上下文、heap_4 开销），每次申请后仍须保留至少 2KiB 系统空闲堆。超出声明块长而要求扩容的帧会结束播放。
- 音频解码任务栈为 512 个 32 位字（2 KiB），由 `APP_OS_HEAP_BYTES` 配置的 FreeRTOS 堆分配，目前堆容量为 70,528 B。整机链接 RAM 以 Keil map 为准，实际空闲堆以设备日志为准。
- 打开时记录会话堆、系统空闲堆、PCM 帧数及预解码是否可用。结束时的 `max decode/read` 为提前解码与 PCM 搬运的耗时之和，不含等 PCM 释放的时间；`I/O` 为对应调用的读取耗时。启用内部预解码时 `window` 是两块 PCM 的名义预算，`late` 不等于断流数。I2S 的 `queued DMA gaps` 统计队列耗尽后又提交 PCM 的次数，正常 EOF 和 drain 不计；`max gap` 精度为毫秒，不包含 ISR 接续的微小间隙。需实板观察这些日志及任务栈高水位。

完整工程可用 Keil AC5 重建。各格式的 SD/DMA 连续播放表现以 84 MHz 实机验证为准。
