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


# 续问（round10 Q1，承接上一条截断回复）

上一条回复在「Present() 内 `if (vram_)` 块」的 `hwRtResolve_->ResolveAsync(...)` 一行处被截断（最后可见：`const bool ok = useAsyncPull ? hwRtResolve_->ResolveAsync("Present", *vram_) : hw`）。请**从该截断点继续**，不要重述已给结论，不要重开已完成的 1A/1B 落点 1–4e。

请补齐并给完整可编译代码（完整函数体/完整文件，不省略 include 与成员；沿用你上一条的配置字段与开关口径）：

1. 4f Present() 剩余块：`hwRtResolve_`/DSV 脏槽回读分支完整收尾；Present 产出帧前调 `ResolveDepthSlotsIfDirtyLocked()`；失败粘性回退 CPU，不触发整卡 OnDeviceLost。
2. 4g 其余 CPU 读回/接管边界：`ClearFramebuffer`、`ConsumeLocalToHostBytes`、`ReadVram`、`WriteVram`、`SnapshotVram` 各自补 DSV 脏槽回读/失效对齐（完整函数体）。
3. DSV acquire/bind 闭环：在 `OMSetDepthStencilState` 之前按 `zbp/zbw/zpsm/width/height/vramWriteEpoch` 调 `AcquireDsvSlot`，成功则 `OMSetDepthStencilView(dsv, 0)`；失败/粘性回退落 CPU；格式探测 D24S8/D32_FLOAT；槽复用/LRU/失效口径对齐现有 `InvalidateVramCache`。
4. zDiff=286 根因修正：按你上一条裁决（dsTwoSum/dsTwoProd 缺 `precise` 致 FXC 消元退化、`DsToUint32` 钳位 2^32 误判、边覆盖截断）给出 HLSL `gs_uav_ps.hlsl`/`gs_uav_common.hlsl` 对应完整补丁（含 `precise` 限定符、钳位常量、zOld 读取/掩码极性、边覆盖口径）。
5. F_ZWrite edgeDiff=506 根因修正：补齐边覆盖全 bbox / `w<0` 丢弃与 CPU `v2` 基准 `denom/winding/kEdgeEpsilon=1e-4` 对齐的后端/HLSL 补丁；默认关行为必须与现状一致（fallback=1 diff=0）。
6. 比较夹具 `=== FILE: ps2xRuntime/tests/gs_dx11_q5_compare_test.cpp ===` 完整落位版：include 按 HEAD PRIVATE 目录（`include/` + `src/lib/gs/dx11`）；覆盖 I_Z32、F_ZWrite、Z24 1:1、Z32 有损事实、ZMSK 极性、GEQUAL/GREATER 禁用、默认关回归；断言与预期数字写明（不臆造 PASS；未达标标待真机复测）。
7. 自检断言、编译命令、默认关回归口径。

注意：围栏必须成对闭合；每个完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁给完整函数体。
