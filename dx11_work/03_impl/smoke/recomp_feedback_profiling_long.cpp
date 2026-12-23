// File: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp
// 说明：离线无窗口/无音频合成 trace profiling smoke。
// 验证：热点收敛帧数、每帧采集+决策耗时、后台线程空闲 CPU%、产物缓存字节数、
//       切换频次、重启项拒绝、compare 互斥约束，以及双跑快照哈希完全一致。

#include "runtime/recomp_feedback.h"
#include "runtime/recomp_feedback_config.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <set>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
using namespace ps2x::feedback;

constexpr uint32_t kTotalFrames = 36000u;
constexpr uint32_t kWindowFrames = 60u;
// round10 长 trace：在 12000 / 24000 帧附近注入退化注入（fallback 抖动 + 冷块 churn），验证热点收敛与降级回滚稳定性。
constexpr bool IsDegradationFrame(uint32_t f) noexcept
{
    return (f >= 11950u && f < 12050u) || (f >= 23950u && f < 24050u);
}
constexpr uint64_t kSyntheticImageHash = 0x5053325846424B31ull;
constexpr uint32_t kHotBlockCount = 12u;
constexpr uint32_t kColdBlockCount = 48u;

inline void FnvMixU64(uint64_t &h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
}

inline uint64_t SyntheticBlockHash(uint32_t pc, BlockDomain domain) noexcept
{
    uint64_t h = 14695981039346656037ull ^ kSyntheticImageHash;
    FnvMixU64(h, static_cast<uint64_t>(domain));
    FnvMixU64(h, static_cast<uint64_t>(pc));
    return h;
}

void DummyPromotedFastPath() noexcept {}

uint64_t GetProcessCpuTimeUs() noexcept
{
#if defined(_WIN32)
    FILETIME c{}, e{}, k{}, u{};
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        return 0ull;
    const auto toU64 = [](const FILETIME &ft) noexcept -> uint64_t
    {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32u) | static_cast<uint64_t>(ft.dwLowDateTime);
    };
    return (toU64(k) + toU64(u)) / 10ull;
#else
    return 0ull;
#endif
}

struct FrameRec
{
    uint32_t frame = 0u;
    double overheadUs = 0.0;
    double tickUs = 0.0;
    double commitUs = 0.0;
    bool degraded = false;
    bool committed = false;
    const char *stage = "";
};

struct SegmentStats
{
    double minUs = 0.0;
    double medianUs = 0.0;
    double p95Us = 0.0;
    double p99Us = 0.0;
    double maxUs = 0.0;
};

struct SyntheticRunResult
{
    uint64_t snapshotHash = 0ull;
    uint32_t convergenceFrame = 0u;
    double avgFrameOverheadUs = 0.0;
    double p95FrameOverheadUs = 0.0;
    double maxFrameOverheadUs = 0.0;
    SegmentStats tickStats{};   // round11 Q4：RecordFrameAndTick 段（含 16 次 Lookup/RecordHit 与窗口/老化）
    SegmentStats commitStats{}; // round11 Q4：CommitReadyPromotionsOnMainThread 安全点排空段
    uint64_t processCpuUs = 0ull; // 整进程用户+内核 CPU 时间（GetProcessTimes 口径）
    double idleCpuPercent = 0.0;
    size_t promotedBytes = 0u;
    uint32_t promotedCount = 0u;
    uint32_t switchCount = 0u;
    uint32_t rollbackCount = 0u;
    bool guardChecksPassed = true;
    std::vector<FrameRec> topFrames;
};

inline const char *StageOf(uint32_t frame) noexcept
{
    if (frame < 12000u) return "early";
    if (frame < 24000u) return "mid";
    return "late";
}

