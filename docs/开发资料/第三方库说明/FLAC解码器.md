# FLAC 解码器

## 结论先说

- 产品里 FLAC 的解码核心是 `framework/middleware/flac/`，按 **LGPL-2.1 或更高版本** 发布。
- 仓库根目录的 MIT 许可证 **不覆盖** 这个目录，也不覆盖 `framework/services/audio/audio_dec_flac.c`
  里会调用它的那部分链接结果。再分发固件二进制时要满足 LGPL 的条件。
- 解码器来自公开的 FLAC 格式规范与 FFmpeg 的 FLAC 解码算法（LGPL-2.1+），
  不是从 GPL 工程复制；参考工程里的 `flacplay.c`（TRAXMOD GPL-2.0 / Sharpufo 非商业）
  **没有** 进入本仓库。

## 来源与版本

| 项 | 说明 |
| --- | --- |
| 目录 | `framework/middleware/flac/`（`flac_dec.c` / `flac_dec.h`） |
| 上游算法 | FFmpeg `libavcodec/flacdec.c` 的 FLAC 解码思路（LGPL-2.1+） |
| 交叉验证 | `USB-OTG/FLAC`（FFmpeg 派生解码器）逐样本比对；主机侧另用 libFLAC（soundfile）生成的样本做参考 |
| 版本 | 随 PEBBY Player 源码一起维护，无独立版本号；接口见 `flac_dec.h` |
| 修改 | 重写位读取与子帧输出路径，去掉原工程的大数组与 GPL 外壳，改为 16-bit 原地交织 |

## 许可与合规要点

LGPL-2.1+ 允许在自有程序里使用该库，但再分发（尤其是静态链接进固件）时需要：

1. **保留版权与许可声明**：本目录 `README.md`、源文件头注释；
2. **提供对应源码**：本仓库已经包含完整源码；对外发布二进制时应同时提供该目录源码，
   或书面提供获取方式；
3. **允许重新链接**：LGPL 要求用户能用修改后的库重新生成本程序。本项目用 Keil 工程构建，
   工程文件与源码都在仓库里，修改 `framework/middleware/flac/` 后重新编译即可满足内部使用；
   对外商业分发前建议请法务确认是否需要额外的目标文件或替换机制；
4. **不改变上游许可**：不要把这些文件改成 MIT 或删除文件头。

如果后续要求"全部自有代码"，需要按 FLAC 规范重写解码核心，或改用 public domain 的
`dr_flac`（内存约 40KB，比当前实现多 10KB 左右）。

## 与产品的关系

- 上层封装：`framework/services/audio/audio_dec_flac.c`（MIT，属于项目自有代码）。
- 格式注册：`audio_codec.h` 的 `AUDIO_FORMAT_FLAC`、`audio_svc.c` 的注册表、
  `app_player.c` 的扩展名表。
- 产品限制：16-bit、≤48kHz、单帧 ≤12KB、blocksize ≤4608；24-bit 与多声道明确拒绝。
- 内存：播放时一次性申请约 40KB（12KB 输入 + 4×块长 + 8KB staging），停止后释放。

## 参考

- FLAC 格式规范：<https://xiph.org/flac/format.html>
- LGPL-2.1 全文：<https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html>
- FFmpeg：<https://ffmpeg.org/>
