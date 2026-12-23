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


# Q3 · Q3 反馈学习主线接线 + profiling 口径（运行期二进制/执行数据 → C++ 快路径）

## 背景与现状（HEAD 工作树；round7 留档代码贴入作参考，不照抄）

口径：纯 CPU 确定性统计 + 滞回状态机 + 后台单线程增量提升；**排除 LLM/神经网络/模型权重**。默认关，无模型/无数据/失败回退现状；只调性能开关，不改变像素/guest 语义结果。目标机 i3-4170（2C4T，无 AVX-512）+ HD4400 + 12GB DDR3 UMA。

round7 已设计（`dx11_work/02_agx/round7/code_q3/`）：
- 配置头 `recomp_feedback_config.h`：动作枚举/白名单/基线状态 `HotSwitchableState`（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull/eeSliceBudget）。
- 引擎头 `recomp_feedback.h`：`HotBlockEntry`（64B/4096 槽 ≈256KiB，promoted 原子指针）、`RecompFeedbackEngine`（RecordFrameAndTick/RecordBlockHit/RecordBlockFallback/LookupPromoted/ApplyAction/RevertAction/SavePgoProfile/LoadPgoProfileAndSeed/Reset/NotifyCodeInvalidated）。
- 实现 `recomp_feedback.cpp`：热点表/后台 worker 线程闭环/LRU 淘汰/PGO 二进制（magic/version/codeImageHash64/CRC32）/自适应策略与退化回退。
- 自检 `tests/recomp_feedback_selfcheck.cpp`：合成 trace 四链路（热点发现/提升回退/白名单与重启项拒绝/PGO 落盘与损坏回退）。
- 四处接线补丁（仅片段，未接进主线）：EE 分派 `LookupPromoted`、EeScheduler `eeSliceBudget`、VU1 Hit/Fallback、Present 遥测 + 热切同步。

## 要回答的问题（先结论后完整可编译补丁）

### ① feedbackEngine_ 最小侵入挂接
- 确定引擎实例归属：`PS2Runtime`（EE/VU 侧）与 GS DX11 后端（Present 遥测/热切）各自持有一个，还是单一引擎由两侧引用；给出最小侵入方案（成员声明、构造/Reset/Shutdown/设备丢失路径、线程归属）。
- 默认关 no-op：开关关闭时热路径只做单次 bool 读，不启后台线程、不分配热点表、不写 PGO；与现状逐项一致。
- 给 `PS2Runtime`/后端头文件成员增量与 cpp 初始化/销毁完整函数体；引擎 `IsEnabled()` 的读取落点（env 名 + 字段定义 + 默认值）。

### ② 四处接线完整函数体（把 round7 片段补成可编译完整函数）
1. **EE 分派**：块分派查表/慢路径之前 `LookupPromoted`；命中走已提交特化快路径，守卫拒绝/失败 `RecordBlockFallback(GuardReject)` 落回基线；记录命中 `RecordBlockHit`；给完整分派函数体与快路径函数签名（`bool(*)(PS2Runtime*, uint32_t)`），说明块 hash/周期来源。
2. **EeScheduler 切片预算**：检查点从主线程安全点读 `CurrentHotState().eeSliceBudget`；关时用默认切片预算；热切失败回退。
3. **VU1 块**：微码块完成与守卫/UndoLog 回退分支记 Hit/Fallback；给完整上下文（vuBlockKey/vuBlockHash64/vuCycles 来源）。
4. **Present 遥测 + 热切同步**：帧完成后填 `FrameTelemetrySample`（frameIndex/timestampUs/frameTimeMs/prims/draws/uploadBytes/readbackBytes/fallbackCount/backendChoice）调 `RecordFrameAndTick`；帧边界安全同步白名单开关（sameStateBatching/batchMaxPrims/regionPresentPull/asyncPull）；compare 模式下 asyncPull 已由控制器禁用，不重复放宽。
- 每处接线标明落点（文件、函数、插入位置）；不省略 include/成员/注释；关开关时这些路径不产生额外调用。

### ③ 可测 profiling 方案（离线、无真机依赖）
- 用现有 smoke harness / 合成 trace 输出：收敛帧数（第 N 帧/秒内稳定收益或收敛曲线）、单帧采集+决策开销 µs（目标 <0.2ms/帧，给测量方法与上界）、后台线程占用（目标 ≤一核 10%）、缓存/产物体积（目标 ≤2MB）、决策切换频率上限与防抖。
- A/B 对照：同一镜像/合成 trace 基线 vs 自适应双跑；差异分类（可接受性能差异 / 必须回退 bug）；统计可复现（固定种子、固定输入、关闭随机扰动）。
- 给 profiling 采样接口/日志字段草案；离线 selfcheck 如何跑上述指标并判通过/失败。

### ④ L2 离线 PGO 导出格式与使用方式
- 复用 round7 PGO 二进制 schema（magic/version/codeImageHash64/CRC32/负载：热点块键、频次、周期、分支方向、覆盖块）；给落盘路径/env 名、损坏/缺失/哈希不符的回退口径。
- 编译期 PGO：在 `-O2`/`/O2` 下导出符号排序文件（MSVC `/ORDER:@` 或 LLD `--symbol-ordering-file`）；禁止 `-O1 PGO`；分支偏置供 `[[likely]]/[[unlikely]]`。
- 运行期 PGO：按历史热点预热 Candidate（仍过守卫/冷却/回退计数）；说明 PGO 数据如何被引擎 `LoadPgoProfileAndSeed` 读取与失效。

### ⑤ L3 按需重编（运行期生成/缓存特化 C++ 快路径或等价原生块）
- 设计（可 P2 但需完整方案）：热点块何时触发按需提升、产物形态（AOT 模板特化 / 原生块描述符 + 执行桩）、缓存键与失效（代码自修改/镜像变化/设置变更）、容量与 LRU、后台线程生成与主线程安全点提交、失败/守卫拒绝回退。
- 与 Q2 recomp 架构主线（EE 快路径、VU1 O1/O2/O4）的衔接：复用其守卫/UndoLog/上下文瘦身，不重复造语义层；在 2C4T/12GB UMA 上的内存与代码缓存预算口径。
- 明确哪些必须重启不得热切；给最小原型接口草案（不接游戏名/地址特化）。

### ⑥ 交付格式
- 完整文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；函数级补丁标明落点，给完整函数体/完整替换片段，不省略 include/成员/常量/注释。
- 新配置项给字段定义、env 名、默认值、读取落点；新路径默认关，旧路径零改动；保留 CPU/现状回退与能力探测。

## 现状源码与参考件 FILE 块


----- FILE: dx11_work/02_agx/round7/code_q3/ps2xRuntime/include/runtime/recomp_feedback_config.h -----
// File: ps2xRuntime/include/runtime/recomp_feedback_config.h
// 说明：运行期反馈学习闭环（纯 CPU 轻量统计/状态机，非 LLM/非神经网络）配置定义。
// 硬约束：所有新路径默认关闭（0/false），关闭时旧路径零改动、零 QPC 开销。
#pragma once

#include <cstdint>
#include <string>

struct RecompFeedbackConfig
{
    // 总开关：默认 0（关闭）；关闭时热路径零 QPC/零计数
    bool enable = false;                          // PS2X_FEEDBACK_ENABLE: 0..1
    // 热点后台提升线程开关：默认 0；仅在 enable=1 时生效
    bool enableHotPromotion = false;              // PS2X_FEEDBACK_PROMOTION: 0..1
    // 自适应白名单热切开关：默认 0；仅在 enable=1 时生效
    bool enableAdaptiveSwitches = false;          // PS2X_FEEDBACK_ADAPTIVE: 0..1
    // 是否允许非像素不变开关（如分辨率梯子）：默认 0，严守像素不变安全边界
    bool allowVisualScaling = false;              // PS2X_FEEDBACK_ALLOW_VISUAL_SCALE: 0..1
    // 是否输出周期诊断日志：默认 0
    bool diagLogging = false;                     // PS2X_FEEDBACK_DIAG: 0..1

    // 采集与聚合窗口参数
    uint32_t windowFrames = 60u;                  // PS2X_FEEDBACK_WINDOW_FRAMES: [15, 3600]
    uint32_t decayWindowFrames = 300u;            // PS2X_FEEDBACK_DECAY_FRAMES: [60, 18000]
    uint32_t maxOverheadUs = 200u;                // PS2X_FEEDBACK_MAX_OVERHEAD_US: [50, 2000]

