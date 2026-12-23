生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Implementing trace profiling and real-time feedback evaluation
[Agent 状态] Creating long trace profiling smoke test
[思考] 分析您在 `ps2xRuntime` 中的 C++20 代码实现
模型输出:
### 结论与裁决

1. **反馈引擎当前默认开判定：全部保持默认 `0`（关闭）**，严格维持 round9 保守口径（`PS2X_FEEDBACK_ENABLE=0`、`PS2X_FEEDBACK_PROMOTION=0`、`PS2X_FEEDBACK_ADAPTIVE=0`、`PS2X_FEEDBACK_ALLOW_VISUAL_SCALE=0`）。
2. **源码审计定位到的两处长时运行阻塞缺陷（均在 `ps2xRuntime/src/lib/recomp_feedback.cpp`）**：
   - **阻塞点 1（宿主堆内存只增不减）**：`ownedArtifacts_` 在 `CommitReadyPromotionsOnMainThread()` 中不断 `push_back`，但在 `NotifyCodeInvalidated()`、`evictLruPromotedIfNeeded()` 和 `RecordBlockFallback()` 降级时仅将 `e.promoted` 置空并扣减 `totalPromotedBytes_`，从未把失效/淘汰产物移入 `retiredArtifacts_` 释放。短测 3600 帧无失效时暴露不出，但真机长跑或频繁代码失效后，`ownedArtifacts_` 会突破 4 MiB 总预算承诺。
   - **阻塞点 2（旧 `codeEpoch` 高命中槽位滞留）**：`findOrInsertEntry()` 的驱逐条件为 `(e.state == Cold || e.codeEpoch != epoch) && e.hitCount < 4u`。一旦发生 `NotifyCodeInvalidated()`，旧 epoch 下 `hitCount >= 4` 的条目不会立即释放槽位，必须等到多次 `applyAgingDecay()` 右移衰减至 `< 4` 才可被复用，多轮失效后会抬高 16-probe 开放寻址链冲突率。
3. **round9 实测覆盖盲区**：round9 仅跑了 3600 帧静态热点、`switches_per_3600=0`、`rollbacks=0`，尚未覆盖：≥36000 帧长跑、多渲染目标切换、热点回退降级→冷却→再提升、黑名单防震荡、代码失效后重收敛、自适应热切退化回退，以及真实游戏高频 EE/VU1 调用下的 CPU/L3 开销。

---

### ① 扩展 profiling smoke 完整代码（≥36000 帧长 trace）

#### 阈值依据（Intel Core i3-4170 2C4T 3.70GHz / HD 4400 / 12GB DDR3-1333 UMA，不预设加速比）

| 指标 | 断言上限 | 硬件与架构依据 |
| :--- | :--- | :--- |
| 初始收敛帧数 | `<= 600` 帧（10s @ 60fps） | 60 帧窗口 × 10 窗；round9 300 帧收敛，长 trace 含更广冷尾留 2× 余量 |
| 代码失效后重收敛帧数 | `<= 900` 帧（失效后 15s） | 含 `codeEpoch` 切换、新场景热点重新累积与多批次后台构建提交 |
| 单帧开销 `avg` | `< 25.0 µs` | 占 16.67ms 帧预算 0.15%；round9 实测 3.31µs，长 trace 扩大冷热表访问留余量 |
| 单帧开销 `p95` | `< 200.0 µs` | 沿用 `RecompFeedbackConfig::maxOverheadUs = 200` 硬红线（帧预算 1.2%） |
| 单帧开销 `max` | `< 2000.0 µs` | 覆盖窗口边界排序 + Windows 线程调度抖动，不超过 1/8 帧防单帧卡顿 |
| 后台 worker 空闲 CPU% | `< 1.0%` | i3-4170 仅 2 物理核，主模拟与 DX11/GS 已占满双核，空闲态必须近 0% |
| 产物缓存字节数 | `<= 2 MiB`（`kMaxPromotedArtifactBytes`） | i3-4170 L3 仅 3 MiB 且 UMA 带宽仅 20.8 GB/s，严禁挤占 L3 与共享内存带宽 |
| 双跑确定性 | `hash_run1 == hash_run2` | 窗口边界安全点同步后，热表、epoch、热切审计与窗口聚合必须逐位一致 |

