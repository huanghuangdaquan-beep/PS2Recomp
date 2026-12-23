生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Implementing adaptive recompilation feedback loop for CPU performance.
[Agent 状态] Integrating feedback engine into runtime components
[Agent 状态] Implementing EE dispatch and scheduler hooks
[Agent 状态] Connecting VU1 telemetry and present sync paths
[Agent 状态] Establishing offline profiling and PGO workflows
[思考] 生成针对 `ps2xRuntime` 的完整文件补丁
模型输出:
### 核心结论与失败点定位（裁决）

在把 round7 留档代码（`recomp_feedback*`）接入主线前，静态审计定位到 **4 个必须先修复的失败点**，否则违背默认关零开销、多线程安全或目标机（i3-4170 2C4T + 3 MiB L3 + 12 GB DDR3 UMA）约束：

1. **默认关闭仍占 272 KiB 内存与 Reset 清零开销**：round7 将 `std::array<HotBlockEntry, 4096>`（256 KiB）与 `std::array<FrameTelemetrySample, 256>`（16 KiB）直接作为值成员放进 `RecompFeedbackEngine`，且 `Initialize()` 在 `enable=false` 时仍调用 `Reset()` 遍历清零 256 KiB。**裁决**：改为 `std::unique_ptr` 延迟分配，仅 `PS2X_FEEDBACK_ENABLE=1` 时分配；关闭时仅占单对象极小控制头，热路径仅 1 次 `memory_order_relaxed` bool 读。
2. **`Present()` 线程与 EE/VU1 模拟线程并发读写 `hotTable_`/`activeState_` 的数据竞争**：前端 raylib 5.5 的 `Present()` 可能与 EE/VU1 模拟线程分离；round7 在 `RecordFrameAndTick()`（`Present` 线程）直接调用 `CommitReadyPromotionsOnMainThread()` / `applyAgingDecay()` / `evaluateHotCandidates()` 修改 `hotTable_`，与 EE/VU1 线程的 `RecordBlockHit()`/`LookupPromoted()` 形成无锁写写竞争。**裁决**：严格拆分线程归属——`hotTable_` 仅由 EE/VU1 模拟线程单写，在 `EeScheduler` 安全点执行 `OnEmulationSafepoint()`；`Present()` 线程仅写 `frameRing_` 并通过无锁原子位打包快照发布 `HotSwitchableState`。
3. **`GSDx11Backend` 粘性 `deviceLost_` 未联动冻结热切**：一旦发生设备丢失并永久回退到 CPU 后端，`Present()` 仍会同步 DX11 热切开关。**裁决**：新增 `NotifyDeviceLost()`，触发后立即将热切状态冻结在保守基线且不再放宽 `asyncPull`/`sameStateBatching`。
4. **缺少 LRU 字节预算上限与离线 profiling 量化指标**：round7 `ownedArtifacts_` 无总字节上限，且未采集后台线程 CPU 占比。**裁决**：补齐总字节预算（默认 2 MiB 硬顶含热点表与产物）、基于 `lastHitFrame` 的 LRU 淘汰，以及 `GetThreadTimes` / 跨平台线程 CPU 时间采集接口 `CaptureProfilingSnapshot()`。

---

### ① `feedbackEngine_` 最小侵入挂接方案

#### 归属与生命周期裁决
- **单一引擎归属**：由 `PS2Runtime` 独占持有 `ps2x::feedback::RecompFeedbackEngine feedbackEngine_;`（值成员，因内部 `hotTable_`/`frameRing_` 已延迟分配，关闭时零大块内存分配且 EE/VU1 热路径省去指针解引用）。
- **GS 侧非拥有注入**：`GSDx11Backend` 仅持非拥有观察指针 `ps2x::feedback::RecompFeedbackEngine *feedbackEngine_ = nullptr;`，通过**非虚**方法 `AttachFeedbackEngine()` 注入，**零改动 `gs_backend.h` 的 16 个纯虚接口**。
- **销毁顺序**：`PS2Runtime::Shutdown()` 先调用 `dx11Backend->AttachFeedbackEngine(nullptr)` 摘除观察指针，再调用 `feedbackEngine_.Shutdown()`（等待后台单线程退出并按需落盘 PGO），杜绝悬空指针。
- **锁顺序合规**：`GSDx11Backend::AttachFeedbackEngine()` 遵守 `GS::m_stateMutex` → `GSDx11Backend::mtx_` → `GSCpuBackend` 锁序；`feedbackEngine_` 内部无持锁回调，不会与 `mtx_` 形成反转死锁。

