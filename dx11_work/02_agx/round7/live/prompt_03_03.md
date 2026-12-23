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


# Q3 · 运行期二进制/执行数据 → C++ 侧反馈学习闭环（非 LLM / 非神经网络）

## 口径纠正（务必遵守）
本题的「AI 学习」**不是大语言模型、不是神经网络、不是任何训练型模型**。核心是：从游戏运行时的**二进制/执行数据与硬件统计**里做轻量增量统计与反馈决策，自动改进/自适应 **C++ 侧**——重编译生成的 C++ 代码与运行时 C++ 路径（热点快路径、特化缓存、PGO 反馈、自适应开关/参数）。纯 CPU 轻量统计，**明确排除 LLM/NN/任何模型权重**；无模型时回退现状。

## 背景与现状（HEAD 工作树；源码原文贴入，行号以贴入文件为准）

现有遥测/统计开关（`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`，逐项字段/env/默认值已在其中）：
- 诊断/统计：`enableFrameDiag`（prims/draws/coveredPx/area/kicks/尖刺）、`enablePrimDiag`、`enableCoveredPx`、`enableHwRtSurvey`、`enableUpdDiag`、`statsLogging`、`enablePerfProbe`/`perfProbeMode`、`diagIntervalFrames`/`surveyEvery`/`updEvery`。
- 已有自适应梯子：`gs_dx11_perf_ladder.h`（`GSDx11PerfLadder`：按 FPS 偏移升降档、deadband/冷却/稳定锁；口径并列，一期默认关）。
- 可选行为开关（供自适应动作空间白名单参考）：`enableBatching`、`sameStateBatching`、`useBatcherV2` 及其子开关、`enableRingReuse`、`enableDynamicRing`、`enableD1D2`、`enableCpuAsync`、`asyncPull`、`regionPresentPull`、`enableTextureSampling`、`enableClutSample`、`hwBlendOpen`、`batchMaxPrims`、`useBatcherV2MaxPrims`、`skipEmptyMask`、`perfProbeMode` 等。
- EE/VU 侧运行计数落点（请在回执中先核对真实 file:line 再引用）：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`（调度/分派/检查点计数）、`ps2xRuntime/src/lib/ps2_runtime.cpp`（call/跳转/缺函数/回退计数）、`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（VU 对执行/停顿/管线提交/回退计数）。

### 目标与硬约束
- 目标机：i3-4170（2C4T，无 AVX-512）+ HD4400 核显 + 12GB DDR3-1333 UMA；纯 CPU。
- 所有新路径默认关；无数据/无判定/失败时自动回退现状；不按游戏名/特定 VRAM 地址/特定图元/纹理尺寸特化。
- 安全边界：只调性能开关/路径选择，不改变像素结果与 guest 语义；任何自适应动作可回退；统计与决策可复现（固定种子/固定输入 trace）。

## 要回答的问题（逐条先结论后完整可编译补丁）

### ① 遥测/计数管道：可复用现有落点、数据结构、环形缓冲与聚合开销上限
- 盘点现有可复用计数/计时字段（上面 config.h 清单 + EE/VU 计数落点），指出哪些已采集、哪些缺；给统一运行期采样结构（帧时间/卡顿 p95/p99/最长帧、热点函数/基本块/分支边/调用图频次、绘制/合批/上传/回拷统计、后端选择、回退/降级计数）。
- 低开销采集：环形缓冲/滑动窗口/周期聚合（按 N 帧或时间窗）；单帧采集与聚合的 CPU 开销上限口径（目标 < 0.2ms 级，或给出合理上界与测量方法）；关闭开关时零 QPC/零计数热路径。
- 数据结构草案：帧统计条目、热点条目（键：EE 块/函数 PC 或 VU 块标识；值：命中次数/累计周期/最近命中/分支边频次/回退次数）、聚合窗口；内存上限（条目数上限、淘汰/LRU/冷却期口径），在 12GB UMA 上的预算。

