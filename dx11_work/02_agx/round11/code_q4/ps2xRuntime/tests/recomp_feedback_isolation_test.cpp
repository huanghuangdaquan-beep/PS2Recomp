// File: ps2xRuntime/tests/recomp_feedback_isolation_test.cpp
// 说明：Round11 Q4 自检单元测试 + 36000 帧多轮隔离压测（含 QPC 墙钟 vs QueryThreadCycleTime 交叉证伪）。
#include "runtime/recomp_feedback.h"
#include "runtime/recomp_feedback_config.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
using namespace ps2x::feedback;

constexpr uint64_t kTestImageHash = 0x5053325852313151ull;
constexpr double kNominalCpuGhz = 3.70; // i3-4170 基准主频 3.70 GHz，仅用于周期折算参考

void DummyFastEntry() noexcept {}

inline uint64_t ReadThreadCycles() noexcept
{
#ifdef _WIN32
    ULONG64 c = 0ull;
    if (::QueryThreadCycleTime(::GetCurrentThread(), &c)) return static_cast<uint64_t>(c);
#endif
    return 0ull;
}

inline uint64_t ReadThreadCpuUs() noexcept
{
#ifdef _WIN32
    FILETIME c{}, e{}, k{}, u{};
    if (::GetThreadTimes(::GetCurrentThread(), &c, &e, &k, &u))
    {
        auto toU64 = [](const FILETIME &ft) noexcept -> uint64_t {
            return (static_cast<uint64_t>(ft.dwHighDateTime) << 32u) | ft.dwLowDateTime;
        };
        return (toU64(k) + toU64(u)) / 10ull;
    }
#endif
    return 0ull;
}

inline void FnvMix(uint64_t &h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
}

PromotionBuilderFn MakeFastBuilder(std::atomic<uint32_t> &builtCounter)
{
    return [&builtCounter](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact> {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = reinterpret_cast<void *>(&DummyFastEntry);
        art->estimatedByteSize = 4096u;
        builtCounter.fetch_add(1u, std::memory_order_release);
        return art;
    };
}

void DrainDeterministically(RecompFeedbackEngine &engine,
                            const std::atomic<uint32_t> &built,
                            uint32_t &committed)
{
    uint32_t idle = 0u;
    for (int i = 0; i < 60; ++i)
    {
        const uint32_t c = engine.CommitReadyPromotionsOnMainThread();
        if (c > 0u)
        {
            committed += c;
            idle = 0u;
        }
        else if (committed >= built.load(std::memory_order_acquire) && ++idle >= 3u)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(150));
    }
    committed += engine.CommitReadyPromotionsOnMainThread();
}

// 单元测试 1：默认关闭时零线程、零提升、零行为变化
bool TestDefaultDisabled()
{
    RecompFeedbackConfig cfg{}; // 默认 enable=false, enableIncrementalTick=false
    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    FrameTelemetrySample s{};
    s.frameIndex = 1u;
    s.frameTimeMs = 16.6f;
    engine.RecordBlockHit(BlockDomain::EeFunction, 0x00100000u, 0x1111ull, 1000000ull);
    engine.RecordFrameAndTick(s);

    const bool ok = !engine.IsEnabled() &&
                    !engine.IsWorkerRunning() &&
                    engine.PromotedCount() == 0u &&
                    engine.DirtyCandidateCount() == 0u &&
                    built.load() == 0u;
    engine.Shutdown();
    return ok;
}

// 单元测试 2：增量惰性老化与冷却解除（验证 300 帧老化后不误保热 + 冷却后可再提升）
bool TestIncrementalAgingAndCooldown()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.decayWindowFrames = 60u;
    cfg.hotMinHits = 32u;
    cfg.hotMinCycles = 32000ull;
    cfg.maxPromotedFallbacks = 2u;
    cfg.demoteCooldownFrames = 90u;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    constexpr uint32_t kPc = 0x00102000u;
    constexpr uint64_t kHash = 0xAAAABBBBCCCCDDDDull;
    uint32_t committed = 0u;

    // 1. 预热触发提升
    for (uint32_t f = 1u; f <= 60u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
        if ((f % 30u) == 0u) DrainDeterministically(engine, built, committed);
    }
    const bool promotedFirst = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) != nullptr);

    // 2. 注入 2 次回退触发降级进入 Cooldown
    engine.RecordBlockFallback(BlockDomain::EeFunction, kPc, FallbackReason::GuardReject);
    engine.RecordBlockFallback(BlockDomain::EeFunction, kPc, FallbackReason::GuardReject);
    const bool demoted = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) == nullptr);

    // 3. 推进超过冷却窗口（90 帧）并继续命中，验证惰性冷却解除与再提升
    for (uint32_t f = 61u; f <= 240u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
        if ((f % 30u) == 0u) DrainDeterministically(engine, built, committed);
    }
    const bool repromoted = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) != nullptr);

    engine.Shutdown();
    return promotedFirst && demoted && repromoted;
}