=== FILE: tests/recomp_feedback_long_trace.cpp ===
```cpp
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
```
=== END FILE ===

---

### ② 真实游戏只读 Trace 采集接口

#### 设计原则
- **默认关闭**：`PS2X_FEEDBACK_TRACE_ENABLE=0` 时，热路径仅做一次 `std::atomic<bool>::load(relaxed)` 短路，零堆分配、零文件 I/O、零计时器调用。
- **只读与脱敏**：严禁落盘游戏名、窗口标题、文件路径、用户名、命令行或 VRAM 像素内容；仅记录匿名 `codeImageHash64`、数值化 `pcOrKey`、`BlockDomain`、命中/回退计数、帧时/GS 绘制与上传字节、反馈引擎缓存占用。
- **硬开销上限与自动降级熔断**：
  - 单帧采集开销上限 `maxFrameOverheadUs = 50µs`（连续 8 帧超限自动停采）；
  - 累计采集 CPU 上限 `maxTotalCpuUs = 500,000µs`（500ms）；
  - 内存总上限 `maxMemoryBytes = 4 MiB`（帧环形/线性缓冲 + 固定 4096 槽位块聚合表预分配封顶）；
  - 最大帧数 `maxFrames = 72,000`（20 分钟 @ 60fps）；
  - 任一阈值触发即原子置 `active_ = false` 并记录 `TraceStopReason`，不影响游戏继续运行。

