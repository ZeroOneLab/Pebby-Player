# FLAC 解码器（framework/middleware/flac）

PEBBY Player 的 FLAC 位流解码核心：只做"FLAC 帧 → 16-bit 立体声 PCM"，
不涉及文件、FatFs、元数据或播放调度。容器解析、分块输出和定位在
`framework/services/audio/audio_dec_flac.c` 里。

## 文件

| 文件 | 说明 |
| --- | --- |
| `flac_dec.h` | 对外接口、流参数与帧信息结构 |
| `flac_dec.c` | 位读取、CRC8、帧头、子帧（恒定/原样/固定预测/LPC）、Rice 残差、声道还原 |
| `README.md` | 本文 |

## 支持范围

- 16-bit，单声道或双声道（侧声道 17-bit 也支持）；
- 块长 16～4608（`FLAC_MAX_BLOCK`），覆盖 44.1kHz 的 4096 与 48kHz 的 4608；
- 采样率 8k～192k（位流层不限制，产品层只放行 8k～48k）；
- 四种声道分配：独立、left-side、right-side、mid-side；
- 子帧类型：CONSTANT、VERBATIM、FIXED(0..4)、LPC(1..32)，Rice 分区（method 0/1，含 escape、wasted bits）；
- 帧头 CRC8 校验；帧尾 CRC16 只跳过，不校验。

不支持：24/32-bit 采样、多声道（>2）、Ogg-FLAC、变块长流（帧头采样号可解，但产品层不启用）。

## 内存约定（重要）

`flac_frame_decode()` 只需要一块 `4 * max_frames` 字节的 PCM 缓冲，不需要额外的
通道缓冲：

- 解码通道 0 时，把它写进 `pcm[bs .. 2bs)` 这段 int16 空间；
- 解码通道 1 时逐样本取出通道 0、做声道还原，再写回 `pcm[2i .. 2i+1]`；
- 因为写入位置 `2i` 永远小于等于已消费的通道 0 下标，原地转换是安全的；
- 单声道时再把 `pcm[bs+i]` 复制成双声道。

`ch0_hi` 是 `max_frames/8` 字节的高位位图，只有 right-side 帧会用到（通道 0 是
17-bit 的 side）。

## 许可

本实现按 **GNU LGPL-2.1 或更高版本** 分发，算法与结构参考了 FFmpeg 的 FLAC
解码器（Alex Beregszaszi / Michael Niedermayer，LGPL-2.1+）与 FLAC 格式规范，
并与 `USB-OTG/FLAC` 参考工程做了逐样本交叉验证。使用、修改和再分发请遵守
LGPL-2.1+ 的条款；上游许可全文见 <https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html>。
对外分发固件二进制前请阅读 `docs/开发资料/第三方库说明/FLAC解码器.md`。

本软件不提供任何担保。
