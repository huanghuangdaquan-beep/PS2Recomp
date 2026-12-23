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


# Q4 续问（上轮只给了公式/架构裁决，未交付代码补丁；且自检用例清单在第 2 条截断）

请基于上轮已确认的裁决，补齐可落地代码，全部用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏：

1. **HLSL 补丁**（`src/lib/gs/dx11/shaders/gs_dx11_tex_sample.hlsl`）：按上轮位分解表实现各 PSM 的闭式 swizzle 寻址函数（CT32/CT24/Z32/Z24、CT16/CT16S、T8、T4），替换 `FetchTexelRaw` 现有线性 pitch 寻址；word 索引/字内移位/半字节移位换算与上轮口径一致；保留 `UnpackRgba8/UnpackRgba16`；CLUT 查找走 512 项 R32_UINT 纹理。
2. **C++ 状态补丁**：
   - `gs_dx11_tex_state.h/.cpp`：`BuildDx11TexSampleConstants` 的 tbw 口径（去掉 `max(1,...)` 与仓库 `PageId` 对齐）；CLUT 缓存改走 `GSMem::PixelStorageTraits::Read` 解码（CSM1 块交换 / CSM2 线性），TEXA ta0/ta1/aem 不硬编码；`ComputeDx11ClutPages` 按实际访问页求掩码；新增 `GSDx11TexConfig` 字段（索引纹理 / CSM2 CLUT / 深度图采样默认 OFF，env kill-switch）。
   - 只读镜像 `GSDx11TexReadMirror::SyncPagesFromWritableVram`：脏页∩neededPages 合并连续区间、`CopySubresourceRegion` 增量、只清已拷页；失效口径（Host 写/UploadImage/WriteVram、RT 复用为纹理、TextureFlush、CLUT 变更）。
3. **自检用例**补完第 2 条边界坐标清单（跨块/跨页/非对齐进位）。
4. 注意：CSM 极性请以仓库 `ps2xRuntime` 现有 tex0 解码口径为准复核并在补丁注释标明；若上轮裁决与仓库源码冲突，以源码为准并说明。

所有围栏闭合，函数体完整不省略；保留 CPU 回退。
