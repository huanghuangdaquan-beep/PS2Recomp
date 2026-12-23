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


# 续问（round10 Q4，承接上一条截断回复）

上一条回复在 `=== FILE: ps2xRuntime/tests/gl_b1_b8_selfcheck.cpp ===` 代码块内被截断（最后可见：`gl.Write` 处，CLUT 改写段中途）。请**从该截断点继续**，不要重述已给诊断结论与已写的夹具头部，不要重开已完成的分析表。

请补齐并给完整可编译代码（围栏成对闭合；完整函数体/完整文件，不省略 include 与成员）：

1. 续完 `gl_b1_b8_selfcheck.cpp`：从截断的 CLUT 改写段继续，补全 B1_B2/B3/B6/B5_B8/B7/B4 全部用例与 `RunGSGlSelfCheckB1ToB8()`；按你上一条结论补 `TextureFlush()`、Present 前 `Flush()`、`colclamp` 设置、ReadVram 前同步；断言口径沿用你上一条列出的严格判据（不降容差）。
2. 后端局部补丁（逐条 B1/B2/B3/B6/B7，完整函数体）：
   - Present 帧尺寸/显示矩形解析对齐（`ResolvePresentationRect`/`MakePresentReq` dispfb1 口径），Path A/B/C 收割帧宽高与 CPU 侧一致；
   - B3 `COLCLAMP=0` 255 不折叠（WRAP 语义 `val & 0xFF`）；
   - B7 跨源 PBO：弃槽后按请求 fbp 重新提交再收割、Path B 清理在途 PBO fence（`DiscardPendingPresentReadbacks` 可见化/调用点）、非阻塞模式首帧/跨源落空处理；`sourceFbp` 溯源与选槽修正。
3. 双源混合 HD4400 判定：`PS2X_GL_DUAL_SRC_BLEND=1` 下 `GL_MAX_DUAL_SOURCE_DRAW_BUFFERS(0x88FC)` 探针、`GL_ARB_blend_func_extended` 同名/着色器输入约束；不支持或编译失败回退 CPU 的判定与断言；说明 B5_B8 残余 2500（50×50）UNORM8 ±1 LSB 偏差在双源开关下可否消除，不能则保留 CPU 回退保守口径。
4. 逐项默认开条件判定：哪些修复后可默认开、哪些仍必须默认 0；开关 env/字段/默认值/读取落点齐全；保留 CPU 回退。
5. 自检断言、编译/运行命令与预期数字（未达标标待真机复测，不臆造 PASS）。
