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


# 续问（Q7）：上一条回复在 D8 AVX2 独立编译单元内 `BlendLinearRgba8Span32Avx2(...)` 函数签名处中断（AVX2 内核未完），D9 UploadFrame 复核整节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- D8 结论与裁决（独立 TU per-file `/arch:AVX2`、探针 + `PS2X_CPU_AVX2_KERNEL` 默认 0 + `PS2X_CPU_AVX2` 强制关、函数指针分派、未命中标量回退）；独立编译单元 `gs_cpu_opt_avx2.cpp` 起头（部分 span fill/混合 AVX2 实现已给，`BlendLinearRgba8Span32Avx2` 未完）。

请补齐以下内容，不省略 include/成员/常量/注释：

1. **续完 D8 AVX2 编译单元**：从 `BlendLinearRgba8Span32Avx2` 继续；补齐 CMake 片段（`set_source_files_properties(gs_cpu_opt_avx2.cpp PROPERTIES COMPILE_OPTIONS ...)`，MSVC `/arch:AVX2` / GCC/Clang `-mavx2`，与 `ps2_runtime` target、ReleaseMode.cmake 口径兼容，不引入全局架构开关、不用 `-march=native`）；运行时分派表与探针分派点（指出 `gs_cpu_backend.cpp` 候选函数与行号区间）；每个 AVX2 函数配套标量对照实现；明确 CLIP 标志、vi/q/r 状态不在 AVX2 内更新、不支持即回退标量；A/B 逐位/误差对照与 i3-4170 单函数耗时采样口径（不预设加速比）。
2. **② D9 UploadFrame 复核（整节）**：
   - `smode2_bq`/SMODE2 显示寄存器真实偏移：现状读 0x40 是否确为 SYNCH1；SMODE2 字段（INT/FFMD/DPMODE/宽高相关位）正确偏移与读取片段；若现状读取位置错误，给最小修复补丁（标明落点行号）。
   - 窄宽度帧上传：行 pitch 与清零边界计算；scratch/uploadBuffer 尺寸不足、非满高、alpha 通道处理；列 4 处漏项与用例矩阵（满宽高↔窄帧、帧源 preferredSource/contextFrames 切换、非满高、scratch 不足、alpha）。
   - latch 帧与显示源 FBP 切换：`s_lastDisplayFbp`/`s_lastSourceFbp`/`usedPreferredDisplaySource` 在双缓冲交替场下是否会用错帧；最小修复片段与离线 smoke harness 设计。
   - 诊断开关 `PS2X_PRESENT_UPLOAD_DEBUG=1` 仅诊断；正确性修正本身不设关。

交付格式不变：完整文件 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`/`cmake`）；函数级补丁标明落点与完整函数体；新 AVX2 路径默认关，未探测到 AVX2 的机器必须走标量且不 SIGILL；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
