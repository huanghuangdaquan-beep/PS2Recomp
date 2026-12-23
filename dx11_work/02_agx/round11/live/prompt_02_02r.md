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


# 续问（round11 Q2，接截断点）

上一条在 **1.4 `gs_gl_hw_backend.cpp`（Path C 只读查 RT + Presentation Alpha 归一化对齐 CPU）** 的「落点：`ps2xRuntime/src/lib...`」处截断。请从该函数/补丁继续，不要重复 1.1 表格和已给出的 1.2/1.3 完整代码（若上下文里 1.3 未闭合，请先闭合围栏）。

继续交付：

1. 完整给出 1.4 的函数级替换/精确 diff：
   - Path C 先做只读 `FindRenderTarget`/`Acquire` 检查；目标高度大于现有 RT 且不能安全扩容/初始化时，不要销毁旧 RT 后返回未初始化 FBO，应回退 CPU Present（沿用现有 fallback 计数与粘性口径）；
   - GL Present 输出帧按 CPU `gs_cpu_backend.cpp:4669-4673` 等价归一化 alpha=255（仅在 PS2 显示口径要求时；若现有 `pmode`/alpha 配置另有语义，给条件分支与依据）；
   - 同步 PBO 行 stride、frame 尺寸和 `CompareFrames` 契约，不修改测试期望。
2. B5/B8 双源混合完整补丁：
   - 已确认 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS=1`、`dualSource=1`，`PS2X_GL_DUAL_SRC_BLEND=1` 可开启；
   - 给 GLSL/状态设置中 PS2 ABE/负差值整数舍入、alpha 保留与饱和的完整修正（若硬件 UNORM8 不能精确模拟，用定点整数/预乘或逐像素 CPU 回退，并给 `cpuFallbackPrims` 计数与触发条件）；
   - 开关默认 0、字段/env/读取落点、扩展或编译失败时 CPU 粘性回退；开启且正确时的 fallback=0 判定条件（区分“回退计数为 0”与“仅 fixOver 超阈值但允许 CPU”的测试断言）。
3. selfcheck 增量：只改真实同步/尺寸/alpha/开关读取，不弱化 B5/B8/B6 断言；给编译运行命令、预期日志和真机待复测项。
4. 若 B6 的 98304 实际是字节数或 CompareFrames 哨兵，请在结论中明确换算。