=== FILE: include/runtime/recomp_feedback_trace.h ===
```cpp
// File: ps2xRuntime/include/runtime/recomp_feedback_trace.h
// 说明：真实游戏只读 Trace 采集器（默认关、无敏感信息、硬开销熔断自动停采）。
#pragma once

#include "runtime/recomp_feedback.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps2x::feedback
{

enum class TraceStopReason : uint32_t
{
    ActiveOrNormalShutdown = 0u,
    DisabledByConfig = 1u,
    MaxFramesReached = 2u,
    MemoryBudgetExceeded = 3u,
    FrameOverheadExceeded = 4u,
    TotalCpuBudgetExceeded = 5u,
};

struct FeedbackTraceConfig
{
    bool enable = false;                         // env: PS2X_FEEDBACK_TRACE_ENABLE (默认 0)
    uint32_t sampleFrameStride = 1u;             // env: PS2X_FEEDBACK_TRACE_STRIDE (默认 1，每帧采)
    uint32_t maxFrames = 72000u;                 // env: PS2X_FEEDBACK_TRACE_MAX_FRAMES (默认 20min@60fps)
    uint32_t maxFrameOverheadUs = 50u;           // env: PS2X_FEEDBACK_TRACE_MAX_FRAME_US (单帧上限 50us)
    uint32_t maxConsecutiveOverruns = 8u;        // 连续超限帧数触发熔断
    uint64_t maxTotalCpuUs = 500000ull;          // env: PS2X_FEEDBACK_TRACE_MAX_CPU_US (累计上限 500ms)
    size_t maxMemoryBytes = 4u * 1024u * 1024u;  // env: PS2X_FEEDBACK_TRACE_MAX_MEM_BYTES (默认 4 MiB)
    std::string outputBinPath;                   // env: PS2X_FEEDBACK_TRACE_OUT (二进制 .ps2trace)
    std::string outputTsvSummaryPath;            // env: PS2X_FEEDBACK_TRACE_TSV_OUT (可选退出汇总 TSV)
};

// 从环境变量加载只读采集配置（默认全部关闭）
const FeedbackTraceConfig &LoadFeedbackTraceConfigFromEnv();

// 定长帧级只读记录（48 字节，无敏感字符串）
struct TraceFrameRecord
{
    uint64_t frameIndex = 0ull;
    float frameTimeMs = 0.0f;
    uint32_t gsPrims = 0u;
    uint32_t gsDraws = 0u;
    uint32_t gsUploadBytes = 0u;
    uint32_t gsReadbackBytes = 0u;
    uint32_t eeDispatches = 0u;
    uint32_t vu1Kicks = 0u;
    uint32_t vu1Stalls = 0u;
    uint32_t fallbackCount = 0u;
    uint32_t promotedCount = 0u;
    uint32_t promotedBytes = 0u;
};
static_assert(sizeof(TraceFrameRecord) == 48, "TraceFrameRecord must be 48 bytes");

// 定长块级聚合只读记录（40 字节，固定开放寻址表，零热路径分配）
struct TraceBlockRecord
{
    uint32_t pcOrKey = 0u;
    uint8_t domain = 0u;
    uint8_t occupied = 0u;
    uint16_t reserved = 0u;
    uint64_t hitCount = 0ull;
    uint64_t totalCycles = 0ull;
    uint32_t fallbackCount = 0u;
    uint32_t lastHitFrame = 0u;
    uint32_t promotedHits = 0u;
    uint32_t pad = 0u;
};
static_assert(sizeof(TraceBlockRecord) == 40, "TraceBlockRecord must be 40 bytes");

class ReadOnlyTraceCollector
{
public:
    static constexpr size_t kBlockTableCapacity = 4096u; // 2 的幂，占 160 KiB

    ReadOnlyTraceCollector() = default;
    ~ReadOnlyTraceCollector();

    ReadOnlyTraceCollector(const ReadOnlyTraceCollector &) = delete;
    ReadOnlyTraceCollector &operator=(const ReadOnlyTraceCollector &) = delete;

    // 初始化只读采集（绑定匿名 codeImageHash64，不存游戏名/路径等敏感信息）
    void Initialize(const FeedbackTraceConfig &cfg, uint64_t codeImageHash64);

    // 关闭并落盘（仅在退出阶段写盘，严禁热路径 I/O）
    void ShutdownAndFlush();

    // 热路径快速判定：关闭或熔断后单条 relaxed 读直接返回
    inline bool IsActive() const noexcept { return active_.load(std::memory_order_relaxed); }

    // 钩子 1：Present 帧边界只读记录（挂接在 Present 返回后、与 RecordFrameAndTick 同位点）
    void OnFramePresent(const FrameTelemetrySample &sample,
                        const RecompFeedbackEngine *engineReadOnly) noexcept;

    // 钩子 2/3：EE 函数/基本块与 VU1 微程序块只读记录
    void OnBlockHit(BlockDomain domain,
                    uint32_t pcOrKey,
                    uint64_t cycles,
                    bool hitPromoted) noexcept;
    void OnBlockFallback(BlockDomain domain, uint32_t pcOrKey) noexcept;

    // 只读观测状态
    TraceStopReason StopReason() const noexcept { return stopReason_.load(std::memory_order_acquire); }
    size_t RecordedFrameCount() const noexcept { return frames_.size(); }
    uint64_t TotalOverheadUs() const noexcept { return totalOverheadUs_; }
    size_t EstimatedMemoryBytes() const noexcept;

private:
    size_t hashSlot(BlockDomain domain, uint32_t pcOrKey) const noexcept;
    TraceBlockRecord *findOrInsertBlock(BlockDomain domain, uint32_t pcOrKey) noexcept;
    void tripCircuitBreaker(TraceStopReason reason) noexcept;
    bool writeBinaryTrace(const std::string &path) const;
    bool writeTsvSummary(const std::string &path) const;

    std::atomic<bool> active_{false};
    std::atomic<TraceStopReason> stopReason_{TraceStopReason::DisabledByConfig};

    FeedbackTraceConfig cfg_{};
    uint64_t codeImageHash64_ = 0ull;
    uint32_t currentFrame_ = 0u;
    uint32_t consecutiveOverruns_ = 0u;
    uint64_t totalOverheadUs_ = 0ull;
    size_t maxFrameCapacity_ = 0u;

    std::vector<TraceFrameRecord> frames_;
    std::array<TraceBlockRecord, kBlockTableCapacity> blockTable_{};
};

} // namespace ps2x::feedback
```
=== END FILE ===

=== FILE: src/lib/recomp_feedback_trace.cpp ===
```cpp
// File: ps2xRuntime/src/lib/recomp_feedback_trace.cpp
// 说明：真实游戏只读 Trace 采集实现（默认关、CRC32 二进制导出、硬开销熔断）。
#include "runtime/recomp_feedback_trace.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace
{
std::string GetEnvStr(const char *name)
{
    if (name == nullptr) return {};
#ifdef _MSC_VER
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

bool ParseBool(const char *name, bool defVal)
{
    const std::string s = GetEnvStr(name);
    if (s.empty()) return defVal;
    return (s == "1" || s == "true" || s == "TRUE" || s == "on" || s == "ON");
}

uint64_t ParseU64(const char *name, uint64_t defVal, uint64_t minVal, uint64_t maxVal)
{
    const std::string s = GetEnvStr(name);
    if (s.empty()) return defVal;
    char *end = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (end == s.c_str()) return defVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint64_t>(v);
}

struct TraceFileHeader
{
    char magic[8];
    uint32_t version;
    uint32_t stopReason;
    uint64_t codeImageHash64;
    uint64_t totalOverheadUs;
    uint32_t frameCount;
    uint32_t blockCount;
    uint32_t payloadCrc32;
    uint32_t reserved;
};
static constexpr char kTraceMagic[8] = {'P', 'S', '2', 'T', 'R', 'C', '0', '1'};
static constexpr uint32_t kTraceVersion = 1u;
} // namespace

namespace ps2x::feedback
{

const FeedbackTraceConfig &LoadFeedbackTraceConfigFromEnv()
{
    static const FeedbackTraceConfig kCfg = []() {
        FeedbackTraceConfig c{};
        c.enable = ParseBool("PS2X_FEEDBACK_TRACE_ENABLE", false);
        c.sampleFrameStride = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_STRIDE", 1ull, 1ull, 60ull));
        c.maxFrames = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_MAX_FRAMES", 72000ull, 600ull, 360000ull));
        c.maxFrameOverheadUs = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_MAX_FRAME_US", 50ull, 10ull, 500ull));
        c.maxTotalCpuUs = ParseU64("PS2X_FEEDBACK_TRACE_MAX_CPU_US", 500000ull, 10000ull, 5000000ull);
        c.maxMemoryBytes = static_cast<size_t>(
            ParseU64("PS2X_FEEDBACK_TRACE_MAX_MEM_BYTES", 4ull * 1024ull * 1024ull, 512ull * 1024ull, 16ull * 1024ull * 1024ull));
        c.outputBinPath = GetEnvStr("PS2X_FEEDBACK_TRACE_OUT");
        c.outputTsvSummaryPath = GetEnvStr("PS2X_FEEDBACK_TRACE_TSV_OUT");
        return c;
    }();
    return kCfg;
}

ReadOnlyTraceCollector::~ReadOnlyTraceCollector()
{
    ShutdownAndFlush();
}

void ReadOnlyTraceCollector::Initialize(const FeedbackTraceConfig &cfg, uint64_t codeImageHash64)
{
    active_.store(false, std::memory_order_release);
    cfg_ = cfg;
    codeImageHash64_ = codeImageHash64;
    currentFrame_ = 0u;
    consecutiveOverruns_ = 0u;
    totalOverheadUs_ = 0ull;
    frames_.clear();
    blockTable_.fill(TraceBlockRecord{});

    if (!cfg_.enable)
    {
        stopReason_.store(TraceStopReason::DisabledByConfig, std::memory_order_release);
        return;
    }

    // 根据内存硬上限反算帧缓冲区最大容量，初始化时一次性 reserve，杜绝热路径堆扩容抖动
    const size_t blockTableBytes = sizeof(blockTable_);
    if (cfg_.maxMemoryBytes <= blockTableBytes + sizeof(TraceFrameRecord))
    {
        stopReason_.store(TraceStopReason::MemoryBudgetExceeded, std::memory_order_release);
        return;
    }
    const size_t availForFrames = cfg_.maxMemoryBytes - blockTableBytes;
    maxFrameCapacity_ = std::min<size_t>(cfg_.maxFrames, availForFrames / sizeof(TraceFrameRecord));
    frames_.reserve(maxFrameCapacity_);

    stopReason_.store(TraceStopReason::ActiveOrNormalShutdown, std::memory_order_release);
    active_.store(true, std::memory_order_release);
}

void ReadOnlyTraceCollector::ShutdownAndFlush()
{
    const bool hadData = !frames_.empty();
    active_.store(false, std::memory_order_release);
    if (!cfg_.enable || !hadData) return;

    if (!cfg_.outputBinPath.empty())
    {
        (void)writeBinaryTrace(cfg_.outputBinPath);
    }
    if (!cfg_.outputTsvSummaryPath.empty())
    {
        (void)writeTsvSummary(cfg_.outputTsvSummaryPath);
    }
    frames_.clear();
    frames_.shrink_to_fit();
}

size_t ReadOnlyTraceCollector::EstimatedMemoryBytes() const noexcept
{
    return sizeof(blockTable_) + frames_.capacity() * sizeof(TraceFrameRecord);
}

void ReadOnlyTraceCollector::tripCircuitBreaker(TraceStopReason reason) noexcept
{
    stopReason_.store(reason, std::memory_order_release);
    active_.store(false, std::memory_order_release);
}

size_t ReadOnlyTraceCollector::hashSlot(BlockDomain domain, uint32_t pcOrKey) const noexcept
{
    uint64_t h = (static_cast<uint64_t>(domain) << 48) ^ static_cast<uint64_t>(pcOrKey);
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<size_t>(h) & (kBlockTableCapacity - 1u);
}

TraceBlockRecord *ReadOnlyTraceCollector::findOrInsertBlock(BlockDomain domain, uint32_t pcOrKey) noexcept
{
    const size_t start = hashSlot(domain, pcOrKey);
    const uint8_t domU8 = static_cast<uint8_t>(domain);
    for (size_t probe = 0; probe < 8u; ++probe) // 上限 8 次探测，严格限制单次命中耗时
    {
        TraceBlockRecord &e = blockTable_[(start + probe) & (kBlockTableCapacity - 1u)];
        if (!e.occupied)
        {
            e.pcOrKey = pcOrKey;
            e.domain = domU8;
            e.occupied = 1u;
            return &e;
        }
        if (e.domain == domU8 && e.pcOrKey == pcOrKey)
        {
            return &e;
        }
    }
    // 满链静默丢弃冷尾块，绝不分配堆内存或阻塞游戏线程
    return nullptr;
}

void ReadOnlyTraceCollector::OnBlockHit(BlockDomain domain,
                                        uint32_t pcOrKey,
                                        uint64_t cycles,
                                        bool hitPromoted) noexcept
{
    if (!IsActive()) return;
    if (TraceBlockRecord *e = findOrInsertBlock(domain, pcOrKey))
    {
        ++e->hitCount;
        e->totalCycles += cycles;
        e->lastHitFrame = currentFrame_;
        if (hitPromoted) ++e->promotedHits;
    }
}

void ReadOnlyTraceCollector::OnBlockFallback(BlockDomain domain, uint32_t pcOrKey) noexcept
{
    if (!IsActive()) return;
    if (TraceBlockRecord *e = findOrInsertBlock(domain, pcOrKey))
    {
        ++e->fallbackCount;
    }
}

void ReadOnlyTraceCollector::OnFramePresent(const FrameTelemetrySample &sample,
                                            const RecompFeedbackEngine *engineReadOnly) noexcept
{
    if (!IsActive()) return;

    const auto t0 = std::chrono::steady_clock::now();
    currentFrame_ = static_cast<uint32_t>(sample.frameIndex);

    if (frames_.size() >= maxFrameCapacity_)
    {
        tripCircuitBreaker(TraceStopReason::MaxFramesReached);
        return;
    }

    if ((sample.frameIndex % cfg_.sampleFrameStride) == 0ull)
    {
        TraceFrameRecord rec{};
        rec.frameIndex = sample.frameIndex;
        rec.frameTimeMs = sample.frameTimeMs;
        rec.gsPrims = sample.gsPrims;
        rec.gsDraws = sample.gsDraws;
        rec.gsUploadBytes = sample.gsUploadBytes;
        rec.gsReadbackBytes = sample.gsReadbackBytes;
        rec.eeDispatches = sample.eeDispatches;
        rec.vu1Kicks = sample.vu1Kicks;
        rec.vu1Stalls = sample.vu1Stalls;
        rec.fallbackCount = sample.fallbackCount;
        if (engineReadOnly != nullptr)
        {
            rec.promotedCount = engineReadOnly->PromotedCount();
            rec.promotedBytes = static_cast<uint32_t>(engineReadOnly->TotalPromotedBytes());
        }
        frames_.push_back(rec);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const uint64_t elapsedUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
    totalOverheadUs_ += elapsedUs;

    // 硬开销熔断：累计 CPU 超限或连续单帧超限立即降级停采
    if (totalOverheadUs_ > cfg_.maxTotalCpuUs)
    {
        tripCircuitBreaker(TraceStopReason::TotalCpuBudgetExceeded);
        return;
    }
    if (elapsedUs > cfg_.maxFrameOverheadUs)
    {
        if (++consecutiveOverruns_ >= cfg_.maxConsecutiveOverruns)
        {
            tripCircuitBreaker(TraceStopReason::FrameOverheadExceeded);
        }
    }
    else
    {
        consecutiveOverruns_ = 0u;
    }
}

bool ReadOnlyTraceCollector::writeBinaryTrace(const std::string &path) const
{
    std::vector<TraceBlockRecord> activeBlocks;
    activeBlocks.reserve(512u);
    for (const auto &b : blockTable_)
    {
        if (b.occupied && b.hitCount > 0ull)
        {
            activeBlocks.push_back(b);
        }
    }

    TraceFileHeader hdr{};
    std::memcpy(hdr.magic, kTraceMagic, sizeof(kTraceMagic));
    hdr.version = kTraceVersion;
    hdr.stopReason = static_cast<uint32_t>(stopReason_.load(std::memory_order_acquire));
    hdr.codeImageHash64 = codeImageHash64_;
    hdr.totalOverheadUs = totalOverheadUs_;
    hdr.frameCount = static_cast<uint32_t>(frames_.size());
    hdr.blockCount = static_cast<uint32_t>(activeBlocks.size());
    hdr.payloadCrc32 = 0u;

    const size_t framesBytes = frames_.size() * sizeof(TraceFrameRecord);
    const size_t blocksBytes = activeBlocks.size() * sizeof(TraceBlockRecord);
    std::vector<uint8_t> crcBuf(sizeof(hdr) + framesBytes + blocksBytes);
    std::memcpy(crcBuf.data(), &hdr, sizeof(hdr));
    if (framesBytes > 0u)
    {
        std::memcpy(crcBuf.data() + sizeof(hdr), frames_.data(), framesBytes);
    }
    if (blocksBytes > 0u)
    {
        std::memcpy(crcBuf.data() + sizeof(hdr) + framesBytes, activeBlocks.data(), blocksBytes);
    }
    hdr.payloadCrc32 = RecompFeedbackEngine::ComputeCrc32(crcBuf.data(), crcBuf.size());

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (framesBytes > 0u)
    {
        ofs.write(reinterpret_cast<const char *>(frames_.data()), static_cast<std::streamsize>(framesBytes));
    }
    if (blocksBytes > 0u)
    {
        ofs.write(reinterpret_cast<const char *>(activeBlocks.data()), static_cast<std::streamsize>(blocksBytes));
    }
    return ofs.good();
}

bool ReadOnlyTraceCollector::writeTsvSummary(const std::string &path) const
{
    std::vector<const TraceBlockRecord *> topBlocks;
    topBlocks.reserve(256u);
    for (const auto &b : blockTable_)
    {
        if (b.occupied && b.hitCount > 0ull) topBlocks.push_back(&b);
    }
    std::sort(topBlocks.begin(), topBlocks.end(), [](const TraceBlockRecord *a, const TraceBlockRecord *b) {
        return a->totalCycles > b->totalCycles;
    });

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "# ps2x_readonly_trace_summary image_hash=0x" << std::hex << codeImageHash64_
        << std::dec << " frames=" << frames_.size()
        << " stop_reason=" << static_cast<uint32_t>(stopReason_.load(std::memory_order_acquire))
        << " collector_cpu_us=" << totalOverheadUs_ << "\n";
    ofs << "domain\tpc_hex\thits\tpromoted_hits\tfallbacks\ttotal_cycles\tlast_frame\n";
    const size_t limit = std::min<size_t>(topBlocks.size(), 128u);
    for (size_t i = 0; i < limit; ++i)
    {
        const TraceBlockRecord *b = topBlocks[i];
        char line[160]{};
        std::snprintf(line, sizeof(line), "%u\t0x%08X\t%llu\t%u\t%u\t%llu\t%u\n",
                      static_cast<unsigned>(b->domain),
                      b->pcOrKey,
                      static_cast<unsigned long long>(b->hitCount),
                      b->promotedHits,
                      b->fallbackCount,
                      static_cast<unsigned long long>(b->totalCycles),
                      b->lastHitFrame);
        ofs << line;
    }
    return ofs.good();
}

} // namespace ps2x::feedback
```
=== END FILE ===

#### 既有钩子接入点（不修改 `GSBackend` 16 个纯虚接口签名）
1. **Present 帧边界钩子**（运行时主循环调用 `gsBackend->Present(request)` 返回后、构造 `FrameTelemetrySample` 的位置）：
   - 保持 `Present(const GSPresentationRequest &request)` 签名不变，在调用方紧跟 `feedbackEngine.RecordFrameAndTick(sample);` 之后插入一行：`traceCollector.OnFramePresent(sample, &feedbackEngine);`（默认关闭时单条分支跳过）。
2. **EE 分派钩子**（EE 函数/基本块分派入口及回退分支）：
   - 在现有 `feedbackEngine.RecordBlockHit(...)` 同位点追加 `traceCollector.OnBlockHit(BlockDomain::EeFunction, pc, cycles, promotedPtr != nullptr);`；
   - 在守卫失败/异常回退分支追加 `traceCollector.OnBlockFallback(BlockDomain::EeFunction, pc);`。
3. **VU1 微程序钩子**（VU1 `XGKICK`/微块执行结束与冲突回退位点）：
   - 同位点追加 `traceCollector.OnBlockHit(BlockDomain::Vu1MicroBlock, vuPc, cycles, promotedPtr != nullptr);` 与 `OnBlockFallback`。

#### 真机复核步骤与对照基线（i3-4170 / HD4400 / 12GB UMA）
1. **基线 A（全关）**：`PS2X_FEEDBACK_ENABLE=0 PS2X_FEEDBACK_TRACE_ENABLE=0`，录制 10 分钟（≥36000 帧，涵盖菜单、大场景移动、战斗特效与场景切换）的平均帧时、p95、p99 与峰值工作集内存。
2. **只读采集组 B**：`PS2X_FEEDBACK_ENABLE=0 PS2X_FEEDBACK_TRACE_ENABLE=1 PS2X_FEEDBACK_TRACE_OUT=run_b.ps2trace PS2X_FEEDBACK_TRACE_TSV_OUT=run_b.tsv`。核查 `stop_reason==0`（未触发开销熔断）、`collector_cpu_us / frames < 25µs`、与基线 A 的帧时差异 `< 1%`。
3. **反馈纯遥测组 C**：`PS2X_FEEDBACK_ENABLE=1 PS2X_FEEDBACK_PROMOTION=0 PS2X_FEEDBACK_ADAPTIVE=0 PS2X_FEEDBACK_TRACE_ENABLE=1`。对比组 C 与基线 A 的真实 `RecordBlockHit` 开销（重点观察高频 EE 基本块在 3 MiB L3 上的缓存影响）。
4. **反馈提升验证组 D（修复 `ownedArtifacts_` 回收后才可测）**：`PS2X_FEEDBACK_ENABLE=1 PS2X_FEEDBACK_PROMOTION=1 PS2X_FEEDBACK_ADAPTIVE=0`，叠加 `compare` 像素校验短跑与 10 分钟长跑，确认零画面回归、缓存字节稳定且无内存爬坡。

---

### ③ 默认开条件判定与保守开关建议

#### 逐项分级判定

| 分级 | 对应开关 / env | 当前默认 | 判定结论与依据 |
| :--- | :--- | :--- | :--- |
| **L0 只读 Trace 采集** | `PS2X_FEEDBACK_TRACE_ENABLE` | `0` | **永久默认 `0`**（诊断工具仅按需开启，不随常规运行默认采集落盘）。 |
| **L1 纯遥测 / 记录** | `PS2X_FEEDBACK_ENABLE`（其余子开关为 `0`） | `0` | **暂不默认开**。合成 smoke 每帧仅 97 次 `RecordBlockHit`，而真实 PS2 游戏单帧 EE/VU1 调用量高 1–2 个数量级；未在 i3-4170 实机验证 L1/L3 开销 `< 1%` 前保持 `0`。 |
| **L2 Promoted 热点提升** | `PS2X_FEEDBACK_PROMOTION` | `0` | **明确保持 `0`**。存在两处代码级阻塞：① `ownedArtifacts_` 在失效/LRU淘汰/降级时未回收导致长跑内存持续增长；② 旧 `codeEpoch` 高命中槽位未即时回收。且真机 `PromotionBuilderFn` 语义等价性与回退率未验证。 |
| **L3 自适应热切与回退熔断** | `PS2X_FEEDBACK_ADAPTIVE` | `0` | **明确保持 `0`**。round9 零覆盖（`switches=0, rollbacks=0`）；真机过场/读盘导致的帧时突变易误触发 `p95DegradeRatio=1.08` 假退化回退并过早冻结到基线。 |
| **L4 非像素不变缩放** | `PS2X_FEEDBACK_ALLOW_VISUAL_SCALE` | `0` | **永久默认 `0`**。破坏像素不变边界，仅限用户显式 opt-in，且与 `enableCompare` 永久互斥。 |

#### 尚缺的真机复核项
1. **修复并回归验证两处长跑缺陷**：在 `recomp_feedback.cpp` 中为 `NotifyCodeInvalidated()`、`evictLruPromotedIfNeeded()`、`RecordBlockFallback()` 补齐 `ownedArtifacts_` → `retiredArtifacts_` 回收，以及 `findOrInsertEntry()` 对 `e.codeEpoch != epoch` 无条件允许驱逐。
2. **至少 2 款不同类型真机游戏的 ≥36000 帧实测 trace**（高 EE 分派型 + 高 VU1/多 RT 渲染型），在 i3-4170 + HD4400 实机完成基线 A / 组 B / 组 C 帧时与工作集对照。
3. **真机 `compare` 回归验证**：开启 `PROMOTION=1` 后，验证快路径与基线像素零差异、代码自修改/overlay 场景下 `NotifyCodeInvalidated()` 零崩溃。
4. **场景切换误回退压测**：在真实游戏过场动画→实机画面切换期间观测 `ADAPTIVE=1` 的误触发率。

#### 复核通过前的禁止动作
- **禁止**将 `LoadRecompFeedbackConfigFromEnv()` 中任意默认 `false` 改为 `true`。
- **禁止**移除任何 `PS2X_FEEDBACK_*` env kill-switch 或绕过 `enableCompare` 互斥约束。
- **禁止**在未修复 `ownedArtifacts_` 回收前，于真机长跑或默认配置中开启 `PS2X_FEEDBACK_PROMOTION=1`。
- **禁止**用离线合成 smoke 的通过结果或假设加速比替代真机 36000 帧实测作为默认开依据。
WebChannel 会话已建立并关闭 (SID=eZgV9n...wLGw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_94f2f16e551ad151 requestId=r_ba51282402e47eb5 responseId=rc_5e4e4846c5408c84
生成遥测: 出 15.6K tok · 解码 114.2 t/s (峰值 618) · 端到端 70.4 t/s · 首字 81.4s · 总 222.0s