SyntheticRunResult RunSyntheticTraceOnce()
{
    SyntheticRunResult out{};

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.allowVisualScaling = false;
    cfg.windowFrames = kWindowFrames;
    cfg.decayWindowFrames = 300u;
    cfg.hotMinHits = 128u;
    cfg.hotMinCycles = 50000ull;
    cfg.hotCycleSharePermille = 15u;
    cfg.switchCooldownFrames = 180u;
    cfg.verifyWindowFrames = 120u;
    cfg.maxSwitchesPer3600Frames = 6u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.useBatcherV2 = false;

    std::atomic<uint32_t> builtCount{0u};
    PromotionBuilderFn builder = [&builtCount](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact>
    {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = reinterpret_cast<void *>(&DummyPromotedFastPath);
        art->estimatedByteSize = 4096u;
        builtCount.fetch_add(1u, std::memory_order_release);
        return art;
    };

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kSyntheticImageHash, builder);

    // 校验必须重启项在决策层直接被拒绝
    {
        const HotSwitchableState cur = engine.CurrentHotState();
        if (engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, cur, 1u) !=
                SwitchDecisionStatus::RejectedRequiresRestart ||
            engine.TryApplyHotSwitch(AdaptiveActionId::EnableHwRt, cur, 1u) !=
                SwitchDecisionStatus::RejectedRequiresRestart)
        {
            out.guardChecksPassed = false;
        }
    }

    std::vector<double> frameOverheadsUs;
    frameOverheadsUs.reserve(kTotalFrames);
    std::vector<FrameRec> frameRecs;
    frameRecs.reserve(kTotalFrames);
    std::set<uint64_t> prevHotSet;
    size_t prevAuditSize = engine.AuditLog().size();
    uint32_t stableWindows = 0u;

    for (uint32_t frame = 1u; frame <= kTotalFrames; ++frame)
    {
        const auto t0 = std::chrono::steady_clock::now();

        for (uint32_t i = 0u; i < kHotBlockCount; ++i)
        {
            const BlockDomain dom = (i < 8u) ? BlockDomain::EeFunction : BlockDomain::Vu1MicroBlock;
            const uint32_t pc = (dom == BlockDomain::EeFunction)
                                    ? (0x00100000u + i * 0x100u)
                                    : (0x00000040u + (i - 8u) * 0x40u);
            const uint64_t hash = SyntheticBlockHash(pc, dom);
            for (uint32_t h = 0u; h < 8u; ++h)
            {
                (void)engine.LookupPromoted(dom, pc, hash);
                engine.RecordBlockHit(dom, pc, hash, 1200ull, true, (h & 1u) == 0u);
            }
        }

        const uint32_t coldPc = 0x00200000u + (frame % kColdBlockCount) * 0x80u;
        engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                              coldPc,
                              SyntheticBlockHash(coldPc, BlockDomain::EeBasicBlock),
                              80ull);
        // 退化注入：额外一批随机冷块 churn，模拟负载抖动导致的热点漂移
        if (IsDegradationFrame(frame))
        {
            for (uint32_t c = 0u; c < 8u; ++c)
            {
                const uint32_t churnPc = 0x00300000u + ((frame * 7u + c * 13u) & 0x1FFFu) * 0x80u;
                engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                                      churnPc,
                                      SyntheticBlockHash(churnPc, BlockDomain::EeBasicBlock),
                                      40ull);
            }
        }

        FrameTelemetrySample sample{};
        sample.frameIndex = frame;
        sample.timestampUs = static_cast<uint64_t>(frame) * 16667ull;
        sample.frameTimeMs = (frame <= 600u) ? 19.2f : 15.8f;
        sample.gsPrims = 1200u + (frame % 32u) * 16u;
        sample.gsDraws = 64u + (frame % 8u);
        sample.gsUploadBytes = 65536u;
        sample.eeDispatches = 96u;
        sample.vu1Kicks = 16u;
        sample.vu1Stalls = 4u;
        // 退化注入：抖动段抬高 fallbackCount，观察策略是否稳定、不产生异常切换/回滚风暴
        sample.fallbackCount = IsDegradationFrame(frame) ? 12u : 0u;
        sample.backendChoice = 1u;

        engine.RecordFrameAndTick(sample);
        const auto tTick = std::chrono::steady_clock::now();
        const uint32_t committedNow = engine.CommitReadyPromotionsOnMainThread();
        const auto t1 = std::chrono::steady_clock::now();

        const double overheadUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
        frameOverheadsUs.push_back(overheadUs);
        frameRecs.push_back(FrameRec{frame, overheadUs,
            std::chrono::duration<double, std::micro>(tTick - t0).count(),
            std::chrono::duration<double, std::micro>(t1 - tTick).count(),
            IsDegradationFrame(frame), committedNow > 0u, StageOf(frame)});

        if ((frame % kWindowFrames) == 0u)
        {
            // 窗口边界等待后台线程提交就绪，保证双跑结果严格确定
            for (int spin = 0; spin < 20; ++spin)
            {
                if (engine.CommitReadyPromotionsOnMainThread() > 0u)
                    break;
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
            (void)engine.CommitReadyPromotionsOnMainThread();

            std::set<uint64_t> curHotSet;
            for (uint32_t i = 0u; i < kHotBlockCount; ++i)
            {
                const BlockDomain dom = (i < 8u) ? BlockDomain::EeFunction : BlockDomain::Vu1MicroBlock;
                const uint32_t pc = (dom == BlockDomain::EeFunction)
                                        ? (0x00100000u + i * 0x100u)
                                        : (0x00000040u + (i - 8u) * 0x40u);
                if (engine.LookupPromoted(dom, pc, SyntheticBlockHash(pc, dom)) != nullptr)
                    curHotSet.insert((static_cast<uint64_t>(dom) << 32u) | pc);
            }

            size_t symDiff = 0u;
            for (uint64_t k : curHotSet)
                if (prevHotSet.find(k) == prevHotSet.end()) ++symDiff;
            for (uint64_t k : prevHotSet)
                if (curHotSet.find(k) == curHotSet.end()) ++symDiff;
            const size_t denom = std::max<size_t>(1u, std::max(curHotSet.size(), prevHotSet.size()));
            const double changeRate = static_cast<double>(symDiff) / static_cast<double>(denom);
            const bool noSwitchInWindow = (engine.AuditLog().size() == prevAuditSize);

            if (!curHotSet.empty() && changeRate < 0.05 && noSwitchInWindow)
            {
                ++stableWindows;
                if (out.convergenceFrame == 0u && stableWindows >= 2u)
                    out.convergenceFrame = frame;
            }
            else
            {
                stableWindows = 0u;
            }
            prevHotSet = std::move(curHotSet);
            prevAuditSize = engine.AuditLog().size();
        }
    }

    // 空闲 200ms 测量后台线程 CPU 占用（应为 0%）
    const uint64_t cpuBeforeUs = GetProcessCpuTimeUs();
    const auto wallBefore = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto wallAfter = std::chrono::steady_clock::now();
    const uint64_t cpuAfterUs = GetProcessCpuTimeUs();
    const double wallUs = std::chrono::duration<double, std::micro>(wallAfter - wallBefore).count();
    out.idleCpuPercent = (wallUs > 1.0 && cpuAfterUs >= cpuBeforeUs)
                             ? (static_cast<double>(cpuAfterUs - cpuBeforeUs) * 100.0 / wallUs)
                             : 0.0;

    std::vector<FrameRec> byCost = frameRecs;
    std::sort(byCost.begin(), byCost.end(), [](const FrameRec &a, const FrameRec &b) {
        return a.overheadUs > b.overheadUs;
    });
    out.topFrames.assign(byCost.begin(), byCost.begin() + std::min<size_t>(10u, byCost.size()));

    double sumUs = 0.0;
    for (double v : frameOverheadsUs) sumUs += v;
    out.avgFrameOverheadUs = sumUs / static_cast<double>(frameOverheadsUs.size());
    std::sort(frameOverheadsUs.begin(), frameOverheadsUs.end());
    out.p95FrameOverheadUs = frameOverheadsUs[static_cast<size_t>(frameOverheadsUs.size() * 95u / 100u)];
    out.maxFrameOverheadUs = frameOverheadsUs.back();

    // round11 Q4：分段 min/median/p95/p99/max（排序后最近秩，与既有 p95 下标口径一致）
    auto summarize = [](std::vector<double> v) -> SegmentStats {
        if (v.empty()) return {};
        std::sort(v.begin(), v.end());
        SegmentStats s;
        s.minUs = v.front();
        s.maxUs = v.back();
        s.medianUs = v[v.size() / 2u];
        s.p95Us = v[static_cast<size_t>(v.size() * 95u / 100u)];
        s.p99Us = v[static_cast<size_t>(v.size() * 99u / 100u)];
        return s;
    };
    std::vector<double> tickVals, commitVals;
    tickVals.reserve(frameRecs.size());
    commitVals.reserve(frameRecs.size());
    for (const FrameRec &r : frameRecs)
    {
        tickVals.push_back(r.tickUs);
        commitVals.push_back(r.commitUs);
    }
    out.tickStats = summarize(std::move(tickVals));
    out.commitStats = summarize(std::move(commitVals));
    out.processCpuUs = GetProcessCpuTimeUs();

    out.promotedBytes = engine.TotalPromotedBytes();
    out.promotedCount = engine.PromotedCount();
    out.rollbackCount = engine.RollbackCount();
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        if (rec.status == SwitchDecisionStatus::Applied ||
            rec.status == SwitchDecisionStatus::RolledBackDegraded)
            ++out.switchCount;
    }

    uint64_t h = 14695981039346656037ull;
    FnvMixU64(h, out.promotedCount);
    FnvMixU64(h, static_cast<uint64_t>(out.promotedBytes));
    FnvMixU64(h, engine.CurrentCodeEpoch());
    const HotSwitchableState &hs = engine.CurrentHotState();
    FnvMixU64(h, hs.sameStateBatching ? 1ull : 0ull);
    FnvMixU64(h, hs.batchMaxPrims);
    FnvMixU64(h, hs.regionPresentPull ? 1ull : 0ull);
    FnvMixU64(h, hs.asyncPull ? 1ull : 0ull);
    FnvMixU64(h, hs.batcherV2MaxPrims);
    FnvMixU64(h, hs.eeSliceBudget);
    const WindowAggregate &agg = engine.LastWindowAggregate();
    FnvMixU64(h, agg.endFrameIndex);
    FnvMixU64(h, agg.sampleCount);
    FnvMixU64(h, agg.totalGsPrims);
    FnvMixU64(h, agg.totalGsDraws);
    FnvMixU64(h, agg.totalFallbackCount);
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        FnvMixU64(h, rec.frameIndex);
        FnvMixU64(h, static_cast<uint64_t>(rec.action));
        FnvMixU64(h, static_cast<uint64_t>(rec.status));
    }
    out.snapshotHash = h;

    engine.Shutdown();
    return out;
}