#### 新增/修订配置项一览（默认全关，保留 env kill-switch）

| 字段名 | 环境变量名 | 默认值 | 合法范围 | 读取落点 |
|---|---|---|---|---|
| `enable` | `PS2X_FEEDBACK_ENABLE` | `false` (0) | `0..1` | `PS2Runtime::Initialize()` → `LoadRecompFeedbackConfigFromEnv()` |
| `enableHotPromotion` | `PS2X_FEEDBACK_PROMOTION` | `false` (0) | `0..1` | 同上（仅 `enable=1` 生效） |
| `enableAdaptiveSwitches` | `PS2X_FEEDBACK_ADAPTIVE` | `false` (0) | `0..1` | 同上（仅 `enable=1` 生效） |
| `enableL3Specializer` | `PS2X_FEEDBACK_L3_ENABLE` | `false` (0) | `0..1` | `PS2Runtime::Initialize()` 决定是否注入 L3 builder |
| `maxArtifactMemoryBytes` | `PS2X_FEEDBACK_ARTIFACT_MEM_BYTES` | `1048576` (1 MiB) | `65536..1572864` | 引擎总缓存预算（热点表 256 KiB + 帧环 16 KiB + 产物 ≤ 2 MiB） |
| `profilingLogIntervalFrames` | `PS2X_FEEDBACK_PROF_INTERVAL` | `0` (关) | `0..36000` | `RecordFrameAndTick()` 周期输出 profiling 行 |
| `pgoBranchBiasOutputPath` | `PS2X_FEEDBACK_PGO_BRANCH_OUT` | `""` | 文件路径 | `Shutdown()` 导出分支偏置供 `[[likely]]`/`[[unlikely]]` |

=== FILE: include/runtime/recomp_feedback_config.h ===
```h
// File: ps2xRuntime/include/runtime/recomp_feedback_config.h
// 说明：运行期反馈学习闭环（纯 CPU 确定性统计/滞回状态机，非 LLM/非神经网络）配置定义。
// 硬约束：所有新路径默认关闭（0/false），关闭时不分配热点表、不启后台线程、零 QPC 开销。
#pragma once

#include <cstdint>
#include <string>

struct RecompFeedbackConfig
{
    // 总开关：默认 0（关闭）；关闭时热路径仅做单次 relaxed bool 读
    bool enable = false;                          // PS2X_FEEDBACK_ENABLE: 0..1
    // 热点后台提升线程开关：默认 0；仅在 enable=1 时生效
    bool enableHotPromotion = false;              // PS2X_FEEDBACK_PROMOTION: 0..1
    // 自适应白名单热切开关：默认 0；仅在 enable=1 时生效
    bool enableAdaptiveSwitches = false;          // PS2X_FEEDBACK_ADAPTIVE: 0..1
    // L3 按需特化构建器开关：默认 0；仅在 enable=1 && enableHotPromotion=1 时生效
    bool enableL3Specializer = false;             // PS2X_FEEDBACK_L3_ENABLE: 0..1
    // 是否允许非像素不变开关（如分辨率梯子）：默认 0，严守像素不变安全边界
    bool allowVisualScaling = false;              // PS2X_FEEDBACK_ALLOW_VISUAL_SCALE: 0..1
    // 是否输出周期诊断日志：默认 0
    bool diagLogging = false;                     // PS2X_FEEDBACK_DIAG: 0..1

    // 采集与聚合窗口参数
    uint32_t windowFrames = 60u;                  // PS2X_FEEDBACK_WINDOW_FRAMES: [15, 3600]
    uint32_t decayWindowFrames = 300u;            // PS2X_FEEDBACK_DECAY_FRAMES: [60, 18000]
    uint32_t maxOverheadUs = 200u;                // PS2X_FEEDBACK_MAX_OVERHEAD_US: [50, 2000]
    uint32_t profilingLogIntervalFrames = 0u;     // PS2X_FEEDBACK_PROF_INTERVAL: [0, 36000] (0=关)

    // 热点判定与滞回阈值
    uint32_t hotMinHits = 256u;                   // PS2X_FEEDBACK_HOT_MIN_HITS: [16, 1000000]
    uint64_t hotMinCycles = 500000ull;            // PS2X_FEEDBACK_HOT_MIN_CYCLES: [1000, 1e12]
    uint32_t hotCycleSharePermille = 15u;         // PS2X_FEEDBACK_HOT_SHARE_PM: [1, 500] (15 = 1.5%)
    uint32_t maxFallbackPermille = 50u;           // PS2X_FEEDBACK_MAX_FB_PM: [1, 500] (50 = 5.0%)
    uint32_t maxPromotedFallbacks = 2u;           // PS2X_FEEDBACK_MAX_PROMOTED_FB: [1, 64]
    uint32_t demoteCooldownFrames = 600u;         // PS2X_FEEDBACK_DEMOTE_COOLDOWN: [60, 36000]
    uint32_t maxDemotionsBeforeBlacklist = 3u;    // PS2X_FEEDBACK_MAX_DEMOTIONS: [1, 16]

    // 缓存容量与字节预算上限（面向 i3-4170 3 MiB L3 / 12 GiB UMA，总占用 <= 2 MiB）
    uint32_t maxPromotedCacheEntries = 512u;      // PS2X_FEEDBACK_CACHE_MAX: [32, 4096]
    uint32_t maxArtifactMemoryBytes = 1048576u;   // PS2X_FEEDBACK_ARTIFACT_MEM_BYTES: [65536, 1572864]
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

    // PGO 落盘与导出路径：默认空（不读不写）
    std::string pgoProfilePath;                   // PS2X_FEEDBACK_PGO_PATH
    std::string pgoOrderOutputPath;               // PS2X_FEEDBACK_PGO_ORDER_OUT
    std::string pgoBranchBiasOutputPath;          // PS2X_FEEDBACK_PGO_BRANCH_OUT
    bool pgoLoadOnStart = false;                  // PS2X_FEEDBACK_PGO_LOAD: 0..1
    bool pgoSaveOnShutdown = false;               // PS2X_FEEDBACK_PGO_SAVE: 0..1
};

// 从环境变量加载配置（进程内缓存一次，线程安全）
const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv();
```