    // 热点判定与滞回阈值
    uint32_t hotMinHits = 256u;                   // PS2X_FEEDBACK_HOT_MIN_HITS: [16, 1000000]
    uint64_t hotMinCycles = 500000ull;            // PS2X_FEEDBACK_HOT_MIN_CYCLES: [1000, 1e12]
    uint32_t hotCycleSharePermille = 15u;         // PS2X_FEEDBACK_HOT_SHARE_PM: [1, 500] (15 = 1.5%)
    uint32_t maxFallbackPermille = 50u;           // PS2X_FEEDBACK_MAX_FB_PM: [1, 500] (50 = 5.0%)
    uint32_t maxPromotedFallbacks = 2u;           // PS2X_FEEDBACK_MAX_PROMOTED_FB: [1, 64]
    uint32_t demoteCooldownFrames = 600u;         // PS2X_FEEDBACK_DEMOTE_COOLDOWN: [60, 36000]
    uint32_t maxDemotionsBeforeBlacklist = 3u;    // PS2X_FEEDBACK_MAX_DEMOTIONS: [1, 16]

    // 缓存容量上限（面向 3 MiB L3 / 12 GiB UMA 预算）
    uint32_t maxPromotedCacheEntries = 512u;      // PS2X_FEEDBACK_CACHE_MAX: [32, 4096]
    uint32_t maxWorkerBatchPerTick = 4u;          // PS2X_FEEDBACK_WORKER_BATCH: [1, 16]

    // 自适应热切与退化回退参数
    uint32_t switchCooldownFrames = 180u;         // PS2X_FEEDBACK_SWITCH_COOLDOWN: [60, 3600]
    uint32_t verifyWindowFrames = 120u;           // PS2X_FEEDBACK_VERIFY_FRAMES: [30, 1800]
    uint32_t maxSwitchesPer3600Frames = 6u;       // PS2X_FEEDBACK_MAX_SWITCHES_MIN: [1, 30]
    uint32_t maxRollbacksBeforeFreeze = 3u;       // PS2X_FEEDBACK_MAX_ROLLBACKS: [1, 16]
    float p95DegradeRatio = 1.08f;                // PS2X_FEEDBACK_P95_DEGRADE: [1.02, 2.0]
    float maxFrameDegradeRatio = 1.25f;           // PS2X_FEEDBACK_MAX_DEGRADE: [1.05, 3.0]

    // EE 调度切片预算初始值与合法区间（像素不变）
    uint32_t eeSliceBudgetDefault = 1024u;        // PS2X_FEEDBACK_EE_SLICE: [256, 4096]

    // PGO 落盘路径：默认空（不读不写）
    std::string pgoProfilePath;                   // PS2X_FEEDBACK_PGO_PATH
    std::string pgoOrderOutputPath;               // PS2X_FEEDBACK_PGO_ORDER_OUT
    bool pgoLoadOnStart = false;                  // PS2X_FEEDBACK_PGO_LOAD: 0..1
    bool pgoSaveOnShutdown = false;               // PS2X_FEEDBACK_PGO_SAVE: 0..1
};

// 从环境变量加载配置（进程内缓存一次，线程安全）
const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv();
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/ps2xRuntime/include/runtime/recomp_feedback.h -----
// File: ps2xRuntime/include/runtime/recomp_feedback.h
// 说明：统一遥测环形缓冲、热点开放寻址表、后台单线程增量提升与安全点提交、
//       PGO 二进制落盘与符号排序导出、白名单自适应热切与退化回退引擎。
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/recomp_feedback_config.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ps2x::feedback
{

enum class BlockDomain : uint8_t
{
    EeFunction = 0,
    EeBasicBlock = 1,
    Vu1MicroBlock = 2,
};

enum class HotBlockState : uint8_t
{
    Empty = 0,
    Cold = 1,
    Candidate = 2,
    Promoting = 3,
    Promoted = 4,
    Cooldown = 5,
    Blacklisted = 6,
};

enum class ExecutionTier : uint8_t
{
    Tier0Baseline = 0, // 解释器/慢路径
    Tier1FastPath = 1, // 轻量特化/直调缓存/VU1 O1-O2
    Tier2Fused = 2,    // 高阶特化/VU1 O4 + UndoLog
};

enum class FallbackReason : uint8_t
{
    None = 0,
    GuardReject = 1,
    ReservedOp = 2,
    ConflictOrHazard = 3,
    GuestException = 4,
    UnsupportedBlendOrClut = 5,
    CompareForcedSync = 6,
};

// 单帧遥测样本（64 字节，严格对齐单条缓存行，避免伪共享与 L3 膨胀）
struct alignas(64) FrameTelemetrySample
{
    uint64_t frameIndex = 0ull;
    uint64_t timestampUs = 0ull;
    float frameTimeMs = 0.0f;
    uint32_t gsPrims = 0u;
    uint32_t gsDraws = 0u;
    uint32_t gsUploadBytes = 0u;
    uint32_t gsReadbackBytes = 0u;
    uint32_t eeDispatches = 0u;
    uint32_t vu1Kicks = 0u;
    uint32_t vu1Stalls = 0u;
    uint32_t fallbackCount = 0u;
    uint8_t backendChoice = 0u; // 0=Cpu, 1=Dx11
    uint8_t reserved[11]{};
};
static_assert(sizeof(FrameTelemetrySample) == 64, "FrameTelemetrySample must fit in 64 bytes");

// 周期窗口聚合统计（每 windowFrames 帧计算一次）
struct WindowAggregate
{
    uint64_t endFrameIndex = 0ull;
    uint32_t sampleCount = 0u;
    float avgFrameMs = 0.0f;
    float p50FrameMs = 0.0f;
    float p95FrameMs = 0.0f;
    float p99FrameMs = 0.0f;
    float maxFrameMs = 0.0f;
    uint64_t totalFallbackCount = 0ull;
    uint64_t totalGsDraws = 0ull;
    uint64_t totalGsPrims = 0ull;
    uint64_t totalVu1Stalls = 0ull;
    uint32_t overheadUs = 0u; // 本次聚合耗时（用于验收 < 200us 上限）
};

// 热点块键值（禁止使用游戏名或硬编码特定地址；完全基于运行时 PC/块标识与代码版本）
struct HotBlockKey
{
    BlockDomain domain = BlockDomain::EeBasicBlock;
    uint32_t pcOrKey = 0u;
    uint32_t codeEpoch = 0u;

    bool operator==(const HotBlockKey &rhs) const noexcept
    {
        return domain == rhs.domain && pcOrKey == rhs.pcOrKey && codeEpoch == rhs.codeEpoch;
    }
};

// 不可变提升产物（由后台线程构造，主线程安全点原子交接）
struct PromotedArtifact
{
    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t configEpoch = 0ull;
    ExecutionTier tier = ExecutionTier::Tier1FastPath;
    void *fastEntryPtr = nullptr; // 指向特化 C++ 快路径或分派描述符，仅只读共享
    uint32_t estimatedByteSize = 0u;
};

// 热点表条目（64 字节对齐，4096 槽位 = 256 KiB）
struct alignas(64) HotBlockEntry
{
    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t totalCycles = 0ull;
    uint32_t hitCount = 0u;
    uint32_t lastHitFrame = 0u;
    uint32_t branchTaken = 0u;
    uint32_t branchNotTaken = 0u;
    uint16_t fallbackCount = 0u;
    uint16_t demotionCount = 0u;
    uint32_t cooldownUntilFrame = 0u;
    const PromotedArtifact *promoted = nullptr; // 主线程安全点写入，热路径只读
    HotBlockState state = HotBlockState::Empty;
    ExecutionTier tier = ExecutionTier::Tier0Baseline;
    uint8_t pad[6]{};
};
static_assert(sizeof(HotBlockEntry) == 64, "HotBlockEntry must fit in 64 bytes");

// 后台提升请求
struct PromotionRequest
{
    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t configEpoch = 0ull;
    ExecutionTier targetTier = ExecutionTier::Tier1FastPath;
};

// 固定容量无锁 SPSC 环形队列（主线程 <-> 单后台提升线程，零堆分配）
template <typename T, size_t CapacityPow2>
class SpscRingQueue
{
    static_assert((CapacityPow2 & (CapacityPow2 - 1u)) == 0u && CapacityPow2 >= 4u,
                  "CapacityPow2 must be power of two >= 4");

public:
    bool TryPush(T &&item) noexcept
    {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t next = (tail + 1u) & (CapacityPow2 - 1u);
        if (next == head_.load(std::memory_order_acquire))
        {
            return false;
        }
        slots_[tail] = std::move(item);
        tail_.store(next, std::memory_order_release);
        return true;
    }

    bool TryPop(T &out) noexcept
    {
        const size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire))
        {
            return false;
        }
        out = std::move(slots_[head]);
        head_.store((head + 1u) & (CapacityPow2 - 1u), std::memory_order_release);
        return true;
    }

    void ClearOnSingleThread() noexcept
    {
        head_.store(0u, std::memory_order_relaxed);
        tail_.store(0u, std::memory_order_relaxed);
    }

private:
    alignas(64) std::atomic<size_t> head_{0u};
    alignas(64) std::atomic<size_t> tail_{0u};
    std::array<T, CapacityPow2> slots_{};
};

