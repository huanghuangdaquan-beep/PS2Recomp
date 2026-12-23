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


# 续问（round10 Q2，承接上一条截断回复）

上一条回复在 ① MPEG.cpp 零拷贝池补丁的代码块内被截断（最后可见：`PS2_IF_AGRESSIVE_LOGS({ std::cerr << "[MPEG:feed] inSize=" << size << " parsed=" << totalParsed << "`）。请**从该截断点继续**，不要重述已给的落点/配置口径。

请补齐并给完整可编译代码（完整函数体/完整文件，围栏成对闭合；不省略 include/成员；新路径默认 0，env 名+字段+默认值+读取落点齐全；保留旧路径/手写混音回退）：

1. **续完 ① MPEG.cpp 零拷贝池最小子集**：从截断的 feed 函数继续；帧获取/回收/帧序（解码序 vs 显示序）/清池/异常路径；申请失败或池不可用回退旧路径（每帧 rgba vector resize）；`PS2X_MPEG_ZERO_COPY` 默认 0；帧池容量与内存上限（12GB UMA）。补齐 MPEG.cpp 其余函数级补丁与必要的池接入文件（`ps2_mpeg_frame_pool` 头/实现如需调整给完整片段）。

2. **② 音频混音/输出点挂 swresample 完整补丁**：挂接点 `ps2_audio_stream.cpp` Spu2AudioOutput::submit / `onAudioPcmS16` 现有混音与输出点（完整函数体）；源/目标采样率、声道布局、样本格式（S16/FLT）、frame 计数与缓冲；重采样前/后混音顺序；`PS2X_AUDIO_SWR_RESAMPLE` 默认 0；AB 对照 `PS2X_AUDIO_SWR_AB_VERIFY`（默认 0）对 swresample 与手写路径输出做样本级/容差对照并记录偏差，超阈值回退手写；同率同声道直通 no-op 口径。

3. **③ 缺 DLL 实机降级验证（不改/不删真实 DLL）**：env 隔离指向空目录（`PS2X_FFMPEG_DIR`、`PS2X_FFMPEG_DISABLE`、PATH 隔离）；给 `ps2_ffmpeg_config` 改造补丁（探针路径解析、强制缺失判定、开关自动关闭与日志口径）；预期：任一库缺失时 ipuFfmpegDecode/audioSwrResample/recordEnabled/mpegZeroCopy 对应开关自动关闭、recordThreads 钳 2、截图 PNG/BMP 魔数自检、回退 CPU/无 FFmpeg 路径；离线自检在空目录隔离下的复现步骤与断言；说明 `CopyFfmpegDlls.cmake` 与权威版变量名不兼容的最小处置（不破坏 HEAD POST_BUILD 拷贝）。

4. **④ capture/recorder 现状复核**：三后端 capture hook 与 recorder submit 时机、截图参数是否需要补；需要则给最小补丁（submit 帧边界、pts/帧序、截图尺寸/格式），不需要则说明现有口径为何足够。

5. 自检断言、编译/运行命令、预期开关状态与日志字段；未达标标待真机复测，不臆造 PASS。