### ② 热点判定与提升：后台增量提升线程、主线程安全交接、按需重编译/特化缓存
- 热点判定规则：命中次数/累计周期/占比超过阈值才进入候选；冷却期与降级期（避免抖动反复切换）；冷块保持原路径，后台增量提升。
- 提升动作分层（与 Q2 recomp 架构主线、Q11 VU、Q12 EE 联动，但聚焦「从运行期数据自动发现热点并提升」）：
  - 热点基本块/函数/VU 块 → 生成或切换到更快的 C++ 快路径 / 特化缓存（复用 Q2 的 EE 快路径、VU1 O1/O2/O4 分层与守卫/UndoLog）；
  - 冷/未提升/不支持块留在现有解释器/慢路径；命中守卫拒绝、reserved、冲突、异常时回退并记回退计数。
- 线程模型：后台线程做增量提升/缓存编译准备；主线程只做安全交接（状态快照/屏障/原子指针交换）；不得在主线程阻塞编译；提升产物在什么安全点提交、失败如何丢弃；并发安全口径（单写者、只读共享、回滚闭环）。
- 按需重编译/特化缓存：缓存键、失效条件（代码自修改/镜像变化/设置变更）、容量与淘汰；不引入游戏名/地址特化。

### ③ PGO 反馈：计数写回格式、喂给 C++ 编译/代码布局与运行时路径选择
- 运行时计数落盘格式（文本/二进制 schema：块键、频次、周期、分支方向、覆盖块列表、时间窗）；版本号、校验、损坏/缺失回退。
- 如何反馈到两条路径：(a) 编译期 PGO——把热点/冷块/分支布局指导喂给 C++ 编译选项与代码布局（函数排序/section 放置/分支偏置），说明在本仓库 AOT 构建下可落地的最小形式；(b) 运行时路径选择——热点命中快路径、冷块走慢路径，阈值与冷却复用 ②。
- 不预设加速比；给出对照口径（基线 vs 反馈后）与离线可测方法（合成 trace/selfcheck 回放计数）。

### ④ 自适应开关/参数调优：白名单热切、互斥约束、必须重启项与退化回退
- 可热切动作白名单：合批（SAME_STATE_BATCH/BATCHER_V2）、呈现/回拷模式、预取/上传路径、调度步长/切片预算、CPU-GPU 分流/异步开关等；每项给出读取落点、切换安全点、与其他开关的互斥/组合约束（如 asyncPull 与 compare 强制同步、BatcherV2 子开关依赖主开关）。
- 必须重启/不可热切的动作清单（状态已固化、资源已分配、线程模型相关等），及如何在决策层拒绝热切。
- 退化自动回退：决策后指标恶化（帧时间/卡顿/回退计数越界）自动降档/回基线；回退冷却、计数与日志；安全边界校验（动作不触碰 guest 状态/像素结果）。

### ⑤ 量化验收：学习收敛/单帧开销/后台线程上限/切换频率/A-B 与离线 harness
- 收敛速度口径：第 N 帧/秒内达到稳定收益或进入收敛曲线（定义稳定判定、指标窗口、收敛失败判据）；样本/ trace 要求。
- 开销上限：单帧采集+决策开销上限（给合理 ms 上界与测量方法）；后台训练/提升线程 CPU 占比与内存上限（条目/缓存/产物）；决策切换频率上限（每分钟/每窗口次数）与防抖。
- A/B 对照：同一镜像/合成 trace，基线 vs 自适应双跑；差异分类（可接受性能差异 / 必须回退 bug）；统计可复现（固定种子、固定输入、关闭随机扰动）。
- 离线可测 harness：用现有 selfcheck/合成 trace（合成 EE/VU 指令流与 GS 绘制序列回放计数与决策），不依赖真机或特定游戏；给 harness 接口草案（新 `include/runtime/recomp_feedback.h` 或等价）与接线位置；覆盖热点发现、提升切换、回退退化、PGO 落盘读取四条链路。
- 完整可编译最小代码补丁：配置项（字段定义/env 名/默认值/读取落点）、采样/聚合结构、后台提升线程骨架、热点判定与快路径切换接口、回退计数；默认 0/未设；旧路径零改动。

## 交付格式

- 先结论后代码；完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点（文件、函数、插入/替换位置），给完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 新配置项给字段定义、env 名、默认值与读取落点；新路径默认关，旧路径零改动。
- 禁止游戏名/特定地址/特定图元/纹理尺寸特化；保留 CPU/现状回退；明确排除 LLM/神经网络。

## 现状源码 FILE 块


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
// 来源：reply_05（r_3feae65422dedc5e/rc_c0616bb33dbe25d3，4 Neon）基础结构
//       + reply_21（补读同步追加字段，r_fb9772423daa866e/rc_7ad6b01671118d6a，4 Neon）
#pragma once