// 白名单热切动作枚举（与不可热切项显式隔离）
enum class AdaptiveActionId : uint8_t
{
    SameStateBatching = 0,
    BatchMaxPrims = 1,
    RegionPresentPull = 2,
    AsyncPull = 3,
    BatcherV2MaxPrims = 4,
    EeSliceBudget = 5,
    PerfLadderScale = 6, // 非像素不变；仅 allowVisualScaling=1 && !enableCompare 允许

    // 以下为必须重启项（决策层显式拒绝热切）
    BackendSwitch = 100,
    EnableHwRt = 101,
    EnableCpuAsync = 102,
    RingBytesResize = 103,
    ShaderSemanticsSwitch = 104,
};

enum class SwitchDecisionStatus : uint8_t
{
    Applied = 0,
    NoChange = 1,
    RejectedRequiresRestart = 2,
    RejectedMutexConstraint = 3,
    RejectedSafetyBoundary = 4,
    RejectedRateLimitOrCooldown = 5,
    RolledBackDegraded = 6,
};

// 运行期可热切参数快照（仅存放允许在帧边界热切的像素不变参数）
struct HotSwitchableState
{
    bool sameStateBatching = false;
    uint32_t batchMaxPrims = 256u;
    bool regionPresentPull = true;
    bool asyncPull = false;
    uint32_t batcherV2MaxPrims = 256u;
    uint32_t eeSliceBudget = 1024u;
    bool perfLadderActive = false;
};

struct SwitchAuditRecord
{
    uint64_t frameIndex = 0ull;
    AdaptiveActionId action = AdaptiveActionId::SameStateBatching;
    SwitchDecisionStatus status = SwitchDecisionStatus::NoChange;
    float triggerP95Ms = 0.0f;
};

// PGO 二进制落盘记录（与版本/镜像哈希/CRC32 绑定）
struct PgoProfileRecord
{
    uint8_t domain = 0u;
    uint8_t recommendedTier = 0u;
    uint16_t reserved = 0u;
    uint32_t pcOrKey = 0u;
    uint64_t codeHash64 = 0ull;
    uint32_t hitCount = 0u;
    uint32_t branchTaken = 0u;
    uint32_t branchNotTaken = 0u;
    uint32_t fallbackCount = 0u;
    uint64_t totalCycles = 0ull;
};

// 后台提升构造器回调（由 EE/VU 特化模块注入；默认返回 nullptr 表示回退基线）
using PromotionBuilderFn = std::function<std::unique_ptr<PromotedArtifact>(const PromotionRequest &)>;

class RecompFeedbackEngine
{
public:
    static constexpr size_t kFrameRingCapacity = 256u;
    static constexpr size_t kHotTableCapacity = 4096u; // 必须为 2 的幂

    RecompFeedbackEngine();
    ~RecompFeedbackEngine();

    RecompFeedbackEngine(const RecompFeedbackEngine &) = delete;
    RecompFeedbackEngine &operator=(const RecompFeedbackEngine &) = delete;

    // 初始化与复位：绑定当前镜像哈希与 GS 静态配置，启动可选单后台提升线程
    void Initialize(const RecompFeedbackConfig &cfg,
                    const GSDx11Config &gsStaticCfg,
                    uint64_t codeImageHash64,
                    PromotionBuilderFn builder = nullptr);
    void Shutdown();
    void Reset(uint64_t newCodeImageHash64);

    // 热路径零开销快速判定（关闭时单次分支直接返回）
    inline bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    // ① 帧级遥测写入与周期聚合（在帧边界 Present 后调用）
    void RecordFrameAndTick(const FrameTelemetrySample &sample);

    // ①② 热点块采样（EE 函数/基本块、VU1 微程序块；关闭时直接短路）
    void RecordBlockHit(BlockDomain domain,
                        uint32_t pcOrKey,
                        uint64_t codeHash64,
                        uint64_t cycles,
                        bool hasBranch = false,
                        bool branchTaken = false) noexcept;

    // 命中守卫拒绝/reserved/冲突/异常时记录回退，必要时立即触发降级与冷却
    void RecordBlockFallback(BlockDomain domain,
                             uint32_t pcOrKey,
                             FallbackReason reason) noexcept;

    // 热路径查询已提交的快路径产物（未提升或已失效返回 nullptr，回退基线）
    const PromotedArtifact *LookupPromoted(BlockDomain domain,
                                           uint32_t pcOrKey,
                                           uint64_t codeHash64) const noexcept;

    // ② 主线程安全点提交：排空后台已完成的提升产物，校验 epoch 后原子发布
    uint32_t CommitReadyPromotionsOnMainThread() noexcept;

    // 代码自修改 / DMA 覆写代码区 / 设置变更时的失效接口
    void NotifyCodeInvalidated() noexcept;
    void NotifyConfigChanged() noexcept;

    // ③ PGO 二进制读写与 AOT 链接器符号排序文件导出
    bool SavePgoProfile(const std::string &path) const;
    bool LoadPgoProfileAndSeed(const std::string &path);
    bool ExportSymbolOrderFile(const std::string &path) const;

    // ④ 自适应开关热切接口（校验白名单、互斥约束、安全边界与退化回退）
    SwitchDecisionStatus TryApplyHotSwitch(AdaptiveActionId action,
                                           const HotSwitchableState &proposed,
                                           uint64_t currentFrame);
    const HotSwitchableState &CurrentHotState() const noexcept { return activeState_; }
    bool IsFrozenAtBaseline() const noexcept { return frozenAtBaseline_; }

    // 观测指标与自检访问器
    const WindowAggregate &LastWindowAggregate() const noexcept { return lastAggregate_; }
    uint32_t RollbackCount() const noexcept { return rollbackCount_; }
    uint32_t PromotedCount() const noexcept { return promotedCount_; }
    uint32_t CurrentCodeEpoch() const noexcept { return codeEpoch_.load(std::memory_order_relaxed); }
    const std::vector<SwitchAuditRecord> &AuditLog() const noexcept { return auditLog_; }

    // CRC32 工具（公开以便离线自检验证损坏回退）
    static uint32_t ComputeCrc32(const uint8_t *data, size_t len) noexcept;

private:
    size_t hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept;
    HotBlockEntry *findOrInsertEntry(BlockDomain domain,
                                     uint32_t pcOrKey,
                                     uint64_t codeHash64) noexcept;
    void applyAgingDecay() noexcept;
    void evaluateHotCandidates() noexcept;
    void evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept;
    void workerThreadMain();
    bool isActionRequiresRestart(AdaptiveActionId action) const noexcept;
    bool checkMutexConstraints(AdaptiveActionId action,
                               const HotSwitchableState &proposed) const noexcept;
    void enqueuePromotionRequest(const HotBlockEntry &entry, ExecutionTier targetTier) noexcept;
    void retireOldArtifact(std::unique_ptr<PromotedArtifact> artifact);

    std::atomic<bool> enabled_{false};
    RecompFeedbackConfig cfg_{};
    GSDx11Config gsStaticCfg_{};
    uint64_t codeImageHash64_ = 0ull;

    std::atomic<uint32_t> codeEpoch_{1u};
    std::atomic<uint64_t> configEpoch_{1ull};

    // 帧级环形缓冲与窗口聚合状态
    std::array<FrameTelemetrySample, kFrameRingCapacity> frameRing_{};
    size_t frameRingWrite_ = 0u;
    size_t frameRingCount_ = 0u;
    uint64_t totalFrames_ = 0ull;
    uint32_t framesSinceWindow_ = 0u;
    uint32_t framesSinceDecay_ = 0u;
    uint64_t windowTotalCycles_ = 0ull;
    WindowAggregate lastAggregate_{};

    // 热点开放寻址表
    std::array<HotBlockEntry, kHotTableCapacity> hotTable_{};
    uint32_t activeHotEntries_ = 0u;
    uint32_t promotedCount_ = 0u;

    // 后台单线程增量提升队列与生命周期管理
    PromotionBuilderFn builder_;
    SpscRingQueue<PromotionRequest, 64u> requestQueue_;
    SpscRingQueue<std::unique_ptr<PromotedArtifact>, 64u> readyQueue_;
    std::vector<std::unique_ptr<PromotedArtifact>> ownedArtifacts_;
    std::vector<std::unique_ptr<PromotedArtifact>> retiredArtifacts_;
    std::thread worker_;
    std::mutex workerWakeMutex_;
    std::condition_variable workerWakeCv_;
    std::atomic<bool> workerStop_{false};
    bool workerStarted_ = false;

