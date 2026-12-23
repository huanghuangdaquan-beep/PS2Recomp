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


# Q2 续问（承接 c_540d0cbbe02e8b2e）：补全 CT32 槽位与 Z32 深度写完整补丁

上一轮已给出裁决（独立 `GSDx11NonIndexedTex` 类、t1 槽位互斥、键/容量口径、HD4400 深度格式可行性），但在深度槽类头文件处被截断，围栏未闭合。请按裁决把剩余补丁全部补全，不要重写已给结论；新代码用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏或函数级补丁（标明落点文件/函数/插入替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。

1. **`GSDx11NonIndexedTex` 完整实现**：类声明（键/条目/comptr 纹理+SRV/allocW/allocH/lastUseSeq/coveredPages/uploadedEpoch/scratchRgba8_/容量与字节上限）+ 完整方法体（Initialize/Shutdown/Reset、`EnsureNonIndexedSrv` 解码上传、尺寸变化/失效/淘汰、RTT 别名相交先 Pull、槽满 LRU 淘汰、失败粘性回退）；解码复用 `GSMem::ReadCT32/ReadCT24/ReadCT16/ReadCT16S`。
2. **后端绑定接线**：`BindAndDrawBatch`/`BindAndDrawGroup`/`FlushBatcherV2Locked` 在 `enableTexMirrorLayout=1` 非索引路径绑 t1（t0/t2=nullptr），索引路径绑 t0+t2（t1=nullptr）互斥；关开关时不创建/不上传/不绑定，与基线逐项一致。
3. **HLSL 核对**：`gs_uav_common.hlsl`/`gs_uav_ps.hlsl` 的 t1 `Texture2D` R8G8B8A8 Load 与 Alpha 实时展开（ta0/ta1/aem），给出需要的完整着色器段或确认现状无需改。
4. **I_Z32/Z24 DX 深度写最小路径**：深度槽类完整声明与实现（按 ZBP 归属、格式探测 R32/R24G8 TYPELESS、DSV/SRV 创建绑定、zte/ztst/zmask/date/datm 映射、MarkSlotDirty/ClearSlot/ReadbackAllDirtyToHostVram/InvalidateAll、回拷经 GSMem::WriteZ24/WriteZ32）；与现有 `GetDepthState`/`OMSetDepthStencilState` 接线；能力不足/失败粘性回退 CPU。
5. **开关与验收**：`PS2X_DX11_TEX_MIRROR_LAYOUT`/`PS2X_DX11_Z32_DEPTH`（默认 0）字段定义、env 名、读取落点；离屏 compare 用例：开时 B_Textured_CT32 `colorDiff→0`（diff=0/65536），关时与基线一致；深度用例（Z 写/Z 测通过/拒绝/zmask 关写/回拷一致）。
6. 若上一轮已有部分实现，标注「已实现，无需改动」避免重复；末尾给完整开关/env 清单（名称、默认值、读取落点、回退动作）。

约束不变：目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；禁止游戏名/特定地址/图元/纹理尺寸特化；保留 CPU/基线回退与能力探测。