// 单元测试 3：代码 epoch 失效清空旧提升产物与脏候选表
bool TestEpochInvalidation()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.hotMinHits = 16u;
    cfg.hotMinCycles = 16000ull;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    constexpr uint32_t kPc = 0x00103000u;
    constexpr uint64_t kHash = 0x123456789ABCDEF0ull;
    uint32_t committed = 0u;
    for (uint32_t f = 1u; f <= 30u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
    }
    DrainDeterministically(engine, built, committed);
    const bool beforeInv = (engine.PromotedCount() == 1u);

    const uint32_t ep0 = engine.CurrentCodeEpoch();
    engine.NotifyCodeInvalidated();
    const bool afterInv = (engine.CurrentCodeEpoch() == ep0 + 1u) &&
                          (engine.PromotedCount() == 0u) &&
                          (engine.TotalPromotedBytes() == 0u) &&
                          (engine.DirtyCandidateCount() == 0u) &&
                          (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) == nullptr);
    engine.Shutdown();
    return beforeInv && afterInv;
}

// 单元测试 4：自适应热切退化自动回退
bool TestDegradeRollback()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.verifyWindowFrames = 60u;
    cfg.p95DegradeRatio = 1.08f;

    GSDx11Config gsCfg{};
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, nullptr);

    // 基线窗口 15ms
    for (uint32_t f = 1u; f <= 60u; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 15.0f;
        engine.RecordFrameAndTick(s);
    }

    HotSwitchableState next = engine.CurrentHotState();
    next.batchMaxPrims = 128u;
    const bool applied = (engine.TryApplyHotSwitch(AdaptiveActionId::BatchMaxPrims, next, 60u) ==
                          SwitchDecisionStatus::Applied);

    // 验证窗口内注入 22ms 退化
    for (uint32_t f = 61u; f <= 150u; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 22.0f;
        engine.RecordFrameAndTick(s);
    }

    const bool rolledBack = (engine.RollbackCount() >= 1u &&
                             engine.CurrentHotState().batchMaxPrims == 256u);
    engine.Shutdown();
    return applied && rolledBack;
}

// 单元测试 5：高频并发 worker 提升 + 主线程连续 tick/invalidate 压力（验证无死锁/无崩溃）
bool TestConcurrentWorkerAndTickStress()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 15u;
    cfg.hotMinHits = 16u;
    cfg.hotMinCycles = 16000ull;
    cfg.maxPromotedCacheEntries = 32u;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    for (uint32_t f = 1u; f <= 1200u; ++f)
    {
        for (uint32_t k = 0u; k < 24u; ++k)
        {
            const uint32_t pc = 0x00110000u + k * 0x80u;
            const uint64_t h = 0x900000ull + k;
            (void)engine.LookupPromoted(BlockDomain::EeFunction, pc, h);
            engine.RecordBlockHit(BlockDomain::EeFunction, pc, h, 2000ull);
        }
        if (f == 400u || f == 800u)
        {
            engine.NotifyCodeInvalidated();
        }
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
    }
    const bool ok = engine.IsWorkerRunning() &&
                    (engine.TotalPromotedBytes() <= RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    engine.Shutdown();
    return ok;
}

struct BenchOptions
{
    uint32_t frames = 36000u;
    uint32_t rounds = 5u;
    bool incremental = false;
    bool withWorker = true;
    bool injectFaults = false;
    bool pinThread = false;
};

struct RoundSummary
{
    double minWallUs = 0.0;
    double avgWallUs = 0.0;
    double p50WallUs = 0.0;
    double p95WallUs = 0.0;
    double p99WallUs = 0.0;
    double maxWallUs = 0.0;
    double maxLookupWallUs = 0.0;
    double maxTickWallUs = 0.0;
    double p99CpuEstUs = 0.0;
    double maxCpuEstUs = 0.0;
    uint32_t maxWallFrame = 0u;
    bool maxWasDecay = false;
    bool maxWasWindow = false;
    uint32_t maxCommitted = 0u;
    bool maxPreemptionSuspect = false;
    uint64_t totalThreadCpuUs = 0ull;
    uint64_t snapshotHash = 0ull;
    size_t peakBytes = 0u;
    uint32_t finalPromoted = 0u;
    bool workerStarted = false;
};