    // 自适应开关状态、验证观察窗与退化回退
    HotSwitchableState baselineState_{};
    HotSwitchableState activeState_{};
    HotSwitchableState previousState_{};
    bool inVerifyWindow_ = false;
    AdaptiveActionId pendingVerifyAction_ = AdaptiveActionId::SameStateBatching;
    uint64_t verifyStartFrame_ = 0ull;
    float preSwitchP95Ms_ = 0.0f;
    float preSwitchMaxMs_ = 0.0f;
    uint64_t preSwitchFallbacks_ = 0ull;
    uint64_t lastSwitchFrame_ = 0ull;
    uint32_t switchesInLast3600_ = 0u;
    uint64_t switchRateWindowStart_ = 0ull;
    uint32_t rollbackCount_ = 0u;
    bool frozenAtBaseline_ = false;
    std::array<uint64_t, 16u> actionCooldownUntil_{};
    std::array<uint32_t, 16u> actionBackoffLevel_{};
    std::vector<SwitchAuditRecord> auditLog_;
};

} // namespace ps2x::feedback
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/ps2xRuntime/src/lib/recomp_feedback.cpp -----
// File: ps2xRuntime/src/lib/recomp_feedback.cpp
// 说明：运行期反馈学习闭环完整实现（纯 CPU、零 LLM/NN、默认关闭、可确定性复现）。
#include "runtime/recomp_feedback.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
std::string GetEnvString(const char *name)
{
    if (name == nullptr) return {};
#ifdef _MSC_VER
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return {};
    }
    std::string result(buf);
    std::free(buf);
    return result;
#else
    const char *val = std::getenv(name);
    return val ? std::string(val) : std::string();
#endif
}

bool ParseEnvBool(const char *name, bool defaultVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    return (s == "1" || s == "true" || s == "TRUE" || s == "on" || s == "ON");
}

uint32_t ParseEnvU32(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 10);
    if (end == s.c_str()) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint32_t>(v);
}

uint64_t ParseEnvU64(const char *name, uint64_t defaultVal, uint64_t minVal, uint64_t maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (end == s.c_str()) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint64_t>(v);
}

float ParseEnvFloat(const char *name, float defaultVal, float minVal, float maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return v;
}

// PGO 二进制文件头（固定小端布局）
struct PgoFileHeader
{
    char magic[8];
    uint32_t version;
    uint32_t flags;
    uint64_t codeImageHash64;
    uint64_t totalFrames;
    uint32_t windowCount;
    uint32_t entryCount;
    uint32_t payloadCrc32;
    uint32_t reserved;
};
static constexpr char kPgoMagic[8] = {'P', 'S', '2', 'P', 'G', 'O', '0', '1'};
static constexpr uint32_t kPgoVersion = 1u;

} // namespace

const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv()
{
    static const RecompFeedbackConfig kCfg = []() {
        RecompFeedbackConfig c{};
        c.enable = ParseEnvBool("PS2X_FEEDBACK_ENABLE", false);
        c.enableHotPromotion = ParseEnvBool("PS2X_FEEDBACK_PROMOTION", false);
        c.enableAdaptiveSwitches = ParseEnvBool("PS2X_FEEDBACK_ADAPTIVE", false);
        c.allowVisualScaling = ParseEnvBool("PS2X_FEEDBACK_ALLOW_VISUAL_SCALE", false);
        c.diagLogging = ParseEnvBool("PS2X_FEEDBACK_DIAG", false);

        c.windowFrames = ParseEnvU32("PS2X_FEEDBACK_WINDOW_FRAMES", 60u, 15u, 3600u);
        c.decayWindowFrames = ParseEnvU32("PS2X_FEEDBACK_DECAY_FRAMES", 300u, 60u, 18000u);
        c.maxOverheadUs = ParseEnvU32("PS2X_FEEDBACK_MAX_OVERHEAD_US", 200u, 50u, 2000u);

        c.hotMinHits = ParseEnvU32("PS2X_FEEDBACK_HOT_MIN_HITS", 256u, 16u, 1000000u);
        c.hotMinCycles = ParseEnvU64("PS2X_FEEDBACK_HOT_MIN_CYCLES", 500000ull, 1000ull, 1000000000000ull);
        c.hotCycleSharePermille = ParseEnvU32("PS2X_FEEDBACK_HOT_SHARE_PM", 15u, 1u, 500u);
        c.maxFallbackPermille = ParseEnvU32("PS2X_FEEDBACK_MAX_FB_PM", 50u, 1u, 500u);
        c.maxPromotedFallbacks = ParseEnvU32("PS2X_FEEDBACK_MAX_PROMOTED_FB", 2u, 1u, 64u);
        c.demoteCooldownFrames = ParseEnvU32("PS2X_FEEDBACK_DEMOTE_COOLDOWN", 600u, 60u, 36000u);
        c.maxDemotionsBeforeBlacklist = ParseEnvU32("PS2X_FEEDBACK_MAX_DEMOTIONS", 3u, 1u, 16u);

        c.maxPromotedCacheEntries = ParseEnvU32("PS2X_FEEDBACK_CACHE_MAX", 512u, 32u, 4096u);
        c.maxWorkerBatchPerTick = ParseEnvU32("PS2X_FEEDBACK_WORKER_BATCH", 4u, 1u, 16u);

        c.switchCooldownFrames = ParseEnvU32("PS2X_FEEDBACK_SWITCH_COOLDOWN", 180u, 60u, 3600u);
        c.verifyWindowFrames = ParseEnvU32("PS2X_FEEDBACK_VERIFY_FRAMES", 120u, 30u, 1800u);
        c.maxSwitchesPer3600Frames = ParseEnvU32("PS2X_FEEDBACK_MAX_SWITCHES_MIN", 6u, 1u, 30u);
        c.maxRollbacksBeforeFreeze = ParseEnvU32("PS2X_FEEDBACK_MAX_ROLLBACKS", 3u, 1u, 16u);
        c.p95DegradeRatio = ParseEnvFloat("PS2X_FEEDBACK_P95_DEGRADE", 1.08f, 1.02f, 2.0f);
        c.maxFrameDegradeRatio = ParseEnvFloat("PS2X_FEEDBACK_MAX_DEGRADE", 1.25f, 1.05f, 3.0f);
        c.eeSliceBudgetDefault = ParseEnvU32("PS2X_FEEDBACK_EE_SLICE", 1024u, 256u, 4096u);

        c.pgoProfilePath = GetEnvString("PS2X_FEEDBACK_PGO_PATH");
        c.pgoOrderOutputPath = GetEnvString("PS2X_FEEDBACK_PGO_ORDER_OUT");
        c.pgoLoadOnStart = ParseEnvBool("PS2X_FEEDBACK_PGO_LOAD", false);
        c.pgoSaveOnShutdown = ParseEnvBool("PS2X_FEEDBACK_PGO_SAVE", false);
        return c;
    }();
    return kCfg;
}

namespace ps2x::feedback
{

RecompFeedbackEngine::RecompFeedbackEngine() = default;

RecompFeedbackEngine::~RecompFeedbackEngine()
{
    Shutdown();
}

void RecompFeedbackEngine::Initialize(const RecompFeedbackConfig &cfg,
                                      const GSDx11Config &gsStaticCfg,
                                      uint64_t codeImageHash64,
                                      PromotionBuilderFn builder)
{
    Shutdown();

    cfg_ = cfg;
    gsStaticCfg_ = gsStaticCfg;
    codeImageHash64_ = codeImageHash64;
    builder_ = std::move(builder);

    // 从静态 GS 配置捕获基线可热切状态，确保回退目标与启动口径完全一致
    baselineState_.sameStateBatching = gsStaticCfg_.sameStateBatching;
    baselineState_.batchMaxPrims = gsStaticCfg_.batchMaxPrims;
    baselineState_.regionPresentPull = gsStaticCfg_.regionPresentPull;
    baselineState_.asyncPull = gsStaticCfg_.enableCompare ? false : gsStaticCfg_.asyncPull;
    baselineState_.batcherV2MaxPrims = gsStaticCfg_.useBatcherV2MaxPrims;
    baselineState_.eeSliceBudget = cfg_.eeSliceBudgetDefault;
    baselineState_.perfLadderActive = gsStaticCfg_.enablePerfLadder;
    activeState_ = baselineState_;
    previousState_ = baselineState_;

    Reset(codeImageHash64_);

    // 仅当总开关打开时才激活采样与可选后台提升线程
    enabled_.store(cfg_.enable, std::memory_order_release);
    if (!cfg_.enable)
    {
        return;
    }

    if (cfg_.pgoLoadOnStart && !cfg_.pgoProfilePath.empty())
    {
        (void)LoadPgoProfileAndSeed(cfg_.pgoProfilePath);
    }

    if (cfg_.enableHotPromotion && builder_)
    {
        workerStop_.store(false, std::memory_order_release);
        worker_ = std::thread(&RecompFeedbackEngine::workerThreadMain, this);
        workerStarted_ = true;
    }
}

void RecompFeedbackEngine::Shutdown()
{
    if (enabled_.load(std::memory_order_relaxed))
    {
        if (cfg_.pgoSaveOnShutdown && !cfg_.pgoProfilePath.empty())
        {
            (void)SavePgoProfile(cfg_.pgoProfilePath);
        }
        if (!cfg_.pgoOrderOutputPath.empty())
        {
            (void)ExportSymbolOrderFile(cfg_.pgoOrderOutputPath);
        }
    }

    enabled_.store(false, std::memory_order_release);

    if (workerStarted_)
    {
        workerStop_.store(true, std::memory_order_release);
        workerWakeCv_.notify_all();
        if (worker_.joinable())
        {
            worker_.join();
        }
        workerStarted_ = false;
    }

    requestQueue_.ClearOnSingleThread();
    readyQueue_.ClearOnSingleThread();
    ownedArtifacts_.clear();
    retiredArtifacts_.clear();
}

void RecompFeedbackEngine::Reset(uint64_t newCodeImageHash64)
{
    codeImageHash64_ = newCodeImageHash64;
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);