#include <cstdint>

enum class GSDx11BackendChoice : uint8_t
{
    Cpu = 0,
    Dx11 = 1,
};

enum class GSDx11FailTestMode : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
};

struct GSDx11Config
{
    GSDx11BackendChoice backend = GSDx11BackendChoice::Cpu; // PS2X_GS_BACKEND: "cpu"|"dx11"
    bool enableCompare = false;                             // PS2X_GS_COMPARE: 0..1
    uint32_t compareTolerance = 0;                          // PS2X_GS_COMPARE_TOLERANCE: 0..255
    GSDx11FailTestMode failTest = GSDx11FailTestMode::None; // PS2X_GS_FAIL_TEST: ""|"context"|"shaders"

    // 未验证路径，默认全部 OFF
    bool enableHwRt = false;                                // PS2X_GS_DX11_HW_RT: 0..1
    bool enableBatching = false;                            // PS2X_GS_DX11_BATCH: 0..1
    bool enableRingReuse = false;                           // PS2X_GS_DX11_RING_REUSE: 0..1
    bool enableD1D2 = false;                                // PS2X_GS_DX11_D1D2: 0..1
    bool enableGpuTiming = false;                           // PS2X_GS_DX11_GPU_TIMING: 0..1

    uint32_t clutSlots = 64;                                // PS2X_GS_DX11_CLUT_SLOTS: [8,256] pow2
    bool enablePerfProbe = false;                           // PS2X_GS_DX11_PERF_PROBE: 0..1
    uint32_t diagIntervalFrames = 60;                       // PS2X_GS_DX11_DIAG_INTERVAL: [1,3600]
    uint32_t errCheckBudget = 64;                           // PS2X_GS_DX11_ERR_CHECK_BUDGET: [1,4096]

    bool enablePerfLadder = false;                          // PS2X_GS_DX11_PERF_LADDER: 0..1
    uint32_t targetFps = 60;                                // PS2X_GS_DX11_TARGET_FPS: [15,240]
    bool enableCpuAsync = false;                            // PS2X_GS_DX11_CPU_ASYNC: 0..1
    bool useWarpAdapter = false;                            // PS2X_GS_DX11_WARP: 0..1

    // ---- 补读同步追加（reply_21；上游 sec_4.1/4.2 开关口径，一期默认 OFF）----
    uint32_t batchMaxPrims = 256u;     // PS2X_DX11_BATCH_MAX: clamp [1,256]（BATCH=0 时不生效）
    uint32_t skipEmptyMask = 0u;       // PS2X_DX11_SKIP_EMPTY: 0..15 (b0:sprOut b1:sprEmp b2:triDeg b3:triBox; 一期默认0只计数)
    bool enableDynamicRing = false;    // PS2X_DX11_DYNAMIC_RING: primsBuf DYNAMIC+DISCARD 替代 UpdateSubresource
    uint8_t perfProbeMode = 0u;         // PS2X_DX11_PERF_PROBE(0|1|2) / PS2X_DX11_NULL_PS=1(=1); 1/2态【实现待定】
    // 一期诊断开关（默认 OFF，关闭时零 QPC；具体采样字段【实现待定】）
    bool enableFrameDiag = false;       // PS2X_DX11_FRAME_DIAG（增 prims/draws/coveredPx/area/kicks/64哈希/>500ms尖刺）
    bool enablePrimDiag = false;        // PS2X_DX11_PRIM_DIAG（每60帧 Top-3(type,fb,zb,tex)与邻帧顶点哈希）
    bool enableCoveredPx = false;      // PS2X_DX11_COVERED_PX（CPU 几何覆盖估计计入 coveredPx_）
    bool enableHwRtSurvey = false;     // PS2X_DX11_HW_RT_SURVEY（纯计数调研：ZTST/zmask/ABE/ALPHA/ATST/AFAIL/PSM/页重叠）
    uint32_t surveyEvery = 60u;        // PS2X_DX11_SURVEY_EVERY: [1,3600]
    bool enableUpdDiag = false;        // PS2X_DX11_UPD_DIAG（上传路径 QPC 分解）
    uint32_t updEvery = 60u;           // PS2X_DX11_UPD_EVERY: [1,3600]
    // PS2X_DX11_INST_SLOT：一期不做；PS2X_DX11_PRESENT_INTERVAL：二期交换链【实现待定】

