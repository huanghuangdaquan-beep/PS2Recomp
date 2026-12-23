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


# Q3 续跑（截断续写，closed=False）

上一条回复在「接线 3：VU1 块 hit/fallback 计数」函数中段截断（围栏 17 奇数、正文停在「区分 ①快路径命中 ②…」）。请从断点继续，**不要重发已给的①成员挂接、接线 1 EE 分派、接线 2 EeScheduler 检查点**。

## 续写顺序

1. **补完接线 3（VU1）**：把截断的 VU1 块入口函数写完——三类计数落点（快路径命中 `RecordBlockHit` / 守卫拒绝 `RecordBlockFallback` / 回退精确解释器），代码代次刷新（`NotifyCodeInvalidated`）对接现有管线状态；完整函数体，围栏闭合。
2. **接线 4：Present 帧遥测采样 + 白名单热切**（`gs_dx11_backend.cpp`）：帧边界 `FlushPending`/`PullGpu` 后 `RecordFrameAndTick`；`mtx_` 保护下白名单项（sameStateBatching / batchMaxPrims / regionPresentPull / asyncPull / eeSliceBudget 等）热切同步回 `config_` 与 `EeScheduler`；互斥约束（compare 模式强制 asyncPull=false；V2 batcher 子开关依赖主开关）；必须重启项由决策层直接拒绝。给完整函数级补丁。
3. **③ profiling 合成 trace smoke**：用 `=== FILE: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp ===` 给完整可编译文件——合成帧序列/合成热点块 trace（不接真实游戏）；指标：热点收敛帧数、每帧采集+决策 µs、后台线程占用 %、缓存字节数、切换次数/窗口；固定合成 trace 双跑快照哈希一致；无窗口/音频可运行；打印 PASS/FAIL 与 hash；给编译 bat 是否需改动的说明。
4. **④ L2/L3 设计（P2）**：L2 离线 PGO 导出格式（magic/version/codeImageHash64/CRC32、符号排序文件、损坏丢弃回基线）；L3 按需重编口径（默认零 JIT、可选 `PS2X_FEEDBACK_L3_NATIVE=0`、守卫与回退）。可给完整设计，不强制代码。

## 口径复述

- 二进制/运行期数据 → C++ 反馈学习，**明确排除 LLM/神经网络/模型权重**。
- 总闸关闭时热路径仅单次 bool 分支：零 QPC、零原子 RMW、零堆分配；无数据/校验失败/指标恶化自动回退基线。
- 目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA；不预设加速比；禁止游戏名/特定 VRAM 地址/图元/纹理尺寸特化。