bool RunStaticPolicyGuards()
{
    // 1. 总闸关闭：不得启动后台线程
    {
        RecompFeedbackConfig offCfg{};
        offCfg.enable = false;
        offCfg.enableHotPromotion = true;
        GSDx11Config gsCfg{};
        RecompFeedbackEngine offEngine;
        offEngine.Initialize(offCfg, gsCfg, kSyntheticImageHash, nullptr);
        const bool ok = !offEngine.IsEnabled() && !offEngine.IsWorkerRunning();
        offEngine.Shutdown();
        if (!ok) return false;
    }
    // 2. compare 模式：开启 asyncPull 必须被互斥约束拒绝
    {
        RecompFeedbackConfig cmpCfg{};
        cmpCfg.enable = true;
        cmpCfg.enableAdaptiveSwitches = true;
        GSDx11Config gsCmp{};
        gsCmp.enableCompare = true;
        RecompFeedbackEngine cmpEngine;
        cmpEngine.Initialize(cmpCfg, gsCmp, kSyntheticImageHash, nullptr);
        HotSwitchableState proposed = cmpEngine.CurrentHotState();
        proposed.asyncPull = true;
        const SwitchDecisionStatus st =
            cmpEngine.TryApplyHotSwitch(AdaptiveActionId::AsyncPull, proposed, 10u);
        cmpEngine.Shutdown();
        if (st != SwitchDecisionStatus::RejectedMutexConstraint) return false;
    }
    return true;
}
} // namespace