    // ---- v2 第二轮补读同步（第 29 轮口径）----
    bool enableShaderCache = false;       // PS2X_DX11_SHADER_CACHE: 0..1（DXBC 磁盘缓存，默认 OFF）
    bool presentFallback = true;          // PS2X_GS_PRESENT_FALLBACK: 非黑像素≤256 时用上下文帧
    bool skipVk = false;                 // PS2X_DX11_SKIP_VK: 本项目无 VK，仅记录口径，不接 Vulkan
    uint32_t ringBytes = 32u * 1024u * 1024u; // PS2X_DX11_RING_BYTES: clamp 16..64 MiB，320B 对齐

    // ---- round2 增量（digest R2-21..R2-81）：新行为默认 ON，env 可回退旧行为 ----
    // R2-1：不在每图元 Flush/Sync/PushGpu，排空只在批边界做一次。
    //       PS2X_DX11_BATCH_DRAIN=0 回退到旧的每图元排空（旧代码保留）。
    bool batchFlushDrain = true;
    // R2-2：脏页按 bbox 像素区间逐行估算，不再整行 fbw*64*bpp 标脏。
    //       PS2X_DX11_PRECISE_PAGES=0 回退整行估算（旧 EstimateTargetPages 保留）。
    bool preciseDirtyPages = true;
    // R2-3：同状态键连续图元合批进一次 Draw(4*n)，状态变化才 flush。
    //       PS2X_DX11_SAME_STATE_BATCH=0 回退逐图元 Draw。
    bool sameStateBatching = false;   // PS2X_DX11_SAME_STATE_BATCH: 0..1（回放验证前保守默认关）
    // R2-4：纹理采样只读副本（SRV）路径；round2-fix 默认 ON，关闭时 tme 仍回退 CPU。
    bool enableTextureSampling = true;  // PS2X_DX11_TEXTURE_SAMPLE: 0..1
    // R2-4：CLUT 256×1 查找表采样（T8/T4 索引）；round2-fix 仍默认 OFF（调色板路径未验）。
    bool enableClutSample = false;      // PS2X_DX11_CLUT_SAMPLE: 0..1
    bool enableCsm2Clut = false;        // PS2X_DX11_CLUT_CSM2: 0..1（默认 0，CSM2 保守回退 CPU）
    // R2-4：放开混合门（走已有 mapBlend/blend state）；round2-fix 默认 ON，不支持组合仍回退。
    bool hwBlendOpen = false;           // PS2X_DX11_HW_BLEND: 0..1（混合未实测前保守默认关）
    // R2-5：Present 仅回拷显示区域/无 GPU 脏页时跳过 PullGpu；PS2X_DX11_REGION_PULL=0 恢复整块回拷。
    bool regionPresentPull = true;
    // Q1：Present 显示路径用双 staging + EVENT 非阻塞异步回读；其他路径/回放比对强制同步。
    //       PS2X_DX11_ASYNC_PULL=1 放开；默认 0 保守同步路径不变。enableCompare 开启时强制同步。
    bool asyncPull = false;
    // R2-6：PS2X_DX11_STATS=1 周期打印 accepted/fallback/reject 计数；默认 OFF。
    bool statsLogging = false;

    // R6-D14：HW_RT resolve 诊断跟踪开关（默认 false；同步 resolve 纪律本身不设关）
    bool resolveTrace = false;

    // R6-D1：边覆盖与重心口径对齐开关（env: PS2X_DX11_EDGE_COVERAGE，默认 false/0 保持旧路径零改动）
    bool enableEdgeCoverage = false;

    // R6-D2：非索引纹理经 C++ GSMem 解 swizzle 上传 + HLSL Load 采样（env: PS2X_DX11_TEX_MIRROR_LAYOUT，默认 0）
    bool enableTexMirrorLayout = false;
    // R6-D3：CT16 / CT16S swizzle 地址（env: PS2X_DX11_SWIZZLE_C16，默认 0）
    bool enableSwizzleC16 = false;
    // R6-D3：Z32 / Z24 swizzle 地址（env: PS2X_DX11_SWIZZLE_Z32，默认 0）
    bool enableSwizzleZ32 = false;