RoundSummary RunIsolatedRound(const BenchOptions &opt)
{
    RoundSummary out{};

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.enableIncrementalTick = opt.incremental;
    cfg.enableStageProbe = true;
    cfg.windowFrames = 60u;
    cfg.decayWindowFrames = 300u;
    cfg.hotMinHits = 128u;
    cfg.hotMinCycles = 50000ull;

    GSDx11Config gsCfg{};
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;

    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash,
                      opt.withWorker ? MakeFastBuilder(built) : PromotionBuilderFn{});
    out.workerStarted = engine.IsWorkerRunning();

    std::vector<double> wallUsList;
    std::vector<double> cpuEstUsList;
    wallUsList.reserve(opt.frames);
    cpuEstUsList.reserve(opt.frames);

    const uint64_t cpuBeforeUs = ReadThreadCpuUs();

    for (uint32_t frame = 1u; frame <= opt.frames; ++frame)
    {
        if (opt.injectFaults && frame == 15000u)
        {
            engine.NotifyCodeInvalidated();
        }

        const auto t0 = std::chrono::steady_clock::now();
        const uint64_t c0 = ReadThreadCycles();

        // 模拟 16 个热块的 Lookup + RecordBlockHit（与审计补充口径一致）
        for (uint32_t i = 0u; i < 16u; ++i)
        {
            const uint32_t pc = 0x00100000u + i * 0x100u;
            const uint64_t h = 0x700000ull + i;
            (void)engine.LookupPromoted(BlockDomain::EeFunction, pc, h);
            engine.RecordBlockHit(BlockDomain::EeFunction, pc, h, 2400ull, true, (frame & 3u) != 0u);
        }
        const auto tAfterLookup = std::chrono::steady_clock::now();

        FrameTelemetrySample sample{};
        sample.frameIndex = frame;
        sample.timestampUs = static_cast<uint64_t>(frame) * 16667ull;
        sample.frameTimeMs = 15.8f;
        sample.gsPrims = 1200u;
        sample.gsDraws = 64u;
        engine.RecordFrameAndTick(sample);

        const uint64_t c1 = ReadThreadCycles();
        const auto t1 = std::chrono::steady_clock::now();

        const double wallUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
        const double lookupUs = std::chrono::duration<double, std::micro>(tAfterLookup - t0).count();
        const double tickUs = std::chrono::duration<double, std::micro>(t1 - tAfterLookup).count();
        const double cpuEstUs = static_cast<double>(c1 - c0) / (kNominalCpuGhz * 1000.0);

        wallUsList.push_back(wallUs);
        cpuEstUsList.push_back(cpuEstUs);
        if (lookupUs > out.maxLookupWallUs) out.maxLookupWallUs = lookupUs;
        if (tickUs > out.maxTickWallUs) out.maxTickWallUs = tickUs;

        if (wallUs > out.maxWallUs)
        {
            const TickStageTiming &st = engine.LastTickStageTiming();
            out.maxWallUs = wallUs;
            out.maxWallFrame = frame;
            out.maxWasDecay = st.ranDecay;
            out.maxWasWindow = st.ranWindowAgg;
            out.maxCommitted = st.committedCount;
            // 墙钟显著大于线程真实执行周期（>4x 且差值 >500us），判定为 OS 抢占嫌疑
            out.maxPreemptionSuspect = (wallUs > 500.0 && wallUs > cpuEstUs * 4.0 && (wallUs - cpuEstUs) > 500.0);
        }

        if (engine.TotalPromotedBytes() > out.peakBytes)
        {
            out.peakBytes = engine.TotalPromotedBytes();
        }
    }

    out.totalThreadCpuUs = ReadThreadCpuUs() - cpuBeforeUs;
    out.finalPromoted = engine.PromotedCount();

    double sum = 0.0;
    for (double v : wallUsList) sum += v;
    out.avgWallUs = sum / static_cast<double>(wallUsList.size());
    std::sort(wallUsList.begin(), wallUsList.end());
    std::sort(cpuEstUsList.begin(), cpuEstUsList.end());

    const size_t n = wallUsList.size();
    out.minWallUs = wallUsList.front();
    out.p50WallUs = wallUsList[(n - 1u) * 50u / 100u];
    out.p95WallUs = wallUsList[(n - 1u) * 95u / 100u];
    out.p99WallUs = wallUsList[(n - 1u) * 99u / 100u];
    out.p99CpuEstUs = cpuEstUsList[(n - 1u) * 99u / 100u];
    out.maxCpuEstUs = cpuEstUsList.back();

    uint64_t h = 14695981039346656037ull ^ kTestImageHash;
    FnvMix(h, out.finalPromoted);
    FnvMix(h, static_cast<uint64_t>(out.peakBytes));
    FnvMix(h, engine.CurrentCodeEpoch());
    FnvMix(h, engine.LastWindowAggregate().endFrameIndex);
    out.snapshotHash = h;

    engine.Shutdown();
    return out;
}

} // namespace

