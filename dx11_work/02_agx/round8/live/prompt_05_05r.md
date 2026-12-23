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


# Q5 续问（承接 c_34f95a23804f3194）：补全 CopyFfmpegDlls.cmake 与 LGPL/CMake/env 清单

上一轮已交付：运行期 DLL 探针（`ps2_ffmpeg_runtime_probe.{h,cpp}`）、`ps2_ffmpeg_config.cpp`、`GsCaptureHook.{h,cpp}`、MPEG.cpp 零拷贝接点、Audio.cpp SWR 接点、DX11/GLHW/CPU 三后端 Present 挂接；仅 `cmake/CopyFfmpegDlls.cmake` FILE 围栏在清单生成处被截断，LGPL 口径与完整 env 表未收尾。请补全，不要重写已给补丁；新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁，给完整片段，不省略注释。

1. **补全 `cmake/CopyFfmpegDlls.cmake`**：核心 5 库（avcodec/avformat/avutil/swscale/swresample）强校验、附属 LGPL/MIT 依赖 DLL（zlib/openh264 等）GLOB 拷贝、生成 DLL 清单（文件名/版本/许可来源）、缺失时 WARNING + 运行期探针安全降级；不触发链接崩溃。
2. **LGPL 合规口径**：动态链接、不得静态链 GPL 组件、许可声明/NOTICE 放置位置；给出 README/NOTICE 片段建议与 CMake 选项默认值。
3. **CMake 默认选项与 env 开关全集表**：`PS2X_ENABLE_FFMPEG`、`PS2X_IPU_FFMPEG_DECODE/AB_VERIFY`、`PS2X_MPEG_ZERO_COPY`、`PS2X_AUDIO_SWR_RESAMPLE/AB_VERIFY`、`PS2X_RECORD_MP4/RECORD_BITRATE/RECORD_THREADS/SCREENSHOT_DIR` 等，逐项给字段定义、env 名、默认值、读取落点、关/无 FFmpeg 时回退动作。
4. 已实现部分标注「已实现，无需改动」避免重复。

约束：默认关；无 FFmpeg/缺 DLL 安全降级；保留手写/CPU 回退；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定地址/图元/纹理尺寸特化。