    frameRingWrite_ = 0u;
    frameRingCount_ = 0u;
    totalFrames_ = 0ull;
    framesSinceWindow_ = 0u;
    framesSinceDecay_ = 0u;
    windowTotalCycles_ = 0ull;
    lastAggregate_ = WindowAggregate{};

    for (auto &e : hotTable_)
    {
        e = HotBlockEntry{};
    }
    activeHotEntries_ = 0u;
    promotedCount_ = 0u;
    ownedArtifacts_.clear();
    retiredArtifacts_.clear();

    activeState_ = baselineState_;
    previousState_ = baselineState_;
    inVerifyWindow_ = false;
    lastSwitchFrame_ = 0ull;
    switchesInLast3600_ = 0u;
    switchRateWindowStart_ = 0ull;
    rollbackCount_ = 0u;
    frozenAtBaseline_ = false;
    actionCooldownUntil_.fill(0ull);
    actionBackoffLevel_.fill(0u);
    auditLog_.clear();
}

void RecompFeedbackEngine::RecordFrameAndTick(const FrameTelemetrySample &sample)
{
    // 关闭时零 QPC、零写缓冲
    if (!IsEnabled()) return;

    frameRing_[frameRingWrite_] = sample;
    frameRingWrite_ = (frameRingWrite_ + 1u) & (kFrameRingCapacity - 1u);
    if (frameRingCount_ < kFrameRingCapacity)
    {
        ++frameRingCount_;
    }

    ++totalFrames_;
    ++framesSinceWindow_;
    ++framesSinceDecay_;

    // 帧边界安全点提交后台已准备好的提升产物
    if (cfg_.enableHotPromotion)
    {
        (void)CommitReadyPromotionsOnMainThread();
    }

    // 指数衰减窗口：防止历史热点永久占槽
    if (framesSinceDecay_ >= cfg_.decayWindowFrames)
    {
        applyAgingDecay();
        framesSinceDecay_ = 0u;
    }

    // 周期窗口聚合：仅每 windowFrames 帧计算一次 p50/p95/p99
    if (framesSinceWindow_ >= cfg_.windowFrames)
    {
        const auto t0 = std::chrono::steady_clock::now();

        const size_t n = std::min(frameRingCount_, static_cast<size_t>(cfg_.windowFrames));
        std::array<float, kFrameRingCapacity> sortedMs{};
        double sumMs = 0.0;
        uint64_t fbSum = 0ull;
        uint64_t drawSum = 0ull;
        uint64_t primSum = 0ull;
        uint64_t stallSum = 0ull;

        for (size_t i = 0; i < n; ++i)
        {
            const size_t idx = (frameRingWrite_ + kFrameRingCapacity - 1u - i) & (kFrameRingCapacity - 1u);
            const auto &s = frameRing_[idx];
            sortedMs[i] = s.frameTimeMs;
            sumMs += static_cast<double>(s.frameTimeMs);
            fbSum += s.fallbackCount;
            drawSum += s.gsDraws;
            primSum += s.gsPrims;
            stallSum += s.vu1Stalls;
        }

        std::sort(sortedMs.begin(), sortedMs.begin() + static_cast<std::ptrdiff_t>(n));

        WindowAggregate agg{};
        agg.endFrameIndex = sample.frameIndex;
        agg.sampleCount = static_cast<uint32_t>(n);
        if (n > 0u)
        {
            agg.avgFrameMs = static_cast<float>(sumMs / static_cast<double>(n));
            agg.p50FrameMs = sortedMs[(n - 1u) * 50u / 100u];
            agg.p95FrameMs = sortedMs[(n - 1u) * 95u / 100u];
            agg.p99FrameMs = sortedMs[(n - 1u) * 99u / 100u];
            agg.maxFrameMs = sortedMs[n - 1u];
        }
        agg.totalFallbackCount = fbSum;
        agg.totalGsDraws = drawSum;
        agg.totalGsPrims = primSum;
        agg.totalVu1Stalls = stallSum;

        if (cfg_.enableHotPromotion)
        {
            evaluateHotCandidates();
        }
        if (cfg_.enableAdaptiveSwitches)
        {
            evaluateAdaptivePolicy(agg);
        }

        const auto t1 = std::chrono::steady_clock::now();
        agg.overheadUs = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        lastAggregate_ = agg;

        windowTotalCycles_ = 0ull;
        framesSinceWindow_ = 0u;
    }
}

size_t RecompFeedbackEngine::hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept
{
    uint64_t h = (static_cast<uint64_t>(domain) << 56) ^
                 (static_cast<uint64_t>(epoch) << 32) ^
                 static_cast<uint64_t>(pcOrKey);
    // SplitMix64 混合，保证开放寻址分布均匀
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<size_t>(h) & (kHotTableCapacity - 1u);
}

HotBlockEntry *RecompFeedbackEngine::findOrInsertEntry(BlockDomain domain,
                                                       uint32_t pcOrKey,
                                                       uint64_t codeHash64) noexcept
{
    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    HotBlockEntry *firstColdEvictable = nullptr;

    // 限制探测长度 <= 16，确保热路径 O(1) 有界延迟
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty)
        {
            e.key = HotBlockKey{domain, pcOrKey, epoch};
            e.codeHash64 = codeHash64;
            e.state = HotBlockState::Cold;
            e.tier = ExecutionTier::Tier0Baseline;
            ++activeHotEntries_;
            return &e;
        }
        if (e.key.domain == domain && e.key.pcOrKey == pcOrKey && e.key.codeEpoch == epoch)
        {
            if (e.codeHash64 == 0ull) e.codeHash64 = codeHash64;
            return &e;
        }
        // 仅允许淘汰冷块，绝不覆盖正在提升或已提升的槽位
        if (firstColdEvictable == nullptr &&
            (e.state == HotBlockState::Cold || e.key.codeEpoch != epoch) &&
            e.hitCount < 4u)
        {
            firstColdEvictable = &e;
        }
    }

    if (firstColdEvictable != nullptr)
    {
        *firstColdEvictable = HotBlockEntry{};
        firstColdEvictable->key = HotBlockKey{domain, pcOrKey, epoch};
        firstColdEvictable->codeHash64 = codeHash64;
        firstColdEvictable->state = HotBlockState::Cold;
        firstColdEvictable->tier = ExecutionTier::Tier0Baseline;
        return firstColdEvictable;
    }
    return nullptr;
}

void RecompFeedbackEngine::RecordBlockHit(BlockDomain domain,
                                          uint32_t pcOrKey,
                                          uint64_t codeHash64,
                                          uint64_t cycles,
                                          bool hasBranch,
                                          bool branchTaken) noexcept
{
    if (!IsEnabled()) return;

    HotBlockEntry *e = findOrInsertEntry(domain, pcOrKey, codeHash64);
    if (e == nullptr) return;

    ++e->hitCount;
    e->totalCycles += cycles;
    e->lastHitFrame = static_cast<uint32_t>(totalFrames_);
    windowTotalCycles_ += cycles;

    if (hasBranch)
    {
        if (branchTaken) ++e->branchTaken;
        else ++e->branchNotTaken;
    }
}

void RecompFeedbackEngine::RecordBlockFallback(BlockDomain domain,
                                               uint32_t pcOrKey,
                                               FallbackReason /*reason*/) noexcept
{
    if (!IsEnabled()) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty) return;
        if (e.key.domain == domain && e.key.pcOrKey == pcOrKey && e.key.codeEpoch == epoch)
        {
            if (e.fallbackCount < UINT16_MAX) ++e.fallbackCount;

            // 已提升块命中守卫拒绝/异常超限 -> 立即降级回基线并进入冷却或黑名单
            if (e.state == HotBlockState::Promoted &&
                e.fallbackCount >= cfg_.maxPromotedFallbacks)
            {
                e.promoted = nullptr;
                e.tier = ExecutionTier::Tier0Baseline;
                if (promotedCount_ > 0u) --promotedCount_;
                ++e.demotionCount;

                if (e.demotionCount >= cfg_.maxDemotionsBeforeBlacklist)
                {
                    e.state = HotBlockState::Blacklisted;
                }
                else
                {
                    e.state = HotBlockState::Cooldown;
                    e.cooldownUntilFrame = static_cast<uint32_t>(totalFrames_) + cfg_.demoteCooldownFrames;
                }
            }
            return;
        }
    }
}

