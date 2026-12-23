// File: ps2xRuntime/tests/recomp_feedback_long_trace.cpp
// 说明：>=36000 帧长时合成 trace profiling smoke。
// 覆盖：多窗口/多渲染目标阶段切换、Zipf 风格真实感冷热分布、热点块回退降级与冷却后再提升、
//       黑名单防震荡、代码失效（NotifyCodeInvalidated）后淘汰与重新收敛、
//       自适应热切成功与退化自动回退、多 per-game key（codeImageHash64）隔离与双跑哈希一致。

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
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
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

// 36000 帧 = 10 分钟 @ 60fps
constexpr uint32_t kTotalFrames = 36000u;
constexpr uint32_t kWindowFrames = 60u;
constexpr uint32_t kDecayWindowFrames = 300u;

// 多 per-game 隔离用的两个独立匿名镜像哈希（禁止使用游戏名）
constexpr uint64_t kGameAImageHash = 0x505332584C4F4E47ull;
constexpr uint64_t kGameBImageHash = 0x5053325849534F4Cull;

// 阶段划分帧号
constexpr uint32_t kPhaseHealthySwitchFrame = 3000u;
constexpr uint32_t kPhaseFallbackInjectFrame = 9001u;
constexpr uint32_t kPhaseDegradeSwitchFrame = 9600u;
constexpr uint32_t kPhaseBlacklistCycle2Frame = 10501u;
constexpr uint32_t kPhaseBlacklistCycle3Frame = 12001u;
constexpr uint32_t kPhaseCodeInvalidateFrame = 15000u;

// 热点/温点/冷尾规模：少数热块占绝大多数周期，冷块低命中轮转
constexpr uint32_t kHotBlockCount = 16u;
constexpr uint32_t kWarmBlockCount = 24u;
constexpr uint32_t kColdBlockCount = 512u;

// 硬件口径阈值（i3-4170 2C4T / HD4400 / 12GB DDR3-1333 UMA）
constexpr uint32_t kMaxInitialConvergenceFrame = 600u;
constexpr uint32_t kMaxReconvergenceDeltaFrames = 900u;
constexpr double kMaxAvgFrameOverheadUs = 25.0;
constexpr double kMaxP95FrameOverheadUs = 200.0;
constexpr double kMaxPeakFrameOverheadUs = 2000.0;
constexpr double kMaxIdleCpuPercent = 1.0;

inline void FnvMixU64(uint64_t &h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
}

inline uint64_t MakeBlockHash(uint64_t imageHash, uint32_t pc, BlockDomain domain) noexcept
{
    uint64_t h = 14695981039346656037ull ^ imageHash;
    FnvMixU64(h, static_cast<uint64_t>(domain));
    FnvMixU64(h, static_cast<uint64_t>(pc));
    return h;
}

void DummyFastPathEntry() noexcept {}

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

struct BlockSpec
{
    BlockDomain domain = BlockDomain::EeFunction;
    uint32_t pc = 0u;
    uint32_t hitsPerFrame = 1u;
    uint64_t cyclesPerHit = 100u;
};

// 构造场景 A / 场景 B 的 Zipf 风格热点分布（前 16 个热块覆盖 >85% 执行周期）
std::array<BlockSpec, kHotBlockCount> BuildHotSet(uint32_t baseEePc, uint32_t baseVuPc) noexcept
{
    std::array<BlockSpec, kHotBlockCount> set{};
    for (uint32_t i = 0u; i < kHotBlockCount; ++i)
    {
        const bool isEe = (i < 10u);
        set[i].domain = isEe ? BlockDomain::EeFunction : BlockDomain::Vu1MicroBlock;
        set[i].pc = isEe ? (baseEePc + i * 0x100u) : (baseVuPc + (i - 10u) * 0x40u);
        // 越靠前越热：rank 0..3 极热，rank 4..15 次热
        set[i].hitsPerFrame = (i < 4u) ? (12u - i * 2u) : (4u + (i % 3u));
        set[i].cyclesPerHit = (i < 4u) ? (3200ull - i * 400ull) : (1100ull + (i % 4u) * 200ull);
    }
    return set;
}