=== FILE: include/runtime/recomp_feedback.h ===
```h
// File: ps2xRuntime/include/runtime/recomp_feedback.h
// 说明：统一遥测环形缓冲、延迟分配热点表、后台单线程增量提升与安全点提交、
//       无锁热切状态快照、PGO 二进制落盘与离线 profiling 观测引擎。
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

// 单帧遥测样本（64 字节，严格对齐单条缓存行）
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
    uint32_t overheadUs = 0u; // 本次聚合耗时（目标 < 200us）
};

// 离线 profiling 汇总快照（用于 smoke harness 与诊断日志验收）
struct ProfilingSnapshot
{
    uint64_t totalFrames = 0ull;
    uint64_t convergenceFrame = 0ull;       // 首次达成稳定提升或热切稳定的帧号（0=未收敛）
    uint32_t lastTickOverheadUs = 0u;       // 最近一次单帧采集+决策耗时（us）
    uint32_t maxTickOverheadUs = 0u;        // 历史峰值单帧采集+决策耗时（us）
    double workerCpuPercentOneCore = 0.0;   // 后台线程占单核 CPU 百分比（目标 <= 10.0%）
    uint64_t estimatedMemoryBytes = 0ull;   // 热点表+帧环+产物总字节数（目标 <= 2 MiB）
    uint32_t promotedEntries = 0u;
    uint32_t lruEvictions = 0u;
    uint32_t switchesApplied = 0u;
    uint32_t rollbackCount = 0u;
    bool frozenAtBaseline = false;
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

// 不可变提升产物（后台线程构造，模拟线程安全点发布；析构函数可由 L3 扩展释放原生代码页）
struct PromotedArtifact
{
    virtual ~PromotedArtifact() = default;

    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t configEpoch = 0ull;
    ExecutionTier tier = ExecutionTier::Tier1FastPath;
    void *fastEntryPtr = nullptr; // 指向特化 C++ 快路径或原生执行桩，仅只读共享
    uint32_t estimatedByteSize = 0u;
};

// 热点表条目（64 字节对齐，4096 槽位 = 256 KiB；仅启用时延迟分配）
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
    const PromotedArtifact *promoted = nullptr; // 模拟线程安全点独占读写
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
    uint32_t branchTaken = 0u;
    uint32_t branchNotTaken = 0u;
};

// 固定容量无锁 SPSC 环形队列（模拟线程 <-> 单后台提升线程，零堆分配）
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

// 白名单热切动作枚举（>=100 为必须重启项，决策层硬拒绝）
enum class AdaptiveActionId : uint8_t
{
    SameStateBatching = 0,
    BatchMaxPrims = 1,
    RegionPresentPull = 2,
    AsyncPull = 3,
    BatcherV2MaxPrims = 4,
    EeSliceBudget = 5,
    PerfLadderScale = 6, // 非像素不变；仅 allowVisualScaling=1 && !enableCompare 允许

    // 必须重启项（不得热切）
    BackendSwitch = 100,
    EnableHwRt = 101,
    EnableCpuAsync = 102,
    RingBytesResize = 103,
    ShaderSemanticsSwitch = 104,
    CodeCacheSlabResize = 105,
    Avx2AbiSwitch = 106,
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

// 运行期可热切参数快照（支持跨线程无锁原子读写）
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

    // 初始化与复位：cfg.enable==false 时零大块分配、不启后台线程
    void Initialize(const RecompFeedbackConfig &cfg,
                    const GSDx11Config &gsStaticCfg,
                    uint64_t codeImageHash64,
                    PromotionBuilderFn builder = nullptr);
    void Shutdown();
    void Reset(uint64_t newCodeImageHash64);

    // 热路径零开销快速判定（关闭时单次 relaxed bool 读直接短路）
    inline bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    // [Present 线程] 帧级遥测写入、窗口聚合与白名单自适应评估（不触碰 hotTable_）
    void RecordFrameAndTick(const FrameTelemetrySample &sample);

    // [EE/VU1 模拟线程安全点] 排空后台提升产物、按帧推进衰减与热点评估（独占访问 hotTable_）
    uint32_t OnEmulationSafepoint() noexcept;

    // [EE/VU1 模拟线程] 热点块采样（关闭时直接短路）
    void RecordBlockHit(BlockDomain domain,
                        uint32_t pcOrKey,
                        uint64_t codeHash64,
                        uint64_t cycles,
                        bool hasBranch = false,
                        bool branchTaken = false) noexcept;

    // [EE/VU1 模拟线程] 守卫拒绝/异常回退记录，超限立即降级回基线
    void RecordBlockFallback(BlockDomain domain,
                             uint32_t pcOrKey,
                             FallbackReason reason) noexcept;

    // [EE/VU1 模拟线程] 热路径查表（未提升或 epoch/hash 失配返回 nullptr）
    const PromotedArtifact *LookupPromoted(BlockDomain domain,
                                           uint32_t pcOrKey,
                                           uint64_t codeHash64) const noexcept;

    // 兼容单线程测试：立即在当前线程执行一次安全点提交
    uint32_t CommitReadyPromotionsOnMainThread() noexcept;

    // 代码自修改 / DMA 覆写 / 设置变更 / DX11 粘性设备丢失通知
    void NotifyCodeInvalidated() noexcept;
    void NotifyConfigChanged() noexcept;
    void NotifyDeviceLost() noexcept;

    // PGO 二进制读写、AOT 链接器符号排序导出与分支偏置导出
    bool SavePgoProfile(const std::string &path) const;
    bool LoadPgoProfileAndSeed(const std::string &path);
    bool ExportSymbolOrderFile(const std::string &path) const;
    bool ExportBranchBiasFile(const std::string &path) const;

    // [Present 线程或单线程测试] 自适应开关热切接口
    SwitchDecisionStatus TryApplyHotSwitch(AdaptiveActionId action,
                                           const HotSwitchableState &proposed,
                                           uint64_t currentFrame);

    // 跨线程安全读取当前已发布的白名单热切状态（双缓冲无锁读取）
    HotSwitchableState CurrentHotState() const noexcept;
    bool IsFrozenAtBaseline() const noexcept { return frozenAtBaseline_.load(std::memory_order_acquire); }

    // 观测指标与离线 profiling 访问器
    WindowAggregate LastWindowAggregate() const noexcept;
    ProfilingSnapshot CaptureProfilingSnapshot() const noexcept;
    uint32_t RollbackCount() const noexcept { return rollbackCount_; }
    uint32_t PromotedCount() const noexcept { return promotedCount_; }
    uint32_t CurrentCodeEpoch() const noexcept { return codeEpoch_.load(std::memory_order_relaxed); }
    const std::vector<SwitchAuditRecord> &AuditLog() const noexcept { return auditLog_; }

    static uint32_t ComputeCrc32(const uint8_t *data, size_t len) noexcept;

private:
    size_t hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept;
    HotBlockEntry *findOrInsertEntry(BlockDomain domain,
                                     uint32_t pcOrKey,
                                     uint64_t codeHash64) noexcept;
    void applyAgingDecay() noexcept;
    void evaluateHotCandidates() noexcept;
    void evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept;
    bool evictLruPromotedEntry() noexcept;
    void publishHotState(const HotSwitchableState &state) noexcept;
    void workerThreadMain();
    bool isActionRequiresRestart(AdaptiveActionId action) const noexcept;
    bool checkMutexConstraints(AdaptiveActionId action,
                               const HotSwitchableState &proposed) const noexcept;
    void enqueuePromotionRequest(const HotBlockEntry &entry, ExecutionTier targetTier) noexcept;
    void retireOldArtifact(std::unique_ptr<PromotedArtifact> artifact);
    static uint64_t queryCurrentThreadCpuTimeUs() noexcept;

    std::atomic<bool> enabled_{false};
    RecompFeedbackConfig cfg_{};
    GSDx11Config gsStaticCfg_{};
    uint64_t codeImageHash64_ = 0ull;

    std::atomic<uint32_t> codeEpoch_{1u};
    std::atomic<uint64_t> configEpoch_{1ull};
    std::atomic<bool> deviceLost_{false};

    // 跨线程同步计数器（Present 线程推进，模拟线程安全点消费）
    std::atomic<uint64_t> completedFrames_{0ull};
    uint64_t emuLastProcessedFrame_ = 0ull;
    uint32_t emuFramesSinceWindow_ = 0u;
    uint32_t emuFramesSinceDecay_ = 0u;

    // 延迟分配存储：默认关闭时全为 nullptr，零大块内存占用
    std::unique_ptr<std::array<FrameTelemetrySample, kFrameRingCapacity>> frameRing_;
    size_t frameRingWrite_ = 0u;
    size_t frameRingCount_ = 0u;
    uint64_t totalFrames_ = 0ull;
    uint32_t framesSinceWindow_ = 0u;
    uint64_t windowTotalCycles_ = 0ull;
    mutable std::mutex aggregateMutex_;
    WindowAggregate lastAggregate_{};

    std::unique_ptr<std::array<HotBlockEntry, kHotTableCapacity>> hotTable_;
    uint32_t activeHotEntries_ = 0u;
    uint32_t promotedCount_ = 0u;
    uint64_t promotedArtifactBytes_ = 0ull;
    uint32_t lruEvictions_ = 0u;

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

    // Profiling 指标（线程安全原子发布）
    uint64_t initWallTimeUs_ = 0ull;
    std::atomic<uint64_t> workerCpuTimeUs_{0ull};
    std::atomic<uint64_t> convergenceFrame_{0ull};
    std::atomic<uint32_t> lastTickOverheadUs_{0u};
    std::atomic<uint32_t> maxTickOverheadUs_{0u};
    std::atomic<uint32_t> switchesAppliedTotal_{0u};

    // 自适应开关状态：双缓冲无锁发布给模拟线程与 GS 线程读取
    HotSwitchableState baselineState_{};
    HotSwitchableState activeState_{};
    HotSwitchableState previousState_{};
    std::array<HotSwitchableState, 2u> publishedStates_{};
    std::atomic<uint32_t> publishedStateIdx_{0u};

    bool inVerifyWindow_ = false;
    AdaptiveActionId pendingVerifyAction_ = AdaptiveActionId::SameStateBatching;
    uint64_t verifyStartFrame_ = 0ull;
    float preSwitchP95Ms_ = 0.0f;
    float preSwitchMaxMs_
WebChannel 会话已建立并关闭 (SID=EAk2NN...RO-g)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_20961a09907ece58 requestId=r_b57271844b50c99a responseId=rc_c7ce92a8ddbb293a
生成遥测: 出 6.7K tok · 解码 62.6 t/s (峰值 416) · 端到端 37.0 t/s · 首字 58.7s · 总 177.9s