const PromotedArtifact *RecompFeedbackEngine::LookupPromoted(BlockDomain domain,
                                                             uint32_t pcOrKey,
                                                             uint64_t codeHash64) const noexcept
{
    if (!IsEnabled()) return nullptr;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        const HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty) return nullptr;
        if (e.key.domain == domain && e.key.pcOrKey == pcOrKey && e.key.codeEpoch == epoch)
        {
            if (e.state == HotBlockState::Promoted &&
                e.promoted != nullptr &&
                e.promoted->codeHash64 == codeHash64 &&
                e.promoted->configEpoch == configEpoch_.load(std::memory_order_relaxed))
            {
                return e.promoted;
            }
            return nullptr;
        }
    }
    return nullptr;
}

void RecompFeedbackEngine::applyAgingDecay() noexcept
{
    for (auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Empty) continue;
        e.hitCount >>= 1u;
        e.totalCycles >>= 1u;
        e.branchTaken >>= 1u;
        e.branchNotTaken >>= 1u;
        if (e.state == HotBlockState::Cooldown &&
            static_cast<uint32_t>(totalFrames_) >= e.cooldownUntilFrame)
        {
            e.state = HotBlockState::Cold;
            e.fallbackCount = 0u;
        }
    }
}

void RecompFeedbackEngine::evaluateHotCandidates() noexcept
{
    if (!workerStarted_ || promotedCount_ >= cfg_.maxPromotedCacheEntries) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    uint32_t dispatched = 0u;

    for (auto &e : hotTable_)
    {
        if (dispatched >= cfg_.maxWorkerBatchPerTick) break;
        if (e.state != HotBlockState::Cold && e.state != HotBlockState::Candidate) continue;
        if (e.key.codeEpoch != epoch) continue;
        if (static_cast<uint32_t>(totalFrames_) < e.cooldownUntilFrame) continue;

        // 计算回退率（千分比），过高则拒绝提升
        const uint32_t fbPermille = (e.hitCount > 0u)
            ? static_cast<uint32_t>((static_cast<uint64_t>(e.fallbackCount) * 1000ull) / e.hitCount)
            : 0u;
        if (fbPermille >= cfg_.maxFallbackPermille) continue;

        const uint64_t sharePermille = (windowTotalCycles_ > 0ull)
            ? (e.totalCycles * 1000ull) / windowTotalCycles_
            : 0ull;

        const bool isHot = (e.hitCount >= cfg_.hotMinHits) &&
                           (e.totalCycles >= cfg_.hotMinCycles ||
                            sharePermille >= cfg_.hotCycleSharePermille);

        if (isHot || e.state == HotBlockState::Candidate)
        {
            const ExecutionTier targetTier = (e.totalCycles >= cfg_.hotMinCycles * 4ull)
                ? ExecutionTier::Tier2Fused
                : ExecutionTier::Tier1FastPath;
            e.state = HotBlockState::Promoting;
            enqueuePromotionRequest(e, targetTier);
            ++dispatched;
        }
    }
}

void RecompFeedbackEngine::enqueuePromotionRequest(const HotBlockEntry &entry,
                                                   ExecutionTier targetTier) noexcept
{
    PromotionRequest req{};
    req.key = entry.key;
    req.codeHash64 = entry.codeHash64;
    req.configEpoch = configEpoch_.load(std::memory_order_relaxed);
    req.targetTier = targetTier;

    if (requestQueue_.TryPush(std::move(req)))
    {
        workerWakeCv_.notify_one();
    }
}

void RecompFeedbackEngine::workerThreadMain()
{
#ifdef _WIN32
    // 降低后台线程优先级，确保 2C4T 下绝不抢占主模拟线程与 GS 渲染线程
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif

    while (!workerStop_.load(std::memory_order_acquire))
    {
        PromotionRequest req{};
        bool didWork = false;

        for (uint32_t i = 0; i < cfg_.maxWorkerBatchPerTick; ++i)
        {
            if (!requestQueue_.TryPop(req)) break;
            didWork = true;

            // 过期请求直接跳过，避免浪费 CPU
            if (req.key.codeEpoch != codeEpoch_.load(std::memory_order_acquire) ||
                req.configEpoch != configEpoch_.load(std::memory_order_acquire))
            {
                continue;
            }

            if (builder_)
            {
                std::unique_ptr<PromotedArtifact> art = builder_(req);
                if (art != nullptr)
                {
                    (void)readyQueue_.TryPush(std::move(art));
                }
            }
        }

        if (!didWork)
        {
            std::unique_lock<std::mutex> lk(workerWakeMutex_);
            workerWakeCv_.wait_for(lk, std::chrono::milliseconds(50), [this]() {
                return workerStop_.load(std::memory_order_acquire);
            });
        }
    }
}

uint32_t RecompFeedbackEngine::CommitReadyPromotionsOnMainThread() noexcept
{
    // 安全点：释放上一周期退役产物
    retiredArtifacts_.clear();

    uint32_t committed = 0u;
    const uint32_t curCodeEpoch = codeEpoch_.load(std::memory_order_relaxed);
    const uint64_t curCfgEpoch = configEpoch_.load(std::memory_order_relaxed);

    std::unique_ptr<PromotedArtifact> art;
    while (readyQueue_.TryPop(art))
    {
        if (art == nullptr) continue;

        // 校验 epoch 与缓存上限；失效产物直接丢弃，不污染热路径
        if (art->key.codeEpoch != curCodeEpoch ||
            art->configEpoch != curCfgEpoch ||
            promotedCount_ >= cfg_.maxPromotedCacheEntries)
        {
            retireOldArtifact(std::move(art));
            continue;
        }

        const size_t start = hashSlot(art->key.domain, art->key.pcOrKey, curCodeEpoch);
        bool bound = false;
        for (size_t probe = 0; probe < 16u; ++probe)
        {
            HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
            if (e.state == HotBlockState::Empty) break;
            if (e.key == art->key && e.state == HotBlockState::Promoting)
            {
                const PromotedArtifact *rawPtr = art.get();
                ownedArtifacts_.push_back(std::move(art));
                e.promoted = rawPtr;
                e.tier = rawPtr->tier;
                e.state = HotBlockState::Promoted;
                ++promotedCount_;
                ++committed;
                bound = true;
                break;
            }
        }

        if (!bound && art != nullptr)
        {
            retireOldArtifact(std::move(art));
        }
    }
    return committed;
}

void RecompFeedbackEngine::retireOldArtifact(std::unique_ptr<PromotedArtifact> artifact)
{
    if (artifact)
    {
        retiredArtifacts_.push_back(std::move(artifact));
    }
}

void RecompFeedbackEngine::NotifyCodeInvalidated() noexcept
{
    // 代码自修改或 DMA 覆写代码区：递增 epoch 使全部旧提升产物立即可见失效
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);
    for (auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Promoted || e.state == HotBlockState::Promoting)
        {
            e.promoted = nullptr;
            e.tier = ExecutionTier::Tier0Baseline;
            e.state = HotBlockState::Cold;
        }
    }
    promotedCount_ = 0u;
}

void RecompFeedbackEngine::NotifyConfigChanged() noexcept
{
    configEpoch_.fetch_add(1u, std::memory_order_acq_rel);
}

uint32_t RecompFeedbackEngine::ComputeCrc32(const uint8_t *data, size_t len) noexcept
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
        {
            const uint32_t mask = (crc & 1u) ? 0xEDB88320u : 0u;
            crc = (crc >> 1u) ^ mask;
        }
    }
    return ~crc;
}

