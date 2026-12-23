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


# Q6 续跑（截断续写，STREAMING 未 COMPLETED）

上一条 Neon High 回复在 S3 `ApplyVu1FmacStickyFlags` 函数中段截断（围栏 13 奇数、正文停在 `0x0F00u) !=`）。请从断点继续，**不要重发已给的核心裁决、S1 地基 FILE、S2 EE 快分派结论**。

## 续写顺序（完整函数体，围栏闭合）

1. **补完 S3 VU1 块级 Native**：接着 `ApplyVu1FmacStickyFlags` 写完 sticky/红旗位更新；`ps2_vu1_native_blocks.h` 与对应 `.cpp` 的 O1→O2/O4 快路径、精确 UndoLog 闭环、真实下校编码修复；守卫与回退口径（未覆盖指令/冲突/副作用回滚交精确解释器）。
2. **② 残留补齐**：
   - **V2 Batcher 离屏对照夹具**：`=== FILE: tests/gs_dx11_batcher_v2_offscreen_test.cpp ===` 完整文件，无窗口直连 `GSDx11BatcherV2` 三路径（直传/CLUT/UAV Instanced），验证三铁律：不跨 CLUT 合批、缺字段 key 强制保守拆批、UAV BBox 重叠拆批。
   - **D9 Present Helper**：`gs_dx11_present_helper.h/.cpp` 完整文件——防重复拷贝、`alpha==0xFF` 直传、残余列/尾行清理。
   - **FAST_ITER + Ninja/sccache 核对**：`ReleaseMode.cmake` 中 `PS2X_FAST_ITER` 默认 OFF 口径；冷构建/noop/touch/noop T0–T3 采样口径说明（实测数字已在 impl_report，本轮只给脚本/开关接线，不编加速比）。
3. **S1→S2→S3 合入顺序表**：每阶段前置条件、可回退点、自检/熔断骨架落点、禁改红线（不改精确解释器基线、新路径默认 0 开关）。

## 约束

- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；保留 CPU/手写/精确解释器回退；禁止游戏名/特定地址/图元/纹理尺寸特化；不预设加速比。
- FILE 头用 `=== FILE: <相对仓库路径> ===`；代码围栏必须成对闭合。
