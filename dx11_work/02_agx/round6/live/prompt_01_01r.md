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


# 续问（Q1）：上一条回复在"次因（A_Solid 贡献 0 像素，但"处中断，请从断点继续并补齐全部交付

上一条你的回复已给出主因裁决：VS/IA 拓扑错配（`gs_uav_vs.hlsl` 按 SV_VertexID 展开 g_bbox 四角，配合旧 TRIANGLESTRIP Draw(4,0)；后端已改成 TRIANGLELIST + Draw(3,0)，硬件只画了左上直角三角形，右下斜边 x+y=241 被 top-left rule 排除），并提到合批 `BindAndDrawGroup` 只写 first.batch 的隐藏缺陷。请不要重复已给结论，直接继续：

1. 把被中断的"次因"条目补完整：A_Solid 贡献 0 像素的次因具体是什么（边容差/重心 epsilon/bbox 口径差），在什么形状三角形上必现；与主因的边界。
2. 按原问题交付**完整函数级补丁**（这是上一条缺失的部分）：
   - 先回答拓扑错配的修法：VS 展开方式、后端拓扑/顶点数（Draw(3,0) 三角 vs bbox 四角四边形）、C++ `BindAndDrawBatch`/`BindAndDrawGroup` 与 HLSL `gs_uav_vs.hlsl`/`gs_uav_ps.hlsl` 各自怎么改；`BindAndDrawGroup` 合批只写 first.batch 的缺陷一并给出修复落点。
   - 边覆盖/重心口径对齐补丁（像素中心、边容差 epsilon、bbox floor/ceil），与 CPU 后端 `gs_cpu_backend.cpp` 3513–3670 的判定口径逐行对齐。
   - 所有新口径门控开关 **`PS2X_DX11_EDGE_COVERAGE`，默认 0**；关时走现状路径，旧行为零改动；新 config 字段给定义、env 名、默认值与读取落点。
3. 验证口径：`dx11_compare_selfcheck` 开关 0/1 两次运行的预期日志计数（A_Solid diff=0、cpuOnly=0、dxOnly=0、bothSame 对齐 CPU 覆盖数、snapMismatch=0）。
4. 风险防护与不得特化的约束（沿用上一条正文）。

交付格式不变：先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（语言 `cpp`/`h`/`hlsl`）；函数级补丁给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释；代码关键行加中文注释。请一次性输出到结束，不要中途停止。