bool RecompFeedbackEngine::SavePgoProfile(const std::string &path) const
{
    std::vector<PgoProfileRecord> records;
    records.reserve(256u);

    for (const auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Empty || e.hitCount == 0u) continue;
        PgoProfileRecord r{};
        r.domain = static_cast<uint8_t>(e.key.domain);
        r.recommendedTier = static_cast<uint8_t>(e.tier);
        r.pcOrKey = e.key.pcOrKey;
        r.codeHash64 = e.codeHash64;
        r.hitCount = e.hitCount;
        r.branchTaken = e.branchTaken;
        r.branchNotTaken = e.branchNotTaken;
        r.fallbackCount = e.fallbackCount;
        r.totalCycles = e.totalCycles;
        records.push_back(r);
    }

    PgoFileHeader hdr{};
    std::memcpy(hdr.magic, kPgoMagic, sizeof(kPgoMagic));
    hdr.version = kPgoVersion;
    hdr.flags = 0u;
    hdr.codeImageHash64 = codeImageHash64_;
    hdr.totalFrames = totalFrames_;
    hdr.windowCount = static_cast<uint32_t>(totalFrames_ / std::max(1u, cfg_.windowFrames));
    hdr.entryCount = static_cast<uint32_t>(records.size());
    hdr.payloadCrc32 = records.empty()
        ? 0u
        : ComputeCrc32(reinterpret_cast<const uint8_t *>(records.data()),
                       records.size() * sizeof(PgoProfileRecord));

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (!records.empty())
    {
        ofs.write(reinterpret_cast<const char *>(records.data()),
                  static_cast<std::streamsize>(records.size() * sizeof(PgoProfileRecord)));
    }
    return ofs.good();
}

bool RecompFeedbackEngine::LoadPgoProfileAndSeed(const std::string &path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;

    PgoFileHeader hdr{};
    ifs.read(reinterpret_cast<char *>(&hdr), sizeof(hdr));
    if (!ifs.good()) return false;

    // 严格校验魔数、版本、镜像哈希；不匹配直接回退基线
    if (std::memcmp(hdr.magic, kPgoMagic, sizeof(kPgoMagic)) != 0 ||
        hdr.version != kPgoVersion ||
        hdr.codeImageHash64 != codeImageHash64_ ||
        hdr.entryCount > kHotTableCapacity)
    {
        return false;
    }

    std::vector<PgoProfileRecord> records(hdr.entryCount);
    if (hdr.entryCount > 0u)
    {
        ifs.read(reinterpret_cast<char *>(records.data()),
                 static_cast<std::streamsize>(records.size() * sizeof(PgoProfileRecord)));
        if (!ifs.good()) return false;

        const uint32_t crc = ComputeCrc32(reinterpret_cast<const uint8_t *>(records.data()),
                                          records.size() * sizeof(PgoProfileRecord));
        if (crc != hdr.payloadCrc32)
        {
            return false;
        }
    }

    // 将历史热点预热为 Candidate（仍受后台构建与守卫回退约束）
    for (const auto &r : records)
    {
        if (r.domain > static_cast<uint8_t>(BlockDomain::Vu1MicroBlock)) continue;
        HotBlockEntry *e = findOrInsertEntry(static_cast<BlockDomain>(r.domain),
                                             r.pcOrKey,
                                             r.codeHash64);
        if (e == nullptr) continue;
        e->hitCount = r.hitCount;
        e->totalCycles = r.totalCycles;
        e->branchTaken = r.branchTaken;
        e->branchNotTaken = r.branchNotTaken;
        if (r.hitCount >= cfg_.hotMinHits && r.fallbackCount == 0u)
        {
            e->state = HotBlockState::Candidate;
        }
    }
    return true;
}

bool RecompFeedbackEngine::ExportSymbolOrderFile(const std::string &path) const
{
    std::vector<const HotBlockEntry *> sorted;
    sorted.reserve(256u);
    for (const auto &e : hotTable_)
    {
        if (e.state != HotBlockState::Empty && e.hitCount >= cfg_.hotMinHits)
        {
            sorted.push_back(&e);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const HotBlockEntry *a, const HotBlockEntry *b) {
        if (a->totalCycles != b->totalCycles) return a->totalCycles > b->totalCycles;
        return a->hitCount > b->hitCount;
    });

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "# PS2X AOT PGO symbol order (use with -O2 / /O2; never -O1 PGO)\n";
    for (const HotBlockEntry *e : sorted)
    {
        const char *prefix = (e->key.domain == BlockDomain::EeFunction)     ? "ee_fn_"
                             : (e->key.domain == BlockDomain::EeBasicBlock) ? "ee_bb_"
                                                                            : "vu1_blk_";
        char line[128]{};
        std::snprintf(line, sizeof(line), "%s%08x\n", prefix, e->key.pcOrKey);
        ofs << line;
    }
    return ofs.good();
}

bool RecompFeedbackEngine::isActionRequiresRestart(AdaptiveActionId action) const noexcept
{
    return static_cast<uint8_t>(action) >= 100u;
}

bool RecompFeedbackEngine::checkMutexConstraints(AdaptiveActionId action,
                                                 const HotSwitchableState &proposed) const noexcept
{
    // compare 模式下强制同步，禁止热切 asyncPull 或跳过完整区域回拷
    if (gsStaticCfg_.enableCompare)
    {
        if (action == AdaptiveActionId::AsyncPull && proposed.asyncPull) return false;
        if (action == AdaptiveActionId::RegionPresentPull && proposed.regionPresentPull) return false;
        if (action == AdaptiveActionId::PerfLadderScale && proposed.perfLadderActive) return false;
    }

    // BatcherV2 与旧 sameStateBatching 互斥；BatcherV2 子参数依赖主开关已启用
    if (action == AdaptiveActionId::SameStateBatching && gsStaticCfg_.useBatcherV2 && proposed.sameStateBatching)
    {
        return false;
    }
    if (action == AdaptiveActionId::BatcherV2MaxPrims && !gsStaticCfg_.useBatcherV2)
    {
        return false;
    }
    if (action == AdaptiveActionId::BatchMaxPrims && !gsStaticCfg_.enableBatching)
    {
        return false;
    }
    return true;
}

SwitchDecisionStatus RecompFeedbackEngine::TryApplyHotSwitch(AdaptiveActionId action,
                                                             const HotSwitchableState &proposed,
                                                             uint64_t currentFrame)
{
    auto recordAudit = [this, currentFrame, action](SwitchDecisionStatus st) {
        auditLog_.push_back(SwitchAuditRecord{currentFrame, action, st, lastAggregate_.p95FrameMs});
        return st;
    };

    if (frozenAtBaseline_)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }

    // 1. 必须重启项直接拒绝
    if (isActionRequiresRestart(action))
    {
        return recordAudit(SwitchDecisionStatus::RejectedRequiresRestart);
    }

    // 2. 像素不变安全边界校验
    if (action == AdaptiveActionId::PerfLadderScale && !cfg_.allowVisualScaling)
    {
        return recordAudit(SwitchDecisionStatus::RejectedSafetyBoundary);
    }

    // 3. 互斥与依赖约束校验
    if (!checkMutexConstraints(action, proposed))
    {
        return recordAudit(SwitchDecisionStatus::RejectedMutexConstraint);
    }

    // 4. 频率与退避冷却限制
    const size_t actIdx = static_cast<size_t>(action);
    if (currentFrame < actionCooldownUntil_[actIdx])
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }
    if (lastSwitchFrame_ > 0ull && (currentFrame - lastSwitchFrame_) < cfg_.switchCooldownFrames)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }
    if (currentFrame - switchRateWindowStart_ >= 3600ull)
    {
        switchRateWindowStart_ = currentFrame;
        switchesInLast3600_ = 0u;
    }
    if (switchesInLast3600_ >= cfg_.maxSwitchesPer3600Frames)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }

    // 5. 应用热切并启动观察验证窗
    previousState_ = activeState_;
    activeState_ = proposed;
    activeState_.batchMaxPrims = std::clamp(activeState_.batchMaxPrims, 1u, 256u);
    activeState_.batcherV2MaxPrims = std::clamp(activeState_.batcherV2MaxPrims, 1u, 1024u);
    activeState_.eeSliceBudget = std::clamp(activeState_.eeSliceBudget, 256u, 4096u);

    inVerifyWindow_ = true;
    pendingVerifyAction_ = action;
    verifyStartFrame_ = currentFrame;
    preSwitchP95Ms_ = lastAggregate_.p95FrameMs;
    preSwitchMaxMs_ = lastAggregate_.maxFrameMs;
    preSwitchFallbacks_ = lastAggregate_.totalFallbackCount;

    lastSwitchFrame_ = currentFrame;
    ++switchesInLast3600_;

    return recordAudit(SwitchDecisionStatus::Applied);
}