// 窗口边界确定性排空后台已构建产物，确保双跑哈希严格一致
void DrainPromotionsDeterministically(RecompFeedbackEngine &engine,
                                     const std::atomic<uint32_t> &builtCount,
                                     uint32_t &committedTotal)
{
    uint32_t idlePolls = 0u;
    for (int spin = 0; spin < 50; ++spin)
    {
        const uint32_t c = engine.CommitReadyPromotionsOnMainThread();
        if (c > 0u)
        {
            committedTotal += c;
            idlePolls = 0u;
        }
        else if (committedTotal >= builtCount.load(std::memory_order_acquire) && ++idlePolls >= 3u)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(150));
    }
    committedTotal += engine.CommitReadyPromotionsOnMainThread();
}

struct LongTraceResult
{
    uint64_t snapshotHash = 0ull;
    uint32_t initialConvergenceFrame = 0u;
    uint32_t reconvergenceFrame = 0u;
    double avgFrameOverheadUs = 0.0;
    double p95FrameOverheadUs = 0.0;
    double maxFrameOverheadUs = 0.0;
    double idleCpuPercent = 0.0;
    size_t peakPromotedBytes = 0u;
    size_t finalPromotedBytes = 0u;
    uint32_t finalPromotedCount = 0u;
    uint32_t switchAppliedCount = 0u;
    uint32_t rollbackCount = 0u;
    uint32_t totalInjectedFallbacks = 0u;

    // 退化与失效专项断言结果
    bool restartGuardsPassed = false;
    bool healthySwitchKept = false;
    bool demoteOnFallbackPassed = false;
    bool repromoteAfterCooldownPassed = false;
    bool blacklistStickyPassed = false;
    bool degradeRollbackPassed = false;
    bool invalidateEvictionPassed = false;
    bool reconvergencePassed = false;
};