int main(int argc, char **argv)
{
    BenchOptions opt{};
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--incremental") == 0) opt.incremental = true;
        else if (std::strcmp(argv[i], "--no-worker") == 0) opt.withWorker = false;
        else if (std::strcmp(argv[i], "--inject") == 0) opt.injectFaults = true;
        else if (std::strcmp(argv[i], "--pin") == 0) opt.pinThread = true;
        else if (std::strcmp(argv[i], "--rounds") == 0 && i + 1 < argc)
        {
            opt.rounds = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
        {
            opt.frames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
    }

    // 1. 先跑确定性单元测试
    const bool t1 = TestDefaultDisabled();
    const bool t2 = TestIncrementalAgingAndCooldown();
    const bool t3 = TestEpochInvalidation();
    const bool t4 = TestDegradeRollback();
    const bool t5 = TestConcurrentWorkerAndTickStress();
    std::printf("[UNIT] default_off=%s aging_cooldown=%s epoch_inv=%s rollback=%s concurrent=%s\n",
                t1 ? "PASS" : "FAIL", t2 ? "PASS" : "FAIL", t3 ? "PASS" : "FAIL",
                t4 ? "PASS" : "FAIL", t5 ? "PASS" : "FAIL");
    if (!(t1 && t2 && t3 && t4 && t5)) return 1;

    // 2. 可选绑核与高优先级隔离（用于证伪 Windows 调度抢占）
    uintptr_t affinityMask = 0u;
#ifdef _WIN32
    if (opt.pinThread)
    {
        affinityMask = static_cast<uintptr_t>(1u << 2u); // 绑定至逻辑核 2，避开 CPU0 默认中断
        (void)::SetThreadAffinityMask(::GetCurrentThread(), static_cast<DWORD_PTR>(affinityMask));
        (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }
#endif

    std::printf("[BENCH] frames=%u rounds=%u incremental=%d worker=%d inject=%d pin=%d affinity=0x%zx\n",
                opt.frames, opt.rounds, opt.incremental ? 1 : 0, opt.withWorker ? 1 : 0,
                opt.injectFaults ? 1 : 0, opt.pinThread ? 1 : 0, affinityMask);

    for (uint32_t r = 1u; r <= opt.rounds; ++r)
    {
        const RoundSummary s = RunIsolatedRound(opt);
        std::printf("round=%u worker_started=%d wall_us[min=%.2f avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f] "
                    "sub_max[lookup=%.2f tick=%.2f] cpu_est_us[p99=%.2f max=%.2f] "
                    "max_ctx[frame=%u decay=%d win=%d commit=%u preempt_suspect=%d] "
                    "thread_cpu_us=%llu promoted=%u peak_bytes=%zu hash=0x%016llX\n",
                    r, s.workerStarted ? 1 : 0,
                    s.minWallUs, s.avgWallUs, s.p50WallUs, s.p95WallUs, s.p99WallUs, s.maxWallUs,
                    s.maxLookupWallUs, s.maxTickWallUs, s.p99CpuEstUs, s.maxCpuEstUs,
                    s.maxWallFrame, s.maxWasDecay ? 1 : 0, s.maxWasWindow ? 1 : 0,
                    s.maxCommitted, s.maxPreemptionSuspect ? 1 : 0,
                    static_cast<unsigned long long>(s.totalThreadCpuUs),
                    s.finalPromoted, s.peakBytes,
                    static_cast<unsigned long long>(s.snapshotHash));
    }
    return 0;
}