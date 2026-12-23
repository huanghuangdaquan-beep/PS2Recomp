# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q4 续跑（截断续写，STREAMING 未 COMPLETED）

上一条回复在「MpegFfmpegDecoder 零拷贝接收与回退」补丁中段截断（围栏 3 奇数、正文停在 `// 在 Mpeg`）。请从断点继续，**不要重发已给的总体裁决、MPEG 落点清单表与第 1 段顶部头文件/帧序/性能计数定义**。

## 续写顺序（按 body_04 原要求，完整函数体，围栏闭合）

1. **补完 MPEG 零拷贝帧池补丁**：`MpegFfmpegDecoder::feed/flush/sendPacket/receiveFrames/convertFrame` 完整实现；`MpegPlaybackState` 新增 `zeroCopyPool/frameOrder/rgbaScratch/perf` 成员；`mpegDemuxBackpressured` 4 槽背压判定；`writeRgbaBufferToGuest`/`sceMpegGetPicture`；`sceMpegGetPictureRAW8(xy)` 替换 TODO_NAMED；`Flush/Reset/Delete/IsEnd/IsRefBuffEmpty` 清池与帧序口径。
2. **Audio swresample 挂接**：严格按 HEAD 口径——`Audio.cpp` 仅 libsd RPC/DMA 簿记，**严禁**侵入 sceSdRemote/手写 DSP；重采样封装在已解码/已混音 S16 PCM 输出到宿主设备的重映射边界（`Ps2AudioOutputRemapper::remapMixedPcmS16` 供 `ps2_audio*.cpp` 宿主输出回调调用）；给完整函数级补丁与声道布局/帧计数口径。
3. **三后端 Present 录像/截图挂接**：`GsCaptureHookScope` thread_local 深度守卫，仅最外层 `Present()` 出口提交一次，且在释放后端 `mtx_` 之后调用；步长判别（CPU 后端 640 固定步长 vs GLHW PBO 紧密步长）；DX11/GLHW/CPU 三后端落点。
4. **运行期探针与离线降级**：分库探针（avcodec/avformat/avutil/swscale/swresample）；测试注入钩子（`PS2X_FFMPEG_FORCE_MISSING_DLL` / `setFfmpegRuntimeProbeOverrideForTesting`）；`CopyFfmpegDlls.cmake` GPL 污染库（x264/x265/fdk-aac/postproc）FATAL_ERROR 阻断；缺 DLL 时四挂接点完整降级链路。
5. **开关全集表**：env 名 / 字段 / 默认值 / 作用域（MPEG 零拷贝、Audio 重采样、recorder、截图、探针、perf log 等），默认 0；保留无 FFmpeg 回退。

## 约束

- 目标机 i3-4170（2C4T）+ HD4400；不预设加速比；禁止游戏名/特定地址/图元/纹理尺寸特化；不改 libsd 返回值语义。
- 给代码时用 `=== FILE: <相对仓库路径> ===` 头围栏（如 `ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp`），便于抽取；文件不完整的补丁给完整函数体。