LongTraceResult RunLongTraceOnce(uint64_t imageHash, uint32_t pcOffsetSalt)
{
    LongTraceResult out{};

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.allowVisualScaling = false;
    cfg.windowFrames = kWindowFrames;
    cfg.decayWindowFrames = kDecayWindowFrames;
    cfg.hotMinHits = 128u;
    cfg.hotMinCycles = 50000ull;
    cfg.hotCycleSharePermille = 15u;
    cfg.maxFallbackPermille = 50u;
    cfg.maxPromotedFallbacks = 2u;
    cfg.demoteCooldownFrames = 600u;
    cfg.maxDemotionsBeforeBlacklist = 3u;
    cfg.maxPromotedCacheEntries = 256u;
    cfg.maxWorkerBatchPerTick = 4u;
    cfg.switchCooldownFrames = 180u;
    cfg.verifyWindowFrames = 120u;
    cfg.maxSwitchesPer3600Frames = 6u;
    cfg.maxRollbacksBeforeFreeze = 3u;
    cfg.p95DegradeRatio = 1.08f;
    cfg.maxFrameDegradeRatio = 1.25f;
    cfg.eeSliceBudgetDefault = 1024u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.useBatcherV2 = false;
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;
    gsCfg.sameStateBatching = false;
    gsCfg.regionPresentPull = true;
    gsCfg.asyncPull = false;
    gsCfg.enablePerfLadder = false;

    std::atomic<uint32_t> builtCount{0u};
    PromotionBuilderFn builder = [&builtCount](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact>
    {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = reinterpret_cast<void *>(&DummyFastPathEntry);
        // 模拟真实特化元数据+小块分派表占用（4KiB~8KiB）
        art->estimatedByteSize = (req.targetTier == ExecutionTier::Tier2Fused) ? 8192u : 4096u;
        builtCount.fetch_add(1u, std::memory_order_release);
        return art;
    };

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, imageHash, builder);

    // 校验必须重启项在决策层被直接拒绝
    {
        const HotSwitchableState cur = engine.CurrentHotState();
        const bool r1 = (engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, cur, 1u) ==
                         SwitchDecisionStatus::RejectedRequiresRestart);
        const bool r2 = (engine.TryApplyHotSwitch(AdaptiveActionId::EnableHwRt, cur, 1u) ==
                         SwitchDecisionStatus::RejectedRequiresRestart);
        const bool r3 = (engine.TryApplyHotSwitch(AdaptiveActionId::PerfLadderScale, cur, 1u) ==
                         SwitchDecisionStatus::RejectedSafetyBoundary);
        out.restartGuardsPassed = (r1 && r2 && r3);
    }

    const auto hotSetA = BuildHotSet(0x00100000u + pcOffsetSalt, 0x00000040u + (pcOffsetSalt & 0xFFu));
    const auto hotSetB = BuildHotSet(0x00140000u + pcOffsetSalt, 0x00000440u + (pcOffsetSalt & 0xFFu));

    std::vector<double> frameOverheadsUs;
    frameOverheadsUs.reserve(kTotalFrames);

    std::set<uint64_t> prevHotSet;
    uint32_t stableWindows = 0u;
    uint32_t committedTotal = 0u;
    bool inPostInvalidatePhase = false;

    for (uint32_t frame = 1u; frame <= kTotalFrames; ++frame)
    {
        // 在帧 15000 模拟代码自修改 / overlay DMA 覆盖导致的全局代码失效
        if (frame == kPhaseCodeInvalidateFrame)
        {
            const uint32_t epochBefore = engine.CurrentCodeEpoch();
            engine.NotifyCodeInvalidated();
            const uint32_t epochAfter = engine.CurrentCodeEpoch();

            bool allOldEvicted = (engine.PromotedCount() == 0u &&
                                  engine.TotalPromotedBytes() == 0u &&
                                  epochAfter == epochBefore + 1u);
            for (const auto &b : hotSetA)
            {
                if (engine.LookupPromoted(b.domain, b.pc, MakeBlockHash(imageHash, b.pc, b.domain)) != nullptr)
                {
                    allOldEvicted = false;
                }
            }
            out.invalidateEvictionPassed = allOldEvicted;
            inPostInvalidatePhase = true;
            prevHotSet.clear();
            stableWindows = 0u;
        }

        const auto t0 = std::chrono::steady_clock::now();

        const auto &activeHotSet = inPostInvalidatePhase ? hotSetB : hotSetA;

        // 1. 热点块执行（多窗口/多渲染目标场景下占主体执行周期）
        for (uint32_t i = 0u; i < kHotBlockCount; ++i)
        {
            const auto &b = activeHotSet[i];
            const uint64_t bHash = MakeBlockHash(imageHash, b.pc, b.domain);
            for (uint32_t h = 0u; h < b.hitsPerFrame; ++h)
            {
                (void)engine.LookupPromoted(b.domain, b.pc, bHash);
                engine.RecordBlockHit(b.domain, b.pc, bHash, b.cyclesPerHit, true, ((h + frame) & 3u) != 0u);
            }
        }

        // 2. 温点块（每帧命中 2 个，模拟多渲染目标辅助 pass：阴影/后处理/UI）
        const uint32_t rtPhase = (frame / 1800u) % 4u; // 4 类渲染目标负载周期切换
        for (uint32_t w = 0u; w < 2u; ++w)
        {
            const uint32_t warmIdx = (frame + w * 7u + rtPhase * 5u) % kWarmBlockCount;
            const uint32_t warmPc = (inPostInvalidatePhase ? 0x00180000u : 0x00160000u) +
                                    pcOffsetSalt + warmIdx * 0x80u;
            engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                                  warmPc,
                                  MakeBlockHash(imageHash, warmPc, BlockDomain::EeBasicBlock),
                                  360ull);
        }

        // 3. 冷尾块（512 个冷块稀疏轮转，低命中率，验证冷块不误提升）
        const uint32_t coldPc = 0x00200000u + pcOffsetSalt + (frame % kColdBlockCount) * 0x40u;
        engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                              coldPc,
                              MakeBlockHash(imageHash, coldPc, BlockDomain::EeBasicBlock),
                              60ull);

        // 4. 退化注入：热点块回退降级 -> 冷却恢复 -> 再提升（hotSetA[0]）
        uint32_t frameFallbacks = 0u;
        if (frame == kPhaseFallbackInjectFrame)
        {
            const auto &recoverBlk = hotSetA[0];
            const auto &blacklistBlk = hotSetA[1];
            // 触发 maxPromotedFallbacks=2，立即降级
            engine.RecordBlockFallback(recoverBlk.domain, recoverBlk.pc, FallbackReason::GuardReject);
            engine.RecordBlockFallback(recoverBlk.domain, recoverBlk.pc, FallbackReason::GuardReject);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            frameFallbacks += 4u;
            out.totalInjectedFallbacks += 4u;

            const bool rDemoted = (engine.LookupPromoted(recoverBlk.domain, recoverBlk.pc,
                                                         MakeBlockHash(imageHash, recoverBlk.pc, recoverBlk.domain)) == nullptr);
            const bool bDemoted = (engine.LookupPromoted(blacklistBlk.domain, blacklistBlk.pc,
                                                         MakeBlockHash(imageHash, blacklistBlk.pc, blacklistBlk.domain)) == nullptr);
            out.demoteOnFallbackPassed = (rDemoted && bDemoted);
        }
        else if (frame == kPhaseBlacklistCycle2Frame || frame == kPhaseBlacklistCycle3Frame)
        {
            // 对 hotSetA[1] 继续注入第 2、第 3 次降级，触发永久 Blacklisted
            const auto &blacklistBlk = hotSetA[1];
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            frameFallbacks += 2u;
            out.totalInjectedFallbacks += 2u;
        }

        // 5. 构造多渲染目标帧遥测样本
        FrameTelemetrySample sample{};
        sample.frameIndex = frame;
        sample.timestampUs = static_cast<uint64_t>(frame) * 16667ull;
        sample.gsPrims = 1000u + rtPhase * 450u + (frame % 32u) * 12u;
        sample.gsDraws = 48u + rtPhase * 22u + (frame % 8u);
        sample.gsUploadBytes = 32768u * (rtPhase + 1u);
        sample.gsReadbackBytes = (rtPhase == 3u) ? 16384u : 0u; // 模拟局部帧缓冲回读
        sample.eeDispatches = 120u + rtPhase * 16u;
        sample.vu1Kicks = 14u + rtPhase * 4u;
        sample.vu1Stalls = 2u + rtPhase;
        sample.backendChoice = 1u;

        // 正常波动帧时；在退化热切观察窗内人为注入 p95 与回退尖峰
        const bool inDegradeWindow = (frame > kPhaseDegradeSwitchFrame &&
                                      frame <= kPhaseDegradeSwitchFrame + cfg.verifyWindowFrames + kWindowFrames);
        if (inDegradeWindow)
        {
            sample.frameTimeMs = 24.8f; // 明显高于 15.8 * 1.08，触发自动回退
            sample.fallbackCount = frameFallbacks + 12u;
        }
        else
        {
            sample.frameTimeMs = (frame <= 600u) ? 18.6f : (15.4f + static_cast<float>(rtPhase) * 0.35f);
            sample.fallbackCount = frameFallbacks;
        }

        engine.RecordFrameAndTick(sample);
        committedTotal += engine.CommitReadyPromotionsOnMainThread();

        // 6. 自适应热切验证（帧 3000 健康热切；帧 9600 退化热切）
        if (frame == kPhaseHealthySwitchFrame)
        {
            HotSwitchableState next = engine.CurrentHotState();
            next.eeSliceBudget = 1536u;
            (void)engine.TryApplyHotSwitch(AdaptiveActionId::EeSliceBudget, next, frame);
        }
        else if (frame == kPhaseDegradeSwitchFrame)
        {
            HotSwitchableState next = engine.CurrentHotState();
            next.batchMaxPrims = 128u;
            (void)engine.TryApplyHotSwitch(AdaptiveActionId::BatchMaxPrims, next, frame);
        }

        const auto t1 = std::chrono::steady_clock::now();
        frameOverheadsUs.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());

        out.peakPromotedBytes = std::max(out.peakPromotedBytes, engine.TotalPromotedBytes());

        // 窗口边界：同步排空队列并统计收敛性、退化恢复状态
        if ((frame % kWindowFrames) == 0u)
        {
            DrainPromotionsDeterministically(engine, builtCount, committedTotal);
            out.peakPromotedBytes = std::max(out.peakPromotedBytes, engine.TotalPromotedBytes());

            std::set<uint64_t> curHotSet;
            for (const auto &b : activeHotSet)
            {
                if (engine.LookupPromoted(b.domain, b.pc, MakeBlockHash(imageHash, b.pc, b.domain)) != nullptr)
                {
                    curHotSet.insert((static_cast<uint64_t>(b.domain) << 32u) | b.pc);
                }
            }

            size_t symDiff = 0u;
            for (uint64_t k : curHotSet)
                if (prevHotSet.find(k) == prevHotSet.end()) ++symDiff;
            for (uint64_t k : prevHotSet)
                if (curHotSet.find(k) == curHotSet.end()) ++symDiff;
            const size_t denom = std::max<size_t>(1u, std::max(curHotSet.size(), prevHotSet.size()));
            const double changeRate = static_cast<double>(symDiff) / static_cast<double>(denom);

            if (curHotSet.size() >= (kHotBlockCount - 2u) && changeRate < 0.05)
            {
                ++stableWindows;
                if (!inPostInvalidatePhase && out.initialConvergenceFrame == 0u && stableWindows >= 2u)
                {
                    out.initialConvergenceFrame = frame;
                }
                else if (inPostInvalidatePhase && out.reconvergenceFrame == 0u && stableWindows >= 2u)
                {
                    out.reconvergenceFrame = frame;
                }
            }
            else
            {
                stableWindows = 0u;
            }
            prevHotSet = std::move(curHotSet);
        }

        // 阶段性定点检查
        if (frame == kPhaseHealthySwitchFrame + 300u)
        {
            out.healthySwitchKept = (engine.CurrentHotState().eeSliceBudget == 1536u &&
                                     engine.RollbackCount() == 0u);
        }
        if (frame == kPhaseFallbackInjectFrame + 1499u) // 帧 10500：验证 hotSetA[0] 冷却后已重新提升
        {
            const auto &recoverBlk = hotSetA[0];
            out.repromoteAfterCooldownPassed =
                (engine.LookupPromoted(recoverBlk.domain, recoverBlk.pc,
                                       MakeBlockHash(imageHash, recoverBlk.pc, recoverBlk.domain)) != nullptr);
        }
        if (frame == kPhaseDegradeSwitchFrame + 300u) // 帧 9900：验证退化热切已被自动回退
        {
            out.degradeRollbackPassed = (engine.RollbackCount() >= 1u &&
                                         engine.CurrentHotState().batchMaxPrims == gsCfg.batchMaxPrims);
        }
        if (frame == kPhaseBlacklistCycle3Frame + 1499u) // 帧 13500：验证 hotSetA[1] 黑名单持久生效
        {
            const auto &blacklistBlk = hotSetA[1];
            out.blacklistStickyPassed =
                (engine.LookupPromoted(blacklistBlk.domain, blacklistBlk.pc,
                                       MakeBlockHash(imageHash, blacklistBlk.pc, blacklistBlk.domain)) == nullptr);
        }
    }

    // 空闲 200ms 测量后台线程 CPU 占用
    const uint64_t cpuBeforeUs = GetProcessCpuTimeUs();
    const auto wallBefore = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto wallAfter = std::chrono::steady_clock::now();
    const uint64_t cpuAfterUs = GetProcessCpuTimeUs();
    const double wallUs = std::chrono::duration<double, std::micro>(wallAfter - wallBefore).count();
    out.idleCpuPercent = (wallUs > 1.0 && cpuAfterUs >= cpuBeforeUs)
                             ? (static_cast<double>(cpuAfterUs - cpuBeforeUs) * 100.0 / wallUs)
                             : 0.0;

    // 计算单帧开销统计
    double sumUs = 0.0;
    for (double v : frameOverheadsUs) sumUs += v;
    out.avgFrameOverheadUs = sumUs / static_cast<double>(frameOverheadsUs.size());
    std::sort(frameOverheadsUs.begin(), frameOverheadsUs.end());
    out.p95FrameOverheadUs = frameOverheadsUs[static_cast<size_t>(frameOverheadsUs.size() * 95u / 100u)];
    out.maxFrameOverheadUs = frameOverheadsUs.back();

    out.finalPromotedBytes = engine.TotalPromotedBytes();
    out.finalPromotedCount = engine.PromotedCount();
    out.rollbackCount = engine.RollbackCount();
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        if (rec.status == SwitchDecisionStatus::Applied) ++out.switchAppliedCount;
    }
    out.reconvergencePassed = (out.reconvergenceFrame > kPhaseCodeInvalidateFrame &&
                               (out.reconvergenceFrame - kPhaseCodeInvalidateFrame) <= kMaxReconvergenceDeltaFrames);

    // 计算确定性快照哈希（覆盖状态、热表产出、epoch、热切审计与窗口聚合）
    uint64_t h = 14695981039346656037ull ^ imageHash;
    FnvMixU64(h, out.initialConvergenceFrame);
    FnvMixU64(h, out.reconvergenceFrame);
    FnvMixU64(h, out.finalPromotedCount);
    FnvMixU64(h, static_cast<uint64_t>(out.finalPromotedBytes));
    FnvMixU64(h, engine.CurrentCodeEpoch());
    FnvMixU64(h, out.rollbackCount);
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

