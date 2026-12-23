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
    // >=100 为不可热切项（后端切换/HW_RT/异步线程模型/环大小/着色器语义/代码缓存/AVX2 ABI）
    return static_cast<uint8_t>(action) >= 100u;
}

bool RecompFeedbackEngine::checkMutexConstraints(AdaptiveActionId action,
                                                 const HotSwitchableState &proposed) const noexcept
{
    if (deviceLost_.load(std::memory_order_acquire)) return false;

    // compare 模式下强制同步，严禁放宽 asyncPull / 区域回拷 / 视觉缩放
    if (gsStaticCfg_.enableCompare)
    {
        if (action == AdaptiveActionId::AsyncPull && proposed.asyncPull) return false;
        if (action == AdaptiveActionId::RegionPresentPull && proposed.regionPresentPull) return false;
        if (action == AdaptiveActionId::PerfLadderScale && proposed.perfLadderActive) return false;
    }

    // BatcherV2 与旧 sameStateBatching 互斥；子参数依赖主开关已启用
    if (action == AdaptiveActionId::SameStateBatching && gsStaticCfg_.useBatcherV2 && proposed.sameStateBatching)
        return false;
    if (action == AdaptiveActionId::BatcherV2MaxPrims && !gsStaticCfg_.useBatcherV2)
        return false;
    if (action == AdaptiveActionId::BatchMaxPrims && !gsStaticCfg_.enableBatching)
        return false;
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
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (isActionRequiresRestart(action))
        return recordAudit(SwitchDecisionStatus::RejectedRequiresRestart);
    if (action == AdaptiveActionId::PerfLadderScale && !cfg_.allowVisualScaling)
        return recordAudit(SwitchDecisionStatus::RejectedSafetyBoundary);
    if (!checkMutexConstraints(action, proposed))
        return recordAudit(SwitchDecisionStatus::RejectedMutexConstraint);

    const size_t actIdx = static_cast<size_t>(action);
    if (currentFrame < actionCooldownUntil_[actIdx])
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (lastSwitchFrame_ > 0ull && (currentFrame - lastSwitchFrame_) < cfg_.switchCooldownFrames)
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (currentFrame - switchRateWindowStart_ >= 3600ull)
    {
        switchRateWindowStart_ = currentFrame;
        switchesInLast3600_ = 0u;
    }
    if (switchesInLast3600_ >= cfg_.maxSwitchesPer3600Frames)
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);

    // 夹紧合法区间并通过双缓冲无锁发布给模拟线程与 GS 线程
    previousState_ = activeState_;
    activeState_ = proposed;
    activeState_.batchMaxPrims = std::clamp(activeState_.batchMaxPrims, 1u, 256u);
    activeState_.batcherV2MaxPrims = std::clamp(activeState_.batcherV2MaxPrims, 1u, 1024u);
    activeState_.eeSliceBudget = std::clamp(activeState_.eeSliceBudget, 256u, 4096u);
    publishHotState(activeState_);

    inVerifyWindow_ = true;
    pendingVerifyAction_ = action;
    verifyStartFrame_ = currentFrame;
    preSwitchP95Ms_ = snapAgg.p95FrameMs;
    preSwitchMaxMs_ = snapAgg.maxFrameMs;
    preSwitchFallbacks_ = snapAgg.totalFallbackCount;

    lastSwitchFrame_ = currentFrame;
    ++switchesInLast3600_;
    switchesAppliedTotal_.fetch_add(1u, std::memory_order_relaxed);
    return recordAudit(SwitchDecisionStatus::Applied);
}

bool RecompFeedbackEngine::RevertAction(uint64_t currentFrame) noexcept
{
    if (!inVerifyWindow_)
    {
        activeState_ = baselineState_;
        publishHotState(activeState_);
        return false;
    }

    // 自动回滚到动作前状态，并施加 1x/2x/4x/8x 指数退避冷却
    activeState_ = previousState_;
    publishHotState(activeState_);
    ++rollbackCount_;

    const size_t actIdx = static_cast<size_t>(pendingVerifyAction_);
    const uint32_t lvl = std::min(actionBackoffLevel_[actIdx], 3u);
    actionCooldownUntil_[actIdx] = currentFrame +
        (static_cast<uint64_t>(cfg_.demoteCooldownFrames) << lvl);
    actionBackoffLevel_[actIdx] = lvl + 1u;

    const WindowAggregate snapAgg = LastWindowAggregate();
    auditLog_.push_back(SwitchAuditRecord{
        currentFrame, pendingVerifyAction_,
        SwitchDecisionStatus::RolledBackDegraded, snapAgg.p95FrameMs});

    if (rollbackCount_ >= cfg_.maxRollbacksBeforeFreeze)
    {
        activeState_ = baselineState_;
        publishHotState(activeState_);
        frozenAtBaseline_.store(true, std::memory_order_release);
    }
    inVerifyWindow_ = false;
    return true;
}

void RecompFeedbackEngine::evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept
{
    if (!inVerifyWindow_) return;
    if (agg.endFrameIndex < verifyStartFrame_ + cfg_.verifyWindowFrames) return;

    const bool p95Degraded = (preSwitchP95Ms_ > 0.1f) && (agg.p95FrameMs > preSwitchP95Ms_ * cfg_.p95DegradeRatio);
    const bool maxDegraded = (preSwitchMaxMs_ > 0.1f) && (agg.maxFrameMs > preSwitchMaxMs_ * cfg_.maxFrameDegradeRatio);
    const bool fbSpiked = agg.totalFallbackCount > (preSwitchFallbacks_ + 8ull);

    if (p95Degraded || maxDegraded || fbSpiked)
    {
        (void)RevertAction(agg.endFrameIndex);
    }
    else
    {
        uint64_t expectedZero = 0ull;
        convergenceFrame_.compare_exchange_strong(expectedZero, agg.endFrameIndex, std::memory_order_relaxed);
        inVerifyWindow_ = false;
    }
}

ProfilingSnapshot RecompFeedbackEngine::CaptureProfilingSnapshot() const noexcept
{
    ProfilingSnapshot ps{};
    ps.totalFrames = completedFrames_.load(std::memory_order_acquire);
    ps.convergenceFrame = convergenceFrame_.load(std::memory_order_relaxed);
    ps.lastTickOverheadUs = lastTickOverheadUs_.load(std::memory_order_relaxed);
    ps.maxTickOverheadUs = maxTickOverheadUs_.load(std::memory_order_relaxed);
    ps.promotedEntries = promotedCount_;
    ps.lruEvictions = lruEvictions_;
    ps.switchesApplied = switchesAppliedTotal_.load(std::memory_order_relaxed);
    ps.rollbackCount = rollbackCount_;
    ps.frozenAtBaseline = frozenAtBaseline_.load(std::memory_order_acquire);

    const uint64_t nowUs = SteadyNowUs();
    const uint64_t wallUs = (initWallTimeUs_ > 0ull && nowUs > initWallTimeUs_) ? (nowUs - initWallTimeUs_) : 1ull;
    ps.workerCpuPercentOneCore =
        (static_cast<double>(workerCpuTimeUs_.load(std::memory_order_relaxed)) * 100.0) / static_cast<double>(wallUs);

    uint64_t memBytes = sizeof(*this);
    if (hotTable_ != nullptr) memBytes += sizeof(*hotTable_);
    if (frameRing_ != nullptr) memBytes += sizeof(*frameRing_);
    memBytes += promotedArtifactBytes_;
    ps.estimatedMemoryBytes = memBytes;
    return ps;
}

} // namespace ps2x::feedback
