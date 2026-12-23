生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 编写 recomp_feedback_config 代码文件
模型输出:
> `include/runtime/recomp_feedback_config.h` 与 4 项失败点裁决（单一引擎归属 `PS2Runtime`、`hotTable_`/`frameRing_` 懒分配、模拟线程/Present 线程安全点分离、`deviceLost_` 冻结与 LRU 字节预算）上一轮**已实现，无需改动**。以下从被截断的 `recomp_feedback.h` 起逐项补全全部可编译代码与落点补丁。

---

### 1. 引擎完整实现（`recomp_feedback.h` / `recomp_feedback.cpp`）

=== FILE: include/runtime/recomp_feedback.h ===
```h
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
```

=== FILE: src/lib/recomp_feedback.cpp ===
```cpp
// File: ps2xRuntime/src/lib/recomp_feedback.cpp
// 说明：运行期反馈学习闭环完整实现（纯 CPU 确定性统计、默认关懒分配、线程安全点隔离、LRU 字节淘汰与离线 profiling）。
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
#else
#include <time.h>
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

uint64_t SteadyNowUs() noexcept
{
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}

// PGO 二进制文件头（固定 48 字节小端布局）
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
        c.enableL3Specializer = ParseEnvBool("PS2X_FEEDBACK_L3_ENABLE", false);
        c.allowVisualScaling = ParseEnvBool("PS2X_FEEDBACK_ALLOW_VISUAL_SCALE", false);
        c.diagLogging = ParseEnvBool("PS2X_FEEDBACK_DIAG", false);

        c.windowFrames = ParseEnvU32("PS2X_FEEDBACK_WINDOW_FRAMES", 60u, 15u, 3600u);
        c.decayWindowFrames = ParseEnvU32("PS2X_FEEDBACK_DECAY_FRAMES", 300u, 60u, 18000u);
        c.maxOverheadUs = ParseEnvU32("PS2X_FEEDBACK_MAX_OVERHEAD_US", 200u, 50u, 2000u);
        c.profilingLogIntervalFrames = ParseEnvU32("PS2X_FEEDBACK_PROF_INTERVAL", 0u, 0u, 36000u);

        c.hotMinHits = ParseEnvU32("PS2X_FEEDBACK_HOT_MIN_HITS", 256u, 16u, 1000000u);
        c.hotMinCycles = ParseEnvU64("PS2X_FEEDBACK_HOT_MIN_CYCLES", 500000ull, 1000ull, 1000000000000ull);
        c.hotCycleSharePermille = ParseEnvU32("PS2X_FEEDBACK_HOT_SHARE_PM", 15u, 1u, 500u);
        c.maxFallbackPermille = ParseEnvU32("PS2X_FEEDBACK_MAX_FB_PM", 50u, 1u, 500u);
        c.maxPromotedFallbacks = ParseEnvU32("PS2X_FEEDBACK_MAX_PROMOTED_FB", 2u, 1u, 64u);
        c.demoteCooldownFrames = ParseEnvU32("PS2X_FEEDBACK_DEMOTE_COOLDOWN", 600u, 60u, 36000u);
        c.maxDemotionsBeforeBlacklist = ParseEnvU32("PS2X_FEEDBACK_MAX_DEMOTIONS", 3u, 1u, 16u);

        c.maxPromotedCacheEntries = ParseEnvU32("PS2X_FEEDBACK_CACHE_MAX", 512u, 32u, 4096u);
        c.maxArtifactMemoryBytes = ParseEnvU32("PS2X_FEEDBACK_ARTIFACT_MEM_BYTES", 1048576u, 65536u, 1572864u);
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
        c.pgoBranchBiasOutputPath = GetEnvString("PS2X_FEEDBACK_PGO_BRANCH_OUT");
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

uint64_t RecompFeedbackEngine::queryCurrentThreadCpuTimeUs() noexcept
{
#ifdef _WIN32
    FILETIME createT{}, exitT{}, kernelT{}, userT{};
    if (::GetThreadTimes(::GetCurrentThread(), &createT, &exitT, &kernelT, &userT) != 0)
    {
        ULARGE_INTEGER k{}, u{};
        k.LowPart = kernelT.dwLowDateTime;
        k.HighPart = kernelT.dwHighDateTime;
        u.LowPart = userT.dwLowDateTime;
        u.HighPart = userT.dwHighDateTime;
        // FILETIME 单位 100ns，除以 10 得微秒
        return (k.QuadPart + u.QuadPart) / 10ull;
    }
    return 0ull;
#else
    struct timespec ts{};
    if (::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
    {
        return static_cast<uint64_t>(ts.tv_sec) * 1000000ull +
               static_cast<uint64_t>(ts.tv_nsec) / 1000ull;
    }
    return 0ull;
#endif
}

void RecompFeedbackEngine::publishHotState(const HotSwitchableState &state) noexcept
{
    // 双缓冲原子切换：写非活动槽位后 release 翻转索引，保证读端零锁且无数据撕裂
    const uint32_t nextIdx = publishedStateIdx_.load(std::memory_order_relaxed) ^ 1u;
    publishedStates_[nextIdx] = state;
    publishedStateIdx_.store(nextIdx, std::memory_order_release);
}

HotSwitchableState RecompFeedbackEngine::CurrentHotState() const noexcept
{
    const uint32_t idx = publishedStateIdx_.load(std::memory_order_acquire);
    return publishedStates_[idx];
}

WindowAggregate RecompFeedbackEngine::LastWindowAggregate() const noexcept
{
    std::lock_guard<std::mutex> lk(aggregateMutex_);
    return lastAggregate_;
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
    deviceLost_.store(false, std::memory_order_release);

    // 捕获静态基线状态，保证回退目标与启动保守口径严格一致
    baselineState_.sameStateBatching = gsStaticCfg_.sameStateBatching;
    baselineState_.batchMaxPrims = gsStaticCfg_.batchMaxPrims;
    baselineState_.regionPresentPull = gsStaticCfg_.regionPresentPull;
    baselineState_.asyncPull = gsStaticCfg_.enableCompare ? false : gsStaticCfg_.asyncPull;
    baselineState_.batcherV2MaxPrims = gsStaticCfg_.useBatcherV2MaxPrims;
    baselineState_.eeSliceBudget = cfg_.eeSliceBudgetDefault;
    baselineState_.perfLadderActive = gsStaticCfg_.enablePerfLadder;
    activeState_ = baselineState_;
    previousState_ = baselineState_;
    publishedStates_[0] = baselineState_;
    publishedStates_[1] = baselineState_;
    publishedStateIdx_.store(0u, std::memory_order_release);

    // 默认关 no-op：不分配 256KiB 热点表与 16KiB 帧环、不启后台线程、不写 PGO
    if (!cfg_.enable)
    {
        enabled_.store(false, std::memory_order_release);
        return;
    }

    // 仅在总开关开启时懒分配热点表与帧级环形缓冲
    frameRing_ = std::make_unique<std::array<FrameTelemetrySample, kFrameRingCapacity>>();
    hotTable_ = std::make_unique<std::array<HotBlockEntry, kHotTableCapacity>>();
    initWallTimeUs_ = SteadyNowUs();
    workerCpuTimeUs_.store(0ull, std::memory_order_relaxed);
    convergenceFrame_.store(0ull, std::memory_order_relaxed);
    lastTickOverheadUs_.store(0u, std::memory_order_relaxed);
    maxTickOverheadUs_.store(0u, std::memory_order_relaxed);
    switchesAppliedTotal_.store(0u, std::memory_order_relaxed);

    Reset(codeImageHash64_);

    // 先完成内存初始化，再 release 发布 enabled_，确保热路径不会读到空指针
    enabled_.store(true, std::memory_order_release);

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
    if (enabled_.load(std::memory_order_relaxed) && hotTable_ != nullptr)
    {
        if (cfg_.pgoSaveOnShutdown && !cfg_.pgoProfilePath.empty())
        {
            (void)SavePgoProfile(cfg_.pgoProfilePath);
        }
        if (!cfg_.pgoOrderOutputPath.empty())
        {
            (void)ExportSymbolOrderFile(cfg_.pgoOrderOutputPath);
        }
        if (!cfg_.pgoBranchBiasOutputPath.empty())
        {
            (void)ExportBranchBiasFile(cfg_.pgoBranchBiasOutputPath);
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
    promotedArtifactBytes_ = 0ull;
    hotTable_.reset();
    frameRing_.reset();
}

void RecompFeedbackEngine::Reset(uint64_t newCodeImageHash64)
{
    codeImageHash64_ = newCodeImageHash64;
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);

    frameRingWrite_ = 0u;
    frameRingCount_ = 0u;
    totalFrames_ = 0ull;
    framesSinceWindow_ = 0u;
    completedFrames_.store(0ull, std::memory_order_release);
    emuLastProcessedFrame_ = 0ull;
    emuFramesSinceWindow_ = 0u;
    emuFramesSinceDecay_ = 0u;
    windowTotalCycles_ = 0ull;
    {
        std::lock_guard<std::mutex> lk(aggregateMutex_);
        lastAggregate_ = WindowAggregate{};
    }

    if (hotTable_ != nullptr)
    {
        for (auto &e : *hotTable_)
        {
            e = HotBlockEntry{};
        }
    }
    activeHotEntries_ = 0u;
    promotedCount_ = 0u;
    promotedArtifactBytes_ = 0ull;
    lruEvictions_ = 0u;
    ownedArtifacts_.clear();
    retiredArtifacts_.clear();

    activeState_ = baselineState_;
    previousState_ = baselineState_;
    publishHotState(activeState_);
    inVerifyWindow_ = false;
    lastSwitchFrame_ = 0ull;
    switchesInLast3600_ = 0u;
    switchRateWindowStart_ = 0ull;
    rollbackCount_ = 0u;
    frozenAtBaseline_.store(false, std::memory_order_release);
    actionCooldownUntil_.fill(0ull);
    actionBackoffLevel_.fill(0u);
    auditLog_.clear();
}

void RecompFeedbackEngine::RecordFrameAndTick(const FrameTelemetrySample &sample)
{
    // 关闭时单次 bool 读短路，零 QPC、零写缓冲
    if (!IsEnabled() || frameRing_ == nullptr) return;

    const uint64_t tickStartUs = SteadyNowUs();

    (*frameRing_)[frameRingWrite_] = sample;
    frameRingWrite_ = (frameRingWrite_ + 1u) & (kFrameRingCapacity - 1u);
    if (frameRingCount_ < kFrameRingCapacity)
    {
        ++frameRingCount_;
    }

    ++totalFrames_;
    ++framesSinceWindow_;

    // 通知 EE/VU1 模拟线程安全点：新帧已完成，可安全推进热点表衰减与提交
    completedFrames_.store(totalFrames_, std::memory_order_release);

    if (framesSinceWindow_ >= cfg_.windowFrames)
    {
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
            const auto &s = (*frameRing_)[idx];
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

        if (cfg_.enableAdaptiveSwitches && !deviceLost_.load(std::memory_order_acquire))
        {
            evaluateAdaptivePolicy(agg);
        }

        agg.overheadUs = static_cast<uint32_t>(SteadyNowUs() - tickStartUs);
        {
            std::lock_guard<std::mutex> lk(aggregateMutex_);
            lastAggregate_ = agg;
        }
        framesSinceWindow_ = 0u;
    }

    const uint32_t tickUs = static_cast<uint32_t>(SteadyNowUs() - tickStartUs);
    lastTickOverheadUs_.store(tickUs, std::memory_order_relaxed);
    uint32_t prevMax = maxTickOverheadUs_.load(std::memory_order_relaxed);
    while (tickUs > prevMax &&
           !maxTickOverheadUs_.compare_exchange_weak(prevMax, tickUs, std::memory_order_relaxed))
    {
    }

    if (cfg_.profilingLogIntervalFrames > 0u &&
        (totalFrames_ % cfg_.profilingLogIntervalFrames) == 0ull)
    {
        const ProfilingSnapshot ps = CaptureProfilingSnapshot();
        std::fprintf(stderr,
                     "[PS2X_FEEDBACK_PROF] frame=%llu conv=%llu tick_us=%u max_us=%u "
                     "worker_cpu=%.2f%% mem_bytes=%llu promoted=%u lru_evict=%u switches=%u rollbacks=%u frozen=%d\n",
                     static_cast<unsigned long long>(ps.totalFrames),
                     static_cast<unsigned long long>(ps.convergenceFrame),
                     ps.lastTickOverheadUs,
                     ps.maxTickOverheadUs,
                     ps.workerCpuPercentOneCore,
                     static_cast<unsigned long long>(ps.estimatedMemoryBytes),
                     ps.promotedEntries,
                     ps.lruEvictions,
                     ps.switchesApplied,
                     ps.rollbackCount,
                     ps.frozenAtBaseline ? 1 : 0);
    }
}

uint32_t RecompFeedbackEngine::OnEmulationSafepoint() noexcept
{
    if (!IsEnabled() || hotTable_ == nullptr) return 0u;

    uint32_t committed = 0u;
    if (cfg_.enableHotPromotion)
    {
        committed = CommitReadyPromotionsOnMainThread();
    }

    const uint64_t curFrame = completedFrames_.load(std::memory_order_acquire);
    if (curFrame <= emuLastProcessedFrame_)
    {
        return committed;
    }

    const uint64_t deltaFrames = curFrame - emuLastProcessedFrame_;
    emuLastProcessedFrame_ = curFrame;
    emuFramesSinceWindow_ += static_cast<uint32_t>(deltaFrames);
    emuFramesSinceDecay_ += static_cast<uint32_t>(deltaFrames);

    if (emuFramesSinceDecay_ >= cfg_.decayWindowFrames)
    {
        applyAgingDecay();
        emuFramesSinceDecay_ = 0u;
    }

    if (emuFramesSinceWindow_ >= cfg_.windowFrames)
    {
        if (cfg_.enableHotPromotion)
        {
            evaluateHotCandidates();
        }
        windowTotalCycles_ = 0ull;
        emuFramesSinceWindow_ = 0u;
    }
    return committed;
}

size_t RecompFeedbackEngine::hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept
{
    uint64_t h = (static_cast<uint64_t>(domain) << 56) ^
                 (static_cast<uint64_t>(epoch) << 32) ^
                 static_cast<uint64_t>(pcOrKey);
    // SplitMix64 混合，保证开放寻址均匀分布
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
    if (hotTable_ == nullptr) return nullptr;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    HotBlockEntry *firstColdEvictable = nullptr;

    // 限制线性探测 <= 16，确保热路径 O(1) 有界延迟
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = (*hotTable_)[(start + probe) & (kHotTableCapacity - 1u)];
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
        // 仅允许淘汰冷块或过期 epoch 槽位，绝不覆写正在提升或已提升槽位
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
    if (!IsEnabled() || hotTable_ == nullptr) return;

    HotBlockEntry *e = findOrInsertEntry(domain, pcOrKey, codeHash64);
    if (e == nullptr) return;

    ++e->hitCount;
    e->totalCycles += cycles;
    e->lastHitFrame = static_cast<uint32_t>(completedFrames_.load(std::memory_order_relaxed));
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
    if (!IsEnabled() || hotTable_ == nullptr) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = (*hotTable_)[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty) return;
        if (e.key.domain == domain && e.key.pcOrKey == pcOrKey && e.key.codeEpoch == epoch)
        {
            if (e.fallbackCount < UINT16_MAX) ++e.fallbackCount;

            // 已提升块命中守卫拒绝/异常超限 -> 立即降级回基线并进入冷却或黑名单
            if (e.state == HotBlockState::Promoted &&
                e.fallbackCount >= cfg_.maxPromotedFallbacks)
            {
                if (e.promoted != nullptr && promotedArtifactBytes_ >= e.promoted->estimatedByteSize)
                {
                    promotedArtifactBytes_ -= e.promoted->estimatedByteSize;
                }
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
                    const uint32_t curFrame = static_cast<uint32_t>(completedFrames_.load(std::memory_order_relaxed));
                    e.cooldownUntilFrame = curFrame + cfg_.demoteCooldownFrames;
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
    if (!IsEnabled() || hotTable_ == nullptr) return nullptr;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        const HotBlockEntry &e = (*hotTable_)[(start + probe) & (kHotTableCapacity - 1u)];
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
    if (hotTable_ == nullptr) return;
    const uint32_t curFrame = static_cast<uint32_t>(completedFrames_.load(std::memory_order_relaxed));

    for (auto &e : *hotTable_)
    {
        if (e.state == HotBlockState::Empty) continue;
        e.hitCount >>= 1u;
        e.totalCycles >>= 1u;
        e.branchTaken >>= 1u;
        e.branchNotTaken >>= 1u;
        if (e.state == HotBlockState::Cooldown && curFrame >= e.cooldownUntilFrame)
        {
            e.state = HotBlockState::Cold;
            e.fallbackCount = 0u;
        }
    }
}

bool RecompFeedbackEngine::evictLruPromotedEntry() noexcept
{
    if (hotTable_ == nullptr) return false;
    HotBlockEntry *victim = nullptr;
    for (auto &e : *hotTable_)
    {
        if (e.state != HotBlockState::Promoted || e.promoted == nullptr) continue;
        if (victim == nullptr || e.lastHitFrame < victim->lastHitFrame)
        {
            victim = &e;
        }
    }
    if (victim == nullptr) return false;

    const PromotedArtifact *victimPtr = victim->promoted;
    if (promotedArtifactBytes_ >= victimPtr->estimatedByteSize)
    {
        promotedArtifactBytes_ -= victimPtr->estimatedByteSize;
    }
    victim->promoted = nullptr;
    victim->tier = ExecutionTier::Tier0Baseline;
    victim->state = HotBlockState::Cold;
    if (promotedCount_ > 0u) --promotedCount_;
    ++lruEvictions_;

    for (auto it = ownedArtifacts_.begin(); it != ownedArtifacts_.end(); ++it)
    {
        if (it->get() == victimPtr)
        {
            retireOldArtifact(std::move(*it));
            ownedArtifacts_.erase(it);
            break;
        }
    }
    return true;
}

void RecompFeedbackEngine::evaluateHotCandidates() noexcept
{
    if (!workerStarted_ || hotTable_ == nullptr) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const uint32_t curFrame = static_cast<uint32_t>(completedFrames_.load(std::memory_order_relaxed));
    uint32_t dispatched = 0u;

    for (auto &e : *hotTable_)
    {
        if (dispatched >= cfg_.maxWorkerBatchPerTick) break;
        if (e.state != HotBlockState::Cold && e.state != HotBlockState::Candidate) continue;
        if (e.key.codeEpoch != epoch) continue;
        if (curFrame < e.cooldownUntilFrame) continue;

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
    req.branchTaken = entry.branchTaken;
    req.branchNotTaken = entry.branchNotTaken;

    if (requestQueue_.TryPush(std::move(req)))
    {
        workerWakeCv_.notify_one();
    }
}

void RecompFeedbackEngine::workerThreadMain()
{
#ifdef _WIN32
    // 降低后台线程优先级，确保 2C4T 下绝不抢占 EE/VU1 模拟线程与 GS 渲染线程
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

        // 记录后台线程累计 CPU 时间（微秒），供 profiling 校验 <= 10% 单核占用
        workerCpuTimeUs_.store(queryCurrentThreadCpuTimeUs(), std::memory_order_relaxed);

        if (!didWork)
        {
            std::unique_lock<std::mutex> lk(workerWakeMutex_);
            workerWakeCv_.wait_for(lk, std::chrono::milliseconds(50), [this]() {
                return workerStop_.load(std::memory_order_acquire);
            });
        }
    }
    workerCpuTimeUs_.store(queryCurrentThreadCpuTimeUs(), std::memory_order_relaxed);
}

uint32_t RecompFeedbackEngine::CommitReadyPromotionsOnMainThread() noexcept
{
    if (hotTable_ == nullptr) return 0u;

    // 安全点：释放上一周期退役产物
    retiredArtifacts_.clear();

    uint32_t committed = 0u;
    const uint32_t curCodeEpoch = codeEpoch_.load(std::memory_order_relaxed);
    const uint64_t curCfgEpoch = configEpoch_.load(std::memory_order_relaxed);

    std::unique_ptr<PromotedArtifact> art;
    while (readyQueue_.TryPop(art))
    {
        if (art == nullptr) continue;

        if (art->key.codeEpoch != curCodeEpoch || art->configEpoch != curCfgEpoch)
        {
            retireOldArtifact(std::move(art));
            continue;
        }

        // 超出条目上限或字节预算上限时，按 lastHitFrame 执行 LRU 淘汰
        while ((promotedCount_ >= cfg_.maxPromotedCacheEntries ||
                promotedArtifactBytes_ + art->estimatedByteSize > cfg_.maxArtifactMemoryBytes) &&
               evictLruPromotedEntry())
        {
        }

        if (promotedCount_ >= cfg_.maxPromotedCacheEntries ||
            promotedArtifactBytes_ + art->estimatedByteSize > cfg_.maxArtifactMemoryBytes)
        {
            retireOldArtifact(std::move(art));
            continue;
        }

        const size_t start = hashSlot(art->key.domain, art->key.pcOrKey, curCodeEpoch);
        bool bound = false;
        for (size_t probe = 0; probe < 16u; ++probe)
        {
            HotBlockEntry &e = (*hotTable_)[(start + probe) & (kHotTableCapacity - 1u)];
            if (e.state == HotBlockState::Empty) break;
            if (e.key == art->key && e.state == HotBlockState::Promoting)
            {
                const PromotedArtifact *rawPtr = art.get();
                promotedArtifactBytes_ += rawPtr->estimatedByteSize;
                ownedArtifacts_.push_back(std::move(art));
                e.promoted = rawPtr;
                e.tier = rawPtr->tier;
                e.state = HotBlockState::Promoted;
                ++promotedCount_;
                ++committed;

                uint64_t expectedZero = 0ull;
                const uint64_t cf = completedFrames_.load(std::memory_order_relaxed);
                convergenceFrame_.compare_exchange_strong(expectedZero, cf > 0ull ? cf : 1ull,
                                                            std::memory_order_relaxed);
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
    // 代码自修改或 DMA/MPG 覆写代码区：递增 epoch 使全部旧提升产物立即可见失效
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);
    if (hotTable_ != nullptr)
    {
        for (auto &e : *hotTable_)
        {
            if (e.state == HotBlockState::Promoted || e.state == HotBlockState::Promoting)
            {
                e.promoted = nullptr;
                e.tier = ExecutionTier::Tier0Baseline;
                e.state = HotBlockState::Cold;
            }
        }
    }
    promotedCount_ = 0u;
    promotedArtifactBytes_ = 0ull;
}

void RecompFeedbackEngine::NotifyConfigChanged() noexcept
{
    configEpoch_.fetch_add(1u, std::memory_order_acq_rel);
}

void RecompFeedbackEngine::NotifyDeviceLost() noexcept
{
    // DX11 粘性设备丢失：永久冻结热切在基线（禁用 DX11 专属特性），不干扰 CPU 回退
    deviceLost_.store(true, std::memory_order_release);
    frozenAtBaseline_.store(true, std::memory_order_release);
    HotSwitchableState safeState = baselineState_;
    safeState.asyncPull = false;
    safeState.sameStateBatching = false;
    activeState_ = safeState;
    publishHotState(safeState);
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
    if (hotTable_ == nullptr) return false;

    std::vector<PgoProfileRecord> records;
    records.reserve(256u);

    for (const auto &e : *hotTable_)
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
    if (hotTable_ == nullptr) return false;

    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;

    PgoFileHeader hdr{};
    ifs.read(reinterpret_cast<char *>(&hdr), sizeof(hdr));
    if (!ifs.good()) return false;

    // 两阶段校验：魔数/版本/镜像哈希/条目数/整块 CRC32 全部通过才写 hotTable_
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

    // 预热为 Candidate（绝不直接置 Promoted，仍受后台构建、守卫与回退计数约束）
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
    if (hotTable_ == nullptr) return false;

    std::vector<const HotBlockEntry *> sorted;
    sorted.reserve(256u);
    for (const auto &e : *hotTable_)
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
    // 红线：仅搭配 -O2 / /O2（MSVC /ORDER:@ 或 LLD --symbol-ordering-file），严禁 -O1 PGO
    ofs << "# PS2X AOT PGO symbol order (compile with -O2 or /O2; NEVER -O1 PGO)\n";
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

bool RecompFeedbackEngine::ExportBranchBiasFile(const std::string &path) const
{
    if (hotTable_ == nullptr) return false;

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "# domain,pc_hex,taken,not_taken,taken_ratio,hint\n";
    for (const auto &e : *hotTable_)
    {
        if (e.state == HotBlockState::Empty) continue;
        const uint64_t total = static_cast<uint64_t>(e.branchTaken) + static_cast<uint64_t>(e.branchNotTaken);
        if (total < 64ull) continue;
        const double ratio = static_cast<double>(e.branchTaken) / static_cast<double>(total);
        const char *hint = (ratio >= 0.85) ? "likely" : (ratio <= 0.15 ? "unlikely" : "neutral");
        char line[160]{};
        std::snprintf(line, sizeof(line), "%u,0x%08x,%u,%u,%.4f,%s\n",
                      static_cast<unsigned>(e.key.domain),
                      e.key.pcOrKey,
                      e.branchTaken,
                      e.branchNotTaken,
                      ratio,
                      hint);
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
    if (deviceLost_.load(std::memory_order_acquire))
    {
        return false;
    }

    if (gsStaticCfg_.enableCompare)
    {
        if (action == AdaptiveActionId::AsyncPull && proposed.asyncPull) return false;
        if (action == AdaptiveActionId::RegionPresentPull && proposed.regionPresentPull) return false;
        if (action == AdaptiveActionId::PerfLadderScale && proposed.perfLadderActive) return false;
    }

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

SwitchDecisionStatus RecompFeedbackEngine::ApplyAction(AdaptiveActionId action,
                                                       const HotSwitchableState &proposed,
                                                       uint64_t currentFrame)
{
    return TryApplyHotSwitch(action, proposed, currentFrame);
}

SwitchDecisionStatus RecompFeedbackEngine::TryApplyHotSwitch(AdaptiveActionId action,
                                                             const HotSwitchableState &proposed,
                                                             uint64_t currentFrame)
{
    const WindowAggregate snapAgg = LastWindowAggregate();
    auto recordAudit = [this, currentFrame, action, &snapAgg](SwitchDecisionStatus st) {
        auditLog_.push_back(SwitchAuditRecord{currentFrame, action, st, snapAgg.p95FrameMs});
        return st;
    };

    if (frozenAtBaseline_.load(std::memory_order_acquire))
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }

    if (isAction
WebChannel 会话已建立并关闭 (SID=KOlhw4...ZDGA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon High
会话坐标: conversationId=c_20961a09907ece58 requestId=r_8c778ca59283855a responseId=rc_e3686bc4cb500de2
生成遥测: 出 15.5K tok · 解码 101.6 t/s (峰值 5042) · 端到端 70.6 t/s · 首字 40.8s · 总 213.9s
