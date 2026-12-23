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


# 续问（Q5）：上一条回复在"补丁 2：`gs_cpu_backend.cpp` 构造/Initialize/Reset/Shutdown 落点"的 `ResetUnlocked()` 函数体处中断于 `m_cl`（代码未完），后续 ②③④⑤ 节尚未输出。请从断点继续并一次性补齐全部交付

上一条已给（不要重复结论）：
- ① 簿记持久化结论；补丁 1（`gs_cpu_backend.h` 成员声明/include）已完整；补丁 2 起头：`GSCpuBackend()`/`~GSCpuBackend()`/`InitializeNow`/`ResetNow` 汇入 `ResetUnlocked()`，析构先停线程再释放成员；需完整替换 `ResetUnlocked()`，并在 `CaptureFrameNow` 处替换为带增量交接的实现、新增两个辅助函数。

请补齐以下内容，不要省略 include/成员/常量/注释：

1. **续完补丁 2**：从被中断的 `ResetUnlocked()` 函数体继续，给完整函数体（簿记成员在 Reset/Shutdown/失效时 `InvalidateAll()` 的口径）；`CaptureFrameNow`（即 `PresentFromLocalMemory` 读侧路径）增量交接完整实现；两个新增辅助函数完整签名与函数体。
2. **② 读侧行级解码接线**：经 `BeginPresentSlot(key, outRowsToDecode)` 取本次需解码行集，只拷/只重绘脏行；未脏区域保留上一帧 slot `rgba`；单像素脏标记与整行脏标记合并成最小重绘矩形（band y0/y1）；dirtyPages 跨别名投影到行的口径与需修正处；完整函数体/完整替换片段与分派点。
3. **③ 写侧漏标闭环（R6-6）**：`UploadImage` / Local→Local 拷贝路径（`2110-2111`、`4111-4114`）按写入矩形 `MarkFrameRowsDirty`，无法界定矩形时 `InvalidateAll()`；两处完整补丁。
4. **④ 隔行场与一致性边界**：脏行粒度与 SMODE2 隔行场（INT=1/FFMD=0）对齐，交替场读哪几行；header 现状 `interlaceMode==1` 回退全帧口径是否足够；未脏区域旧内容一致性；双缓冲 FBP A/B 交替、key 不匹配换槽首帧全量兜底；与 R6-D5 脏页/行口径边界。
5. **⑤ 开关、验收与风险**：读侧开关 `PS2X_CPU_DIRTY_PRESENT_READ`（默认 0）与既有 `PS2X_CPU_DIRTY_PRESENT`（写侧簿记，默认 0）的关系（读侧开启是否要求簿记开启）；字段定义、默认值、读取落点；残影/半高分辨率判据；i3-4170 帧解码行数/耗时采样对照口径；slot 驱逐/跨帧漏清风险与回退全帧解码条件；pixel_match 自检通过前不翻默认 1。

交付格式不变：完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏（`cpp`/`h`）；函数级补丁标明落点与完整函数体；新路径默认关，旧全帧路径零改动；禁止游戏名/特定地址特化。请一次性输出到结束，不要中途停止。