// 验证多 per-game key（codeImageHash64）隔离及 CRC32 损坏拒绝
bool RunPerGameKeyIsolationCheck(std::string &diagOut)
{
    namespace fs = std::filesystem;
    const fs::path pgoPath = fs::temp_directory_path() / "ps2x_long_trace_gameA_test.pgo";
    std::error_code ec;
    fs::remove(pgoPath, ec);

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = false;
    cfg.hotMinHits = 16u;
    GSDx11Config gsCfg{};

    // 1. Game A 采集并落盘 PGO
    {
        RecompFeedbackEngine gameA;
        gameA.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        for (uint32_t i = 0u; i < 64u; ++i)
        {
            gameA.RecordBlockHit(BlockDomain::EeFunction, 0x00101000u,
                                 MakeBlockHash(kGameAImageHash, 0x00101000u, BlockDomain::EeFunction),
                                 2000ull);
        }
        if (!gameA.SavePgoProfile(pgoPath.string()))
        {
            diagOut = "SavePgoProfile(GameA) failed";
            gameA.Shutdown();
            return false;
        }
        gameA.Shutdown();
    }

    // 2. Game B（不同 imageHash）必须拒绝加载 Game A 的 PGO
    {
        RecompFeedbackEngine gameB;
        gameB.Initialize(cfg, gsCfg, kGameBImageHash, nullptr);
        const bool wrongLoaded = gameB.LoadPgoProfileAndSeed(pgoPath.string());
        gameB.Shutdown();
        if (wrongLoaded)
        {
            diagOut = "GameB erroneously accepted GameA PGO profile";
            fs::remove(pgoPath, ec);
            return false;
        }
    }

    // 3. Game A 新实例必须成功加载同一 imageHash 的 PGO
    {
        RecompFeedbackEngine gameA2;
        gameA2.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        const bool rightLoaded = gameA2.LoadPgoProfileAndSeed(pgoPath.string());
        gameA2.Shutdown();
        if (!rightLoaded)
        {
            diagOut = "GameA failed to reload its own PGO profile";
            fs::remove(pgoPath, ec);
            return false;
        }
    }

    // 4. 篡改 PGO 末字节，CRC32 校验必须拒绝
    {
        std::fstream fio(pgoPath, std::ios::binary | std::ios::in | std::ios::out);
        if (fio.is_open())
        {
            fio.seekg(-1, std::ios::end);
            char last = 0;
            fio.get(last);
            last ^= 0x5A;
            fio.seekp(-1, std::ios::end);
            fio.put(last);
            fio.close();
        }
        RecompFeedbackEngine gameA3;
        gameA3.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        const bool corruptLoaded = gameA3.LoadPgoProfileAndSeed(pgoPath.string());
        gameA3.Shutdown();
        fs::remove(pgoPath, ec);
        if (corruptLoaded)
        {
            diagOut = "GameA accepted CRC-corrupted PGO profile";
            return false;
        }
    }

    diagOut = "OK";
    return true;
}