    // R6-D5：DX11 纹理镜像增量同步（env: PS2X_DX11_INCREMENTAL_MIRROR，默认 false/0 沿用整块 CopyResource）
    bool incrementalTextureMirror = false;

    // Q6：V2 batcher + 独立 shader 族子系统（env: PS2X_DX11_BATCHER_V2，默认 0；子开关同样默认 0）
    bool useBatcherV2 = false;            // PS2X_DX11_BATCHER_V2
    bool useBatcherV2SpriteIb = false;    // PS2X_DX11_BATCHER_V2_SPRITE_IB
    bool useBatcherV2UavInst = false;     // PS2X_DX11_BATCHER_V2_UAV_INST
    bool useBatcherV2Swizzle = false;     // PS2X_DX11_TEX_SWIZZLE（回执默认 1；本轮按默认关约束下调为 0）
    uint32_t useBatcherV2MaxPrims = 256u; // PS2X_DX11_BATCHER_V2_MAX_PRIMS: [1,1024]
};

const GSDx11Config &LoadGSDx11ConfigFromEnv();

inline bool IsDx11BackendRequestedFromEnv() noexcept
{
    return LoadGSDx11ConfigFromEnv().backend == GSDx11BackendChoice::Dx11;
}

inline const char *FailTestModeName(GSDx11FailTestMode mode) noexcept
{
    switch (mode)
    {
    case GSDx11FailTestMode::Context: return "context";
    case GSDx11FailTestMode::Shaders: return "shaders";
    case GSDx11FailTestMode::None:
    default: return "none";
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h -----
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h
// 来源：reply_06（基础状态机，r_063421df0364ed08/rc_bfa01ccd048b2404，4 Neon）
//       + reply_23（口径并列常量命名空间，r_36927193618e4233/rc_912e3ec2b93fca70，4 Neon）
// 注意：两份口径并列，落地前以本机实测为准，不预设 auto 可用；一期 PERF_LADDER=0 默认关。
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

class GSDx11PerfLadder
{
public:
    static constexpr std::array<float, 6> kScales = {0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f};
    static constexpr uint32_t kDeadbandFrames = 3u;
    static constexpr uint64_t kDownCooldownMs = 2000ull;
    static constexpr uint64_t kUpCooldownMs = 6000ull;
    static constexpr uint64_t kStableWindowMs = 3000ull;
    static constexpr uint64_t kStableLockMs = 10000ull;

    explicit GSDx11PerfLadder(uint32_t targetFps = 60u) noexcept
        : targetFps_(targetFps == 0u ? 60u : targetFps)
    {
    }

    void Reset(uint32_t initialIndex = static_cast<uint32_t>(kScales.size() - 1u)) noexcept
    {
        index_ = initialIndex < kScales.size() ? initialIndex : static_cast<uint32_t>(kScales.size() - 1u);
        prevScale_ = kScales[index_];
        lastFps_ = 0.0f;
        changedThisUpdate_ = false;
        downStreak_ = 0u;
        upStreak_ = 0u;
        lastNowMs_ = 0ull;
        lastChangeMs_ = 0ull;
        stableSinceMs_ = 0ull;
        lockedUntilMs_ = 0ull;
        hasTimestamp_ = false;
        hasChangedOnce_ = false;
        invalidInputs_ = 0u;
    }

    void Update(float fps, uint64_t nowMs) noexcept
    {
        changedThisUpdate_ = false;
        prevScale_ = kScales[index_];

        if (!std::isfinite(fps) || fps <= 0.0f)
        {
            ++invalidInputs_;
            downStreak_ = 0u;
            upStreak_ = 0u;
            return;
        }
        lastFps_ = fps;

        if (!hasTimestamp_ || nowMs < lastNowMs_)
        {
            hasTimestamp_ = true;
            lastNowMs_ = nowMs;
            stableSinceMs_ = nowMs;
        }
        else
        {
            lastNowMs_ = nowMs;
        }

        const float target = static_cast<float>(targetFps_);
        if (fps < (target - 2.0f))
        {
            ++downStreak_;
            upStreak_ = 0u;
            stableSinceMs_ = nowMs;
        }
        else if (fps > (target + 1.0f))
        {
            ++upStreak_;
            downStreak_ = 0u;
            stableSinceMs_ = nowMs;
        }
        else
        {
            downStreak_ = 0u;
            upStreak_ = 0u;
            if (nowMs >= lockedUntilMs_ && (nowMs - stableSinceMs_) >= kStableWindowMs)
            {
                lockedUntilMs_ = nowMs + kStableLockMs;
            }
            return;
        }

        if (nowMs < lockedUntilMs_) return;

        if (downStreak_ >= kDeadbandFrames && index_ > 0u)
        {
            if (!hasChangedOnce_ || (nowMs - lastChangeMs_) >= kDownCooldownMs)
            {
                applyTransition(index_ - 1u, nowMs);
            }
        }
        else if (upStreak_ >= kDeadbandFrames && index_ + 1u < kScales.size())
        {
            if (!hasChangedOnce_ || (nowMs - lastChangeMs_) >= kUpCooldownMs)
            {
                applyTransition(index_ + 1u, nowMs);
            }
        }
    }

    float CurrentScale() const noexcept { return kScales[index_]; }
    bool ChangedThisUpdate() const noexcept { return changedThisUpdate_; }
    uint32_t invalidInputs() const noexcept { return invalidInputs_; }

    void FormatLog(char *out, size_t cap) const noexcept
    {
        if (out == nullptr || cap == 0u) return;
        std::snprintf(out, cap, "%.2f -> %.2f (fps %.1f, target %u)",
                      static_cast<double>(prevScale_), static_cast<double>(kScales[index_]),
                      static_cast<double>(lastFps_), targetFps_);
    }

private:
    void applyTransition(uint32_t nextIdx, uint64_t nowMs) noexcept
    {
        prevScale_ = kScales[index_];
        index_ = nextIdx;
        changedThisUpdate_ = true;
        downStreak_ = 0u;
        upStreak_ = 0u;
        lastChangeMs_ = nowMs;
        stableSinceMs_ = nowMs;
        hasChangedOnce_ = true;
    }

    uint32_t targetFps_ = 60u;
    uint32_t index_ = static_cast<uint32_t>(kScales.size() - 1u);
    float prevScale_ = 1.00f;
    float lastFps_ = 0.0f;
    bool changedThisUpdate_ = false;
    uint32_t downStreak_ = 0u;
    uint32_t upStreak_ = 0u;
    uint64_t lastNowMs_ = 0ull;
    uint64_t lastChangeMs_ = 0ull;
    uint64_t stableSinceMs_ = 0ull;
    uint64_t lockedUntilMs_ = 0ull;
    bool hasTimestamp_ = false;
    bool hasChangedOnce_ = false;
    uint32_t invalidInputs_ = 0u;
};

// 自适应分辨率梯子口径并列声明（reply_23，补读同步）：
//   口径 A（本地状态机实现，见上 GSDx11PerfLadder）：6 档，按目标 FPS 绝对偏移降/升档，2s/6s 冷却，稳 3s 锁 10s
//   口径 B（上游补篇记录）：13 档，按目标占比 <92% / >97% 降/升档，15s 锁定期防抖动
// 【重要】两份口径并列，落地前以本机实测为准，不预设 auto 可用；一期 PERF_LADDER=0 默认关闭。
namespace gs_dx11_ladder_profiles
{
// 口径 A（本地 6 档）
inline constexpr std::array<float, 6> kProfileAScales = {0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f};
inline constexpr float kProfileADownDeltaFps = 2.0f;   // fps < target - 2
inline constexpr float kProfileAUpDeltaFps   = 1.0f;   // fps > target + 1
inline constexpr uint32_t kProfileADownCooldownSec = 2u;
inline constexpr uint32_t kProfileAUpCooldownSec   = 6u;
inline constexpr uint32_t kProfileAStableWindowSec = 3u;
inline constexpr uint32_t kProfileALockSec         = 10u;

// 口径 B（上游 13 档，仅留档对照【实现待定】）
inline constexpr std::array<float, 13> kProfileBScales = {
    0.35f, 0.40f, 0.50f, 0.60f, 0.70f, 0.80f, 0.90f, 1.00f, 1.15f, 1.30f, 1.50f, 1.75f, 2.00f};
inline constexpr float kProfileBDownRatio = 0.92f;
inline constexpr float kProfileBUpRatio   = 0.97f;
inline constexpr uint32_t kProfileBLockSec = 15u;
} // namespace gs_dx11_ladder_profiles

----- END FILE -----

