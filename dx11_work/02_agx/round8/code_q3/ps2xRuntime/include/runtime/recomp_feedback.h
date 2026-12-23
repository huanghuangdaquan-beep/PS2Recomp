// File: ps2xRuntime/include/runtime/recomp_feedback.h
// 说明：统一遥测环形缓冲、懒分配热点表、后台单线程增量提升与安全点提交、
//       双缓冲无锁热切状态快照、PGO 二进制落盘与离线 profiling 观测引擎。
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
    uint32_t overheadUs = 0u; // 本次窗口聚合耗时（目标 < 200us）
};

// 离线 profiling 汇总快照（用于 smoke harness 与诊断日志验收）
struct ProfilingSnapshot
{
    uint64_t totalFrames = 0ull;
    uint64_t convergenceFrame = 0ull;       // 首次达成稳定提升或热切通过验证窗的帧号（0=未收敛）
    uint32_t lastTickOverheadUs = 0u;       // 最近一次单帧采集+决策耗时（us）
    uint32_t maxTickOverheadUs = 0u;        // 历史峰值单帧采集+决策耗时（us，目标 < 200us）
    double workerCpuPercentOneCore = 0.0;   // 后台线程占单核 CPU 百分比（目标 <= 10.0%）
    uint64_t estimatedMemoryBytes = 0ull;   // 引擎+热点表+帧环+产物总字节数（目标 <= 2 MiB）
    uint32_t promotedEntries = 0u;
    uint32_t lruEvictions = 0u;
    uint32_t switchesApplied = 0u;
    uint32_t rollbackCount = 0u;
    bool frozenAtBaseline = false;
};

// 热点块键值（禁止游戏名/特定 VRAM 或代码地址硬编码；仅基于运行时 PC 与代码版本）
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

// 不可变提升产物（后台线程构造，模拟线程安全点发布；虚析构供 L3 归还原生代码页）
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

// 运行期可热切参数快照（双缓冲无锁发布给模拟线程与 GS 线程）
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

// PGO 二进制落盘记录（与 magic/version/codeImageHash64/CRC32 绑定）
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

// 后台提升构造器回调（由 EE/VU 特化模块注入；默认 nullptr 表示回退基线）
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

    // 初始化与复位：cfg.enable==false 时零大块分配、不启后台线程、不写 PGO
    void Initialize(const RecompFeedbackConfig &cfg,
                    const GSDx11Config &gsStaticCfg,
                    uint64_t codeImageHash64,
                    PromotionBuilderFn builder = nullptr);
    void Shutdown();
    void Reset(uint64_t newCodeImageHash64);

    // 热路径零开销快速判定（关闭时仅单次 relaxed bool 读）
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

    // 单线程安全点提交入口（与 OnEmulationSafepoint 共用底层实现）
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

    // 白名单热切与显式回退（ApplyAction / TryApplyHotSwitch 等价，RevertAction 立即回滚）
    SwitchDecisionStatus ApplyAction(AdaptiveActionId action,
                                     const HotSwitchableState &proposed,
                                     uint64_t currentFrame);
    SwitchDecisionStatus TryApplyHotSwitch(AdaptiveActionId action,
                                           const HotSwitchableState &proposed,
                                           uint64_t currentFrame);
    bool RevertAction(uint64_t currentFrame) noexcept;

    // 跨线程无锁读取当前已发布的白名单热切状态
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

    // 跨线程帧边界同步（Present 线程推进，模拟线程安全点消费）
    std::atomic<uint64_t> completedFrames_{0ull};
    uint64_t emuLastProcessedFrame_ = 0ull;
    uint32_t emuFramesSinceWindow_ = 0u;
    uint32_t emuFramesSinceDecay_ = 0u;

    // 懒分配存储：默认关闭时全为 nullptr，零大块内存占用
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

    // Profiling 指标（原子发布，线程安全读取）
    uint64_t initWallTimeUs_ = 0ull;
    std::atomic<uint64_t> workerCpuTimeUs_{0ull};
    std::atomic<uint64_t> convergenceFrame_{0ull};
    std::atomic<uint32_t> lastTickOverheadUs_{0u};
    std::atomic<uint32_t> maxTickOverheadUs_{0u};
    std::atomic<uint32_t> switchesAppliedTotal_{0u};

    // 自适应热切状态：双缓冲无锁发布
    HotSwitchableState baselineState_{};
    HotSwitchableState activeState_{};
    HotSwitchableState previousState_{};
    std::array<HotSwitchableState, 2u> publishedStates_{};
    std::atomic<uint32_t> publishedStateIdx_{0u};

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
    std::atomic<bool> frozenAtBaseline_{false};
    std::array<uint64_t, 16u> actionCooldownUntil_{};
    std::array<uint32_t, 16u> actionBackoffLevel_{};
    std::vector<SwitchAuditRecord> auditLog_;
};

} // namespace ps2x::feedback