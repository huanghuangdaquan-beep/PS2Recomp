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


# Q1 续跑（截断续写）

上一条回复在 B8 补丁的 `GSGlStateTracker::InvalidateAll()` 处截断（围栏未闭合、阶段停在 STREAMING）。请从断点继续，不要重发已给过的 B1/B2/B3/B5/B6/B7 内容。

## 续写顺序

1. **补完 B8**：接着已贴的 `InvalidateAll()` 继续写完整函数，再给 `SetBlend` 完整实现（拆分 `blendEnableValid_` / `blendParamsValid_` 两个守卫，ABE=0 不得置参数有效；constAlpha_ 影子初值与外部上下文全量失效路径），包含外部上下文复用（`adoptedExistingContext`）下失效程序/VAO/VBO/Viewport/Scissor/Blend/ColorMask/纹理绑定的 `InvalidateAll` 调用落点。代码围栏必须闭合。
2. **B4 核对**：B4（RuntimeLossNoUaf）HEAD 实跑已 PASS，只需一句话确认无需补丁，不要展开。
3. **Harness 适配完整代码（必须给全，不能只给片段）**：按 HEAD 当前 ABI 给出可编译的自检 harness 三件套——
   - `smoke/gl_b1_b8_selfcheck.cpp`：6 用例（B4 RuntimeLossNoUaf、B1_B2、B3、B6、B5_B8、B7）；类型口径对齐 HEAD：`GSVertex` 13 字段（x,y float；z double；r,g,b,a uint8；q,s,t float；u,v uint16；fog uint8），`GSTex0Reg` 12 字段，`GSXYOffsetReg`（注意大小写），后端类 `GSGlHwBackend`、配置 `GSGlConfig`、`LoadGSGlConfigFromEnv()`。
   - `smoke/main.cpp`（harness 入口，若 HEAD 已有入口则给新增/改动部分）。
   - `smoke/compile_gl_b1_b8.bat`。
   每个文件用 `=== FILE: <相对 ps2xRuntime 或 smoke 路径> ===` 头围栏给出完整文件；若你认为 B1–B8 补丁需要按 HEAD 局部适配而非整函数重写，在补丁小节标注「需按 HEAD 局部适配」并指出改动点，但 harness 三件套必须是可直接落地的完整版本。
4. 结尾给每条 bug 的：根因一句话、落点 file:line、是否需要运行时开关（默认 0、保留手写/CPU 回退）。

## 约束

- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；不预设加速比；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。
- 不要照抄旧 ABI 字段名；全部以本轮嵌入的 HEAD 头文件为准。