bool RunStaticPolicyGuards()
{
    // 总闸关闭：不启动后台线程
    {
        RecompFeedbackConfig offCfg{};
        offCfg.enable = false;
        offCfg.enableHotPromotion = true;
        GSDx11Config gsCfg{};
        RecompFeedbackEngine offEngine;
        offEngine.Initialize(offCfg, gsCfg, kGameAImageHash, nullptr);
        const bool ok = !offEngine.IsEnabled() && !offEngine.IsWorkerRunning();
        offEngine.Shutdown();
        if (!ok) return false;
    }
    // compare 模式：禁止热切 asyncPull 与 regionPresentPull
    {
        RecompFeedbackConfig cmpCfg{};
        cmpCfg.enable = true;
        cmpCfg.enableAdaptiveSwitches = true;
        GSDx11Config gsCmp{};
        gsCmp.enableCompare = true;
        RecompFeedbackEngine cmpEngine;
        cmpEngine.Initialize(cmpCfg, gsCmp, kGameAImageHash, nullptr);
        HotSwitchableState proposed = cmpEngine.CurrentHotState();
        proposed.asyncPull = true;
        const bool okAsync = (cmpEngine.TryApplyHotSwitch(AdaptiveActionId::AsyncPull, proposed, 10u) ==
                              SwitchDecisionStatus::RejectedMutexConstraint);
        proposed.asyncPull = false;
        proposed.regionPresentPull = true;
        const bool okRegion = (cmpEngine.TryApplyHotSwitch(AdaptiveActionId::RegionPresentPull, proposed, 11u) ==
                               SwitchDecisionStatus::RejectedMutexConstraint);
        cmpEngine.Shutdown();
        if (!okAsync || !okRegion) return false;
    }
    return true;
}

} // namespace