int main()
{
    // round11 Q4 隔离复测（默认关）：PS2X_ISOLATE_AFFINITY=1 时把本进程绑到 CPU0，
    // 用于区分跨核调度/迁移抢占与引擎内算法抖动；不改变任何反馈行为。
    if (const char *aff = std::getenv("PS2X_ISOLATE_AFFINITY"); aff && aff[0] == '1')
    {
        SetProcessAffinityMask(GetCurrentProcess(), 1ull);
    }

    const bool policyOk = RunStaticPolicyGuards();
    const SyntheticRunResult run1 = RunSyntheticTraceOnce();
    const SyntheticRunResult run2 = RunSyntheticTraceOnce();

    const bool hashMatch = (run1.snapshotHash == run2.snapshotHash);
    const bool overheadOk = (run1.p95FrameOverheadUs < 200.0);
    const bool cacheOk = (run1.promotedBytes <= RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    const bool switchOk = (run1.switchCount <= 6u);
    const bool idleOk = (run1.idleCpuPercent < 1.0);
    const bool allPass = policyOk && run1.guardChecksPassed && run2.guardChecksPassed &&
                         hashMatch && overheadOk && cacheOk && switchOk && idleOk;

    std::printf("=== RecompFeedback Synthetic Profiling Smoke ===\n");
    std::printf("frames=%u window=%u promoted=%u cache_bytes=%zu (limit=%zu)\n",
                kTotalFrames, kWindowFrames, run1.promotedCount, run1.promotedBytes,
                RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    std::printf("convergence_frame=%u switches_per_3600=%u rollbacks=%u\n",
                run1.convergenceFrame, run1.switchCount, run1.rollbackCount);
    std::printf("frame_overhead_us: avg=%.2f p95=%.2f max=%.2f (target<200.00)\n",
                run1.avgFrameOverheadUs, run1.p95FrameOverheadUs, run1.maxFrameOverheadUs);
    // round11 Q4：分段分布；median 与 p99 用于区分“稳定长尾”和“单次抢占”
    std::printf("tick_segment_us: min=%.2f median=%.2f p95=%.2f p99=%.2f max=%.2f\n",
                run1.tickStats.minUs, run1.tickStats.medianUs, run1.tickStats.p95Us,
                run1.tickStats.p99Us, run1.tickStats.maxUs);
    std::printf("commit_segment_us: min=%.2f median=%.2f p95=%.2f p99=%.2f max=%.2f\n",
                run1.commitStats.minUs, run1.commitStats.medianUs, run1.commitStats.p95Us,
                run1.commitStats.p99Us, run1.commitStats.maxUs);
    std::printf("process_cpu_total_us=%llu (user+kernel; wall=36000 frames)\n",
                static_cast<unsigned long long>(run1.processCpuUs));
    std::printf("worker_idle_cpu_pct=%.2f%% (target~0%%)\n", run1.idleCpuPercent);
    std::printf("top10_frame_cost_us: frame stage degraded committed tick_us commit_us overhead_us\n");
    for (const FrameRec &r : run1.topFrames)
    {
        std::printf("  #%05u %-5s %-7s %-9s tick=%.2f commit=%.2f total=%.2f\n",
                    r.frame, r.stage, r.degraded ? "yes" : "no",
                    r.committed ? "yes" : "no", r.tickUs, r.commitUs, r.overheadUs);
    }
    std::printf("hash_run1=0x%016llX hash_run2=0x%016llX match=%s\n",
                static_cast<unsigned long long>(run1.snapshotHash),
                static_cast<unsigned long long>(run2.snapshotHash),
                hashMatch ? "YES" : "NO");
    std::printf("policy_guards=%s status=%s\n",
                (policyOk && run1.guardChecksPassed) ? "PASS" : "FAIL",
                allPass ? "PASS" : "FAIL");

    return allPass ? 0 : 1;
}