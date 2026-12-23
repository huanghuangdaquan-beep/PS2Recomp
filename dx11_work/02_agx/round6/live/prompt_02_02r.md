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


# 续问（Q2）：上一条回复在"④ Oracle 与准入现状核对"的 CPU Oracle 清单处中断于 `ps2xRuntime/src/lib/gs/ps2_gs_memory.cpp：GSMem::`（句子未完），请从断点继续并一次性补齐全部交付

上一条你的裁决已给出（不要重复结论，直接补代码）：
- ① CT32 镜像：选上传侧 C++ 经 GSMem 解 swizzle 为行优先 R8G8B8A8_UNORM，采样侧改整数 `g_texTex.Load(int3(tc,0))` + 4-tap `ClampWrap`；开关 `PS2X_DX11_TEX_MIRROR_LAYOUT` 默认 0。
- ② CT16/CT16S/Z32：HLSL 补 `AddrC16Swizzle` / `AddrC16SSwizzle`（64×64 页、16×8 块、2 字节对齐、掩码 0x3FFFFF）与 `AddrZ32Swizzle`（64×32 页、8×8 块、复用 C32 列表、4 字节对齐）；16 位按 32 位字内双半字，`shift=(byteAddr&2u)*8u`，与 `WriteVram16Atomic` 对称；开关 `PS2X_DX11_SWIZZLE_C16`、`PS2X_DX11_SWIZZLE_Z32` 默认 0。
- ③ 自检：拆 `edgeDiff=cpuOnly+dxOnly`、`colorDiff=bothDiffColor`、`firstColorDiff`，补 CT16/CT16S/Z32 用例。
- ④ 准入：M1Uav 当前放行 CT16/CT16S 颜色目标，但 C16 开关关时仍走 `AddrLinearBytes`，准入即错位；Z32/Z24 被 B1 深度门控遮蔽。

请按原问题补齐以下全部代码，不要省略 include、成员声明、常量表与注释：

1. **HLSL 完整地址函数**（`=== FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl ===` 或函数级补丁标明落点）：
   - `AddrC32Swizzle` 现状保留；新增 `AddrC16Swizzle`、`AddrC16SSwizzle`、`AddrZ32Swizzle`：块序表、列序表完整常量数组（C16 页 64×64 / 块 16×8，C16S 折叠口径与 CPU `BlockTableC16S` 一致，Z32 用 `BlockTableZ32` + `ColumnTable32`），页/块/列号换算、字节地址掩码 `0x3FFFFF`；16 位半字读写辅助（高低半字 mask/or）。
   - 函数内按现有开关变量名（如 `enableSwizzleC16`/`enableSwizzleZ32`，与 C++ config 读取落点对应）分派：开关关时走现状 `AddrLinearBytes` 占位口径。
2. **上传侧镜像布局补丁**（落点 `gs_dx11_vram.cpp` / `gs_dx11_backend.cpp`，标明函数与插入位置）：C++ 侧按 GSMem `ReadCT32/ReadCT24/ReadCT16/ReadCT16S` 解 swizzle 生成行优先镜像数据的完整函数体；采样侧 `SampleTex` 改整数 `Load` + `ClampWrap` 双线性的完整 PS 片段（`gs_uav_ps.hlsl`）。
3. **C++ 侧地址分派**：`gs_dx11_vram.cpp` 的 `ComputePixelOffset`/`ReadVram`/`WriteVram`（506–583 行口径）按新开关分派到 `GSMem::TargetPixelOffset(psm)` 的完整补丁；新 config 字段定义、env 名（`PS2X_DX11_TEX_MIRROR_LAYOUT`/`PS2X_DX11_SWIZZLE_C16`/`PS2X_DX11_SWIZZLE_Z32`）、默认 0、读取落点（`gs_dx11_config.cpp`/`gs_dx11_config.h` 对应位置）。
4. **自检扩展**：`dx11_compare_selfcheck.cpp` 指标拆分（edgeDiff/colorDiff/firstColorDiff 日志字段）与 CT16/CT16S/Z32 用例 batch 构造、PSM 选择、fbmsk 掩码口径、比对方式的完整片段。
5. **收尾 Oracle 清单**：把被中断的 CPU 端可逐位对照函数/文件清单列完（`ps2_gs_memory.cpp`、各 `psmct*.h` 的 Read/Write/TargetPixelOffset/BlockOffset 签名口径），并补 ④ 准入白名单与 fbmsk 掩码现状说明。

交付格式不变：先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（语言 `cpp`/`h`/`hlsl`）；函数级补丁给完整函数体/完整替换片段；代码关键行加中文注释；所有新行为默认关；不得引入游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸特化。请一次性输出到结束，不要中途停止。