int main()
{
    const bool policyOk = RunStaticPolicyGuards();
    std::string isolationDiag;
    const bool isolationOk = RunPerGameKeyIsolationCheck(isolationDiag);

    // Game A 双跑确定性复核 + Game B 独立隔离跑
    const LongTraceResult runA1 = RunLongTraceOnce(kGameAImageHash, 0x0000u);
    const LongTraceResult runA2 = RunLongTraceOnce(kGameAImageHash, 0x0000u);
    const LongTraceResult runB1 = RunLongTraceOnce(kGameBImageHash, 0x2000u);

    const bool hashMatchA = (runA1.snapshotHash == runA2.snapshotHash);
    const bool hashDistinctAB = (runA1.snapshotHash != runB1.snapshotHash);
    const bool initConvOk = (runA1.initialConvergenceFrame > 0u &&
                             runA1.initialConvergenceFrame <= kMaxInitialConvergenceFrame);
    const bool reconvOk = runA1.reconvergencePassed;
    const bool avgOk = (runA1.avgFrameOverheadUs < kMaxAvgFrameOverheadUs);
    const bool p95Ok = (runA1.p95FrameOverheadUs < kMaxP95FrameOverheadUs);
    const bool maxOk = (runA1.maxFrameOverheadUs < kMaxPeakFrameOverheadUs);
    const bool idleOk = (runA1.idleCpuPercent < kMaxIdleCpuPercent);
    const bool cacheOk = (runA1.peakPromotedBytes <= RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    const bool countOk = (runA1.finalPromotedCount >= (kHotBlockCount - 2u) &&
                          runA1.finalPromotedCount <= 256u &&
                          runA1.rollbackCount >= 1u &&
                          runA1.switchAppliedCount >= 2u);

    const bool functionalOk = policyOk && isolationOk &&
                              runA1.restartGuardsPassed && runA2.restartGuardsPassed &&
                              runA1.healthySwitchKept && runA1.demoteOnFallbackPassed &&
                              runA1.repromoteAfterCooldownPassed && runA1.blacklistStickyPassed &&
                              runA1.degradeRollbackPassed && runA1.invalidateEvictionPassed;

    const bool allPass = functionalOk && hashMatchA && hashDistinctAB &&
                         initConvOk && reconvOk && avgOk && p95Ok && maxOk &&
                         idleOk && cacheOk && countOk;

    std::printf("=== RecompFeedback Long Trace Profiling Smoke (%u frames) ===\n", kTotalFrames);
    std::printf("init_convergence_frame=%u (limit<=%u) reconv_frame=%u (delta=%u, limit<=%u)\n",
                runA1.initialConvergenceFrame, kMaxInitialConvergenceFrame,
                runA1.reconvergenceFrame,
                (runA1.reconvergenceFrame > kPhaseCodeInvalidateFrame)
                    ? (runA1.reconvergenceFrame - kPhaseCodeInvalidateFrame)
                    : 0u,
                kMaxReconvergenceDeltaFrames);
    std::printf("frame_overhead_us: avg=%.2f (<%.1f) p95=%.2f (<%.1f) max=%.2f (<%.1f)\n",
                runA1.avgFrameOverheadUs, kMaxAvgFrameOverheadUs,
                runA1.p95FrameOverheadUs, kMaxP95FrameOverheadUs,
                runA1.maxFrameOverheadUs, kMaxPeakFrameOverheadUs);
    std::printf("worker_idle_cpu_pct=%.2f%% (<%.1f%%) promoted=%u peak_cache_bytes=%zu final_cache_bytes=%zu (limit=%zu)\n",
                runA1.idleCpuPercent, kMaxIdleCpuPercent,
                runA1.finalPromotedCount, runA1.peakPromotedBytes, runA1.finalPromotedBytes,
                RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    std::printf("switches_applied=%u rollbacks=%u injected_fallbacks=%u\n",
                runA1.switchAppliedCount, runA1.rollbackCount, runA1.totalInjectedFallbacks);
    std::printf("checks: policy=%s isolation=%s(%s) restart_guard=%s healthy_sw=%s demote=%s repromote=%s blacklist=%s rollback=%s invalidate=%s\n",
                policyOk ? "PASS" : "FAIL",
                isolationOk ? "PASS" : "FAIL", isolationDiag.c_str(),
                runA1.restartGuardsPassed ? "PASS" : "FAIL",
                runA1.healthySwitchKept ? "PASS" : "FAIL",
                runA1.demoteOnFallbackPassed ? "PASS" : "FAIL",
                runA1.repromoteAfterCooldownPassed ? "PASS" : "FAIL",
                runA1.blacklistStickyPassed ? "PASS" : "FAIL",
                runA1.degradeRollbackPassed ? "PASS" : "FAIL",
                runA1.invalidateEvictionPassed ? "PASS" : "FAIL");
    std::printf("hash_A1=0x%016llX hash_A2=0x%016llX match=%s hash_B1=0x%016llX distinct_AB=%s\n",
                static_cast<unsigned long long>(runA1.snapshotHash),
                static_cast<unsigned long long>(runA2.snapshotHash),
                hashMatchA ? "YES" : "NO",
                static_cast<unsigned long long>(runB1.snapshotHash),
                hashDistinctAB ? "YES" : "NO");
    std::printf("OVERALL_STATUS=%s\n", allPass ? "PASS" : "FAIL");

    if (!allPass)
    {
        std::fprintf(stderr,
                     "[DIAG] FAIL breakdown: functional=%d hashMatchA=%d hashDistinctAB=%d "
                     "initConv=%d reconv=%d avg=%d p95=%d max=%d idle=%d cache=%d count=%d\n",
                     functionalOk ? 1 : 0, hashMatchA ? 1 : 0, hashDistinctAB ? 1 : 0,
                     initConvOk ? 1 : 0, reconvOk ? 1 : 0, avgOk ? 1 : 0,
                     p95Ok ? 1 : 0, maxOk ? 1 : 0, idleOk ? 1 : 0,
                     cacheOk ? 1 : 0, countOk ? 1 : 0);
    }

    return allPass ? 0 : 1;
}