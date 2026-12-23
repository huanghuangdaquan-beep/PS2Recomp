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


# Q6 续问（承接 c_de24473e32f11f94）：补全自检文件 + ②③④

上一轮在 `dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp` 的 Case 8（顶点溢出 spillUploads）处截断，围栏未闭合；② UploadFrame/present helper 抽取、③ 冷构建+sccache T0–T3 采样、④ `PS2X_FAST_ITER` 关 LTO 口径尚未交付。请按下面补齐，不要重写已交付的 Case 1–7 逻辑。

1. **先完整重发自检源文件**（`=== FILE: dx11_work/03_impl/smoke/dx11_batcher_v2_selfcheck.cpp ===` 围栏成对），含 Case 8 顶点溢出/spillUploads 校验、main/自检入口、断言判据（颜色 diff=0/65536 口径、合批计数、split/溢出回退计数）、最小设备/后端桩接口与数据构造；不省略 include/常量/注释。
2. **② D9 UploadFrame / present helper 补充抽取**：定位 DX11 帧上传与 present helper（UploadFrame/回拷/呈现缓冲路径）；给完整函数体补丁或抽取清单（函数签名、落点、被谁调用、回退边界）；说明哪些路径走 staging/回拷、哪些直接呈现，避免重复拷贝。
3. **③ 独立目录冷构建 + sccache T0–T3 采样脚本与验收口径**：基于现有 `dev_build_ninja.ps1`，给补全/核对：冷 configure（无缓存）→ T0 全量编译 → T1 改单 cpp → T2 改 runner 头 → T3 再改单 cpp 的 sccache 命中率/重编译耗时采样口径（`--show-stats` 读回、命中/未命中/重编译目标数、Stopwatch 秒数）；给可落盘 pwsh 7 脚本片段（含 `-ZeroStats`/`-DisableSccache` kill-switch、Jobs 建议 4/内存紧 3）与通过/失败判据（命中率、相对基线迭代编译耗时）；不删已有缓存。
4. **④ ReleaseMode.cmake /GL+/LTCG 迭代口径（`PS2X_FAST_ITER`）**：ON 时关 LTO/IPO（去掉 `/GL`/`/LTCG`/INTERPROCEDURAL_OPTIMIZATION），保留 `/O2`/`/Ob2` 等非 LTO 优化；默认 OFF，发布基线不受影响；`/fp:precise` 位精确保留、不改 CPU 基线；给 CMake 完整段补丁与 env/option 读取落点。

约束：新路径默认关；保留手写/CPU 回退；目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化；不预设加速比；收益/风险分别标注。