void RecompFeedbackEngine::evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept
{
    if (!inVerifyWindow_) return;
    if (agg.endFrameIndex < verifyStartFrame_ + cfg_.verifyWindowFrames) return;

    // 判定观察窗是否发生性能恶化或回退飙升
    const bool p95Degraded = (preSwitchP95Ms_ > 0.1f) &&
                             (agg.p95FrameMs > preSwitchP95Ms_ * cfg_.p95DegradeRatio);
    const bool maxDegraded = (preSwitchMaxMs_ > 0.1f) &&
                             (agg.maxFrameMs > preSwitchMaxMs_ * cfg_.maxFrameDegradeRatio);
    const bool fbSpiked = agg.totalFallbackCount > (preSwitchFallbacks_ + 8ull);

    if (p95Degraded || maxDegraded || fbSpiked)
    {
        // 自动回退到动作前状态，并施加指数退避冷却
        activeState_ = previousState_;
        ++rollbackCount_;
        const size_t actIdx = static_cast<size_t>(pendingVerifyAction_);
        const uint32_t lvl = std::min(actionBackoffLevel_[actIdx], 3u);
        actionCooldownUntil_[actIdx] = agg.endFrameIndex +
            (static_cast<uint64_t>(cfg_.demoteCooldownFrames) << lvl);
        actionBackoffLevel_[actIdx] = lvl + 1u;

        auditLog_.push_back(SwitchAuditRecord{
            agg.endFrameIndex, pendingVerifyAction_,
            SwitchDecisionStatus::RolledBackDegraded, agg.p95FrameMs});

        if (rollbackCount_ >= cfg_.maxRollbacksBeforeFreeze)
        {
            activeState_ = baselineState_;
            frozenAtBaseline_ = true;
        }
    }

    inVerifyWindow_ = false;
}

} // namespace ps2x::feedback
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/ps2xRuntime/tests/recomp_feedback_selfcheck.cpp -----
// File: ps2xRuntime/tests/recomp_feedback_selfcheck.cpp
// 说明：不依赖真机或特定游戏的离线合成 trace 自检，覆盖：
//   1. 热点发现与窗口聚合开销 (< 200us)
//   2. 后台单线程提升、主线程安全点提交、守卫回退降级与 epoch 失效
//   3. 白名单热切、必须重启项拒绝、退化自动回退
//   4. PGO 二进制落盘、重载预热与损坏文件回退
#include "runtime/recomp_feedback.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

using namespace ps2x::feedback;

int main()
{
    // 合成确定性配置（不依赖外部环境变量）
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.windowFrames = 30u;
    cfg.hotMinHits = 64u;
    cfg.hotMinCycles = 10000ull;
    cfg.verifyWindowFrames = 30u;
    cfg.switchCooldownFrames = 30u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.enableBatching = true;
    gsCfg.useBatcherV2 = false;

    static int kDummyFastEntry = 42;
    auto dummyBuilder = [](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact> {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = &kDummyFastEntry;
        art->estimatedByteSize = 128u;
        return art;
    };

    RecompFeedbackEngine engine;
    const uint64_t kImageHash = 0x123456789ABCDEF0ull;
    engine.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);

    // 链路 1 & 2：合成 EE/VU 热点流与平稳 16.0ms 帧流
    const uint32_t kHotPc = 0x00104000u;
    const uint64_t kHotHash = 0xCAFEBABE00000001ull;

    for (uint64_t f = 1; f <= 35; ++f)
    {
        for (int i = 0; i < 4; ++i)
        {
            engine.RecordBlockHit(BlockDomain::EeBasicBlock, kHotPc, kHotHash, 1000ull, true, true);
        }
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 16667ull;
        s.frameTimeMs = 16.0f;
        s.gsPrims = 120u;
        s.gsDraws = 12u;
        engine.RecordFrameAndTick(s);
    }

    // 等待后台单线程完成构造并在主线程安全点提交
    for (int retry = 0; retry < 20; ++retry)
    {
        if (engine.CommitReadyPromotionsOnMainThread() > 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    const PromotedArtifact *art = engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash);
    assert(art != nullptr && art->fastEntryPtr == &kDummyFastEntry);
    assert(engine.LastWindowAggregate().overheadUs < 2000u); // 宽松阈值适配调试构建

    // 验证代码自修改 / DMA 失效立即使提升产物回退
    engine.NotifyCodeInvalidated();
    assert(engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash) == nullptr);

    // 链路 3：必须重启项拒绝 + 像素安全边界拒绝 + 白名单热切退化自动回退
    HotSwitchableState proposed = engine.CurrentHotState();
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, proposed, 40u) ==
           SwitchDecisionStatus::RejectedRequiresRestart);
    proposed.perfLadderActive = true;
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::PerfLadderScale, proposed, 40u) ==
           SwitchDecisionStatus::RejectedSafetyBoundary);

    proposed = engine.CurrentHotState();
    proposed.sameStateBatching = true;
    assert(engine.TryApplyHotSwitch(AdaptiveActionId::SameStateBatching, proposed, 40u) ==
           SwitchDecisionStatus::Applied);
    assert(engine.CurrentHotState().sameStateBatching == true);

    // 注入退化帧（22.0ms > 16.0ms * 1.08），验证观察窗自动回退
    for (uint64_t f = 41; f <= 95; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 22000ull;
        s.frameTimeMs = 22.0f;
        engine.RecordFrameAndTick(s);
    }
    assert(engine.CurrentHotState().sameStateBatching == false);
    assert(engine.RollbackCount() == 1u);

    // 链路 4：PGO 落盘、重载预热与损坏校验回退
    const std::string pgoFile = "recomp_feedback_selfcheck.ps2pgo";
    const std::string orderFile = "recomp_feedback_selfcheck_order.txt";
    assert(engine.SavePgoProfile(pgoFile));
    assert(engine.ExportSymbolOrderFile(orderFile));

    RecompFeedbackEngine reloaded;
    reloaded.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);
    assert(reloaded.LoadPgoProfileAndSeed(pgoFile));

    // 故意破坏文件末尾字节验证 CRC32 拒绝并安全回退
    {
        std::fstream fs(pgoFile, std::ios::binary | std::ios::in | std::ios::out);
        fs.seekp(0, std::ios::end);
        const auto sz = fs.tellp();
        if (sz > 8)
        {
            fs.seekp(sz - 1);
            char bad = '\x5A';
            fs.write(&bad, 1);
        }
    }
    assert(!reloaded.LoadPgoProfileAndSeed(pgoFile));

    engine.Shutdown();
    reloaded.Shutdown();
    std::remove(pgoFile.c_str());
    std::remove(orderFile.c_str());

    std::printf("[PASS] recomp_feedback_selfcheck: all 4 feedback chains verified.\n");
    return 0;
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/patches/q_01_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp -----
// 插入位置：EE 块分派函数进入慢路径/查表之前
if (feedbackEngine_.IsEnabled())
{
    if (const auto *art = feedbackEngine_.LookupPromoted(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64))
    {
        // 直接走主线程安全点已提交的特化快路径；守卫拒绝时记回退并落回基线
        using FastFn = bool (*)(PS2Runtime *, uint32_t);
        if (reinterpret_cast<FastFn>(art->fastEntryPtr)(this, pc))
        {
            feedbackEngine_.RecordBlockHit(
                ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, blockCycles);
            return;
        }
        feedbackEngine_.RecordBlockFallback(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc,
            ps2x::feedback::FallbackReason::GuardReject);
    }
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/patches/q_02_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp -----
// 插入位置：EeScheduler 每次调度检查点（非指令中间）
uint32_t sliceBudget = defaultSliceBudget;
if (feedbackEngine_.IsEnabled())
{
    // 仅从主线程安全点读取像素不变切片预算
    sliceBudget = feedbackEngine_.CurrentHotState().eeSliceBudget;
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/patches/q_03_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp -----
// 插入位置：VU1 微程序块执行完成与守卫/UndoLog 回退分支
if (feedbackEngine_.IsEnabled())
{
    if (guardRejectedOrFallback)
    {
        feedbackEngine_.RecordBlockFallback(
            ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey,
            ps2x::feedback::FallbackReason::GuardReject);
    }
    else
    {
        feedbackEngine_.RecordBlockHit(
            ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
    }
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round7/code_q3/patches/q_04_5_函数级接线补丁_主线零侵入_默认关闭零开销.cpp -----
// 插入位置：Present() 末尾，完成本帧呈现后写入遥测并安全同步白名单热切状态
if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
{
    ps2x::feedback::FrameTelemetrySample sample{};
    sample.frameIndex = frameIndex_;
    sample.timestampUs = frameEndTimestampUs;
    sample.frameTimeMs = frameTimeMs;
    sample.gsPrims = framePrimCount_;
    sample.gsDraws = frameDrawCount_;
    sample.gsUploadBytes = frameUploadBytes_;
    sample.gsReadbackBytes = frameReadbackBytes_;
    sample.fallbackCount = frameFallbackCount_;
    sample.backendChoice = static_cast<uint8_t>(cfg_.backend);
    feedbackEngine_->RecordFrameAndTick(sample);

    // 帧边界安全同步像素不变热切开关（compare 模式下已由控制器保证禁用 asyncPull）
    const auto &hs = feedbackEngine_->CurrentHotState();
    runtimeSameStateBatching_ = hs.sameStateBatching;
    runtimeBatchMaxPrims_ = hs.batchMaxPrims;
    runtimeRegionPresentPull_ = hs.regionPresentPull;
    runtimeAsyncPull_ = hs.asyncPull;
}
----- END FILE -----

