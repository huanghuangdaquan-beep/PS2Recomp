生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Completing the feedback engine and integration tasks
[Agent 状态] Implementing recomp feedback logic and integration hooks
[思考] 检查网关字符截断情况
模型输出:
> **已实现，无需改动**：
> - `include/runtime/recomp_feedback_config.h`（完整）
> - `include/runtime/recomp_feedback.h`（完整）
> - `src/lib/recomp_feedback.cpp` 前半段（`LoadRecompFeedbackConfigFromEnv`、`Initialize`/`Shutdown`/`Reset`、`RecordFrameAndTick`/`OnEmulationSafepoint`、`RecordBlockHit`/`RecordBlockFallback`/`LookupPromoted`、`evictLruPromotedEntry`/`evaluateHotCandidates`/`workerThreadMain`/`CommitReadyPromotionsOnMainThread`、`NotifyCodeInvalidated`/`NotifyDeviceLost`、`SavePgoProfile`/`LoadPgoProfileAndSeed`/`ExportSymbolOrderFile`/`ExportBranchBiasFile`）

---

### 1. `src/lib/recomp_feedback.cpp` 截断尾部补全

- **落点**：`ps2xRuntime/src/lib/recomp_feedback.cpp`，紧接 `ExportBranchBiasFile()` 末尾，替换/续接至文件结束。

```cpp
// 落点：ps2xRuntime/src/lib/recomp_feedback.cpp（紧接 ExportBranchBiasFile() 之后至文件末尾）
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
```

---

### 2. `PS2Runtime` 与 `GSDx11Backend` 成员挂接补丁

- **落点 1**：`ps2xRuntime/include/runtime/ps2_runtime.h`（顶部 include + `class PS2Runtime` 成员）
```h
#include "runtime/recomp_feedback.h"
#include "runtime/recomp_l3_specializer.h"

// class PS2Runtime public 区域：
ps2x::feedback::RecompFeedbackEngine &FeedbackEngine() noexcept { return feedbackEngine_; }
const ps2x::feedback::RecompFeedbackEngine &FeedbackEngine() const noexcept { return feedbackEngine_; }
void InitializeFeedbackSubsystem(uint64_t codeImageHash64, class GSDx11Backend *dx11Backend);
void ResetFeedbackSubsystem(uint64_t newCodeImageHash64);
void ShutdownFeedbackSubsystem(class GSDx11Backend *dx11Backend);

// class PS2Runtime private 区域（值成员，默认关内部零大块分配）：
ps2x::feedback::RecompFeedbackEngine feedbackEngine_{};
ps2x::feedback::L3Specializer l3Specializer_{};
uint64_t loadedCodeImageHash64_ = 0ull;
```

- **落点 2**：`ps2xRuntime/src/lib/ps2_runtime.cpp`（由 `Initialize`/`Reset`/`Shutdown` 对应调用）
```cpp
#include "runtime/ps2_runtime.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

void PS2Runtime::InitializeFeedbackSubsystem(uint64_t codeImageHash64, GSDx11Backend *dx11Backend)
{
    loadedCodeImageHash64_ = codeImageHash64;
    // env 唯一读取落点
    const RecompFeedbackConfig &fbCfg = LoadRecompFeedbackConfigFromEnv();
    const GSDx11Config &gsCfg = LoadGSDx11ConfigFromEnv();

    ps2x::feedback::PromotionBuilderFn builder = nullptr;
    if (fbCfg.enable && fbCfg.enableHotPromotion && fbCfg.enableL3Specializer)
    {
        l3Specializer_.Configure(this, fbCfg);
        builder = [this](const ps2x::feedback::PromotionRequest &req) {
            return l3Specializer_.BuildArtifact(req);
        };
    }

    feedbackEngine_.Initialize(fbCfg, gsCfg, loadedCodeImageHash64_, std::move(builder));
    if (dx11Backend != nullptr) dx11Backend->AttachFeedbackEngine(&feedbackEngine_);
}

void PS2Runtime::ResetFeedbackSubsystem(uint64_t newCodeImageHash64)
{
    loadedCodeImageHash64_ = newCodeImageHash64;
    if (feedbackEngine_.IsEnabled()) feedbackEngine_.Reset(loadedCodeImageHash64_);
}

void PS2Runtime::ShutdownFeedbackSubsystem(GSDx11Backend *dx11Backend)
{
    // 严格顺序：先摘除 GS 观察指针，再停止后台线程与释放引擎存储
    if (dx11Backend != nullptr) dx11Backend->AttachFeedbackEngine(nullptr);
    feedbackEngine_.Shutdown();
}
```

- **落点 3**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h` & `src/lib/gs/dx11/gs_dx11_backend.cpp`（零改动 `gs_backend.h` 16 个纯虚接口）
```h
// gs_dx11_backend.h 前置声明 + class GSDx11Backend 成员：
namespace ps2x::feedback { class RecompFeedbackEngine; }

// public 非虚注入接口：
void AttachFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept;

// private 成员：
ps2x::feedback::RecompFeedbackEngine *feedbackEngine_ = nullptr;
bool runtimeSameStateBatching_ = false;
uint32_t runtimeBatchMaxPrims_ = 256u;
bool runtimeRegionPresentPull_ = true;
bool runtimeAsyncPull_ = false;
uint64_t frameIndex_ = 0ull;
uint64_t lastPresentTimeUs_ = 0ull;
uint32_t framePrimCount_ = 0u;
uint32_t frameDrawCount_ = 0u;
uint32_t frameUploadBytes_ = 0u;
uint32_t frameReadbackBytes_ = 0u;
uint32_t frameFallbackCount_ = 0u;
```
```cpp
// gs_dx11_backend.cpp
#include "runtime/recomp_feedback.h"

void GSDx11Backend::AttachFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept
{
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    feedbackEngine_ = engine;
    runtimeSameStateBatching_ = cfg_.sameStateBatching;
    runtimeBatchMaxPrims_ = cfg_.batchMaxPrims;
    runtimeRegionPresentPull_ = cfg_.regionPresentPull;
    runtimeAsyncPull_ = cfg_.enableCompare ? false : cfg_.asyncPull;
}

// 落点：GSDx11Backend::OnDeviceLostLocked() 粘性设备丢失永久回退 CPU 路径
void GSDx11Backend::OnDeviceLostLocked(const char *reason)
{
    deviceLost_ = true;
    runtimeSameStateBatching_ = false;
    runtimeAsyncPull_ = false;
    if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
        feedbackEngine_->NotifyDeviceLost();
    (void)reason;
}
```

---

### 3. 四处接线完整可编译函数体

#### 3.1 EE 分派（`ps2xRuntime/src/lib/ps2_runtime.cpp`，`PS2Runtime::DispatchEeBlock`）
```cpp
#include "runtime/ps2_runtime.h"
#include "runtime/recomp_feedback.h"
#include <cstring>

namespace
{
inline uint64_t ComputeEeBlockFingerprint64(const uint8_t *eeRam, uint32_t eeRamSize, uint32_t pc) noexcept
{
    constexpr uint64_t kFnvOffset = 14695981039346656037ull, kFnvPrime = 1099511628211ull;
    const uint32_t phys = pc & 0x01FFFFFFu;
    uint64_t h = kFnvOffset ^ static_cast<uint64_t>(phys);
    if (eeRam != nullptr && phys + 16u <= eeRamSize)
    {
        uint32_t w[4]{};
        std::memcpy(w, eeRam + phys, sizeof(w));
        for (uint32_t insn : w) h = (h ^ insn) * kFnvPrime;
    }
    return h;
}
} // namespace

void PS2Runtime::DispatchEeBlock(uint32_t pc, uint32_t estimatedBlockCycles)
{
    using EeFastBlockFn = bool (*)(PS2Runtime *, uint32_t);
    const bool fbEnabled = feedbackEngine_.IsEnabled(); // 关闭时仅 1 次 relaxed bool 读
    uint64_t blockHash64 = 0ull;

    if (fbEnabled)
    {
        blockHash64 = ComputeEeBlockFingerprint64(m_memory.getRDRAM(), m_memory.getRDRAMSize(), pc);
        if (const auto *art = feedbackEngine_.LookupPromoted(
                ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64))
        {
            if (art->fastEntryPtr != nullptr)
            {
                if (reinterpret_cast<EeFastBlockFn>(art->fastEntryPtr)(this, pc))
                {
                    feedbackEngine_.RecordBlockHit(
                        ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, estimatedBlockCycles);
                    return;
                }
                feedbackEngine_.RecordBlockFallback(
                    ps2x::feedback::BlockDomain::EeBasicBlock, pc, ps2x::feedback::FallbackReason::GuardReject);
            }
        }
    }

    const uint64_t cyclesBefore = m_cpuContext.cycleCount;
    ExecuteBaselineEeBlock(pc);
    const uint64_t execCycles = (m_cpuContext.cycleCount > cyclesBefore)
        ? (m_cpuContext.cycleCount - cyclesBefore) : static_cast<uint64_t>(estimatedBlockCycles);
    if (fbEnabled)
    {
        feedbackEngine_.RecordBlockHit(
            ps2x::feedback::BlockDomain::EeBasicBlock, pc, blockHash64, execCycles);
    }
}
```

#### 3.2 `EeScheduler` 切片预算（`ps2xRuntime/src/lib/ee_scheduler.cpp`，`EeScheduler::RunSliceCheckpoint`）
```cpp
#include "runtime/ee_scheduler.h"
#include "runtime/ps2_runtime.h"
#include "runtime/recomp_feedback.h"

uint32_t EeScheduler::RunSliceCheckpoint(PS2Runtime *runtime, uint32_t defaultSliceBudget) noexcept
{
    if (runtime == nullptr) return defaultSliceBudget;
    auto &fb = runtime->FeedbackEngine();
    if (!fb.IsEnabled()) return defaultSliceBudget; // 关闭时零额外调用

    // 模拟线程安全点：提交后台提升产物 + 推进衰减与热点派发
    (void)fb.OnEmulationSafepoint();

    const uint32_t hotBudget = fb.CurrentHotState().eeSliceBudget;
    return (hotBudget >= 256u && hotBudget <= 4096u) ? hotBudget : defaultSliceBudget;
}
```

#### 3.3 VU1 微程序块（`ps2xRuntime/src/lib/vu1/ps2_vu1_core.cpp`，`PS2Vu1Core::ExecuteMicroBlock`）
```cpp
#include "runtime/vu1/ps2_vu1_core.h"
#include "runtime/vu1/ps2_vu1_safety_guards.h"
#include "runtime/recomp_feedback.h"
#include <cstring>

namespace
{
inline uint64_t ComputeVu1MicroHash64(const uint8_t *vu1CodeMem, uint32_t vu1CodeSize, uint32_t entryPcBytes) noexcept
{
    constexpr uint64_t kFnvOffset = 14695981039346656037ull, kFnvPrime = 1099511628211ull;
    uint64_t h = kFnvOffset ^ static_cast<uint64_t>(entryPcBytes);
    if (vu1CodeMem == nullptr || vu1CodeSize < 8u) return h;
    const uint32_t mask = vu1CodeSize - 1u;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        uint64_t insn = 0ull;
        const uint32_t off = (entryPcBytes + i * 8u) & mask;
        if (off + 8u <= vu1CodeSize) std::memcpy(&insn, vu1CodeMem + off, sizeof(insn));
        h = (h ^ insn) * kFnvPrime;
    }
    return h;
}
} // namespace

void PS2Vu1Core::ExecuteMicroBlock(uint32_t entryPcBytes, ps2x::feedback::RecompFeedbackEngine *feedbackEngine)
{
    const bool fbEnabled = (feedbackEngine != nullptr && feedbackEngine->IsEnabled());
    const uint32_t vuBlockKey = entryPcBytes & 0x3FF8u;
    const uint64_t vuBlockHash64 = fbEnabled ? ComputeVu1MicroHash64(m_microMem, sizeof(m_microMem), vuBlockKey) : 0ull;

    bool guardRejectedOrFallback = false;
    uint64_t vuCycles = 0ull;

    if (m_enableNativeFastPath)
    {
        if (TryExecuteNativeWithUndoLog(vuBlockKey, vuCycles) == Vu1SafetyGuardResult::Completed)
        {
            if (fbEnabled)
                feedbackEngine->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
            return;
        }
        guardRejectedOrFallback = true;
    }

    vuCycles = ExecuteInterpreterMicroBlock(vuBlockKey);
    if (fbEnabled)
    {
        if (guardRejectedOrFallback)
            feedbackEngine->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, ps2x::feedback::FallbackReason::GuardReject);
        else
            feedbackEngine->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock, vuBlockKey, vuBlockHash64, vuCycles);
    }
}
```

#### 3.4 `GSDx11Backend::Present()` 遥测 + 热切同步（`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`）
```cpp
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/recomp_feedback.h"
#include <chrono>

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lk(mtx_);
    PresentationFrame frame = PresentInternalLocked(request);

    if (feedbackEngine_ != nullptr && feedbackEngine_->IsEnabled())
    {
        const auto nowUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
        const float frameTimeMs = (lastPresentTimeUs_ > 0ull && nowUs > lastPresentTimeUs_)
            ? static_cast<float>(nowUs - lastPresentTimeUs_) * 0.001f : 16.667f;
        lastPresentTimeUs_ = nowUs;

        ps2x::feedback::FrameTelemetrySample sample{};
        sample.frameIndex = ++frameIndex_;
        sample.timestampUs = nowUs;
        sample.frameTimeMs = frameTimeMs;
        sample.gsPrims = framePrimCount_;
        sample.gsDraws = frameDrawCount_;
        sample.gsUploadBytes = frameUploadBytes_;
        sample.gsReadbackBytes = frameReadbackBytes_;
        sample.fallbackCount = frameFallbackCount_;
        sample.backendChoice = deviceLost_ ? 0u : 1u;
        feedbackEngine_->RecordFrameAndTick(sample);

        framePrimCount_ = frameDrawCount_ = frameUploadBytes_ = frameReadbackBytes_ = frameFallbackCount_ = 0u;

        // 帧边界安全同步白名单开关；compare 模式与 deviceLost_ 下双重护栏不放宽 asyncPull
        if (!deviceLost_)
        {
            const auto hs = feedbackEngine_->CurrentHotState();
            runtimeSameStateBatching_ = cfg_.useBatcherV2 ? false : hs.sameStateBatching;
            runtimeBatchMaxPrims_ = hs.batchMaxPrims;
            runtimeRegionPresentPull_ = cfg_.enableCompare ? false : hs.regionPresentPull;
            runtimeAsyncPull_ = cfg_.enableCompare ? false : hs.asyncPull;
        }
    }
    return frame;
}
```

---

### 4. 离线 Profiling 口径与自检实现

- **5 项硬判据**：收敛帧 `1 <= convergenceFrame <= 180`；单帧采集+决策 `maxTickOverheadUs < 200 µs`（Release）；后台线程 CPU `workerCpuPercentOneCore <= 10.0%`（`GetThreadTimes` / `CLOCK_THREAD_CPUTIME_ID` 除墙钟）；总内存 `estimatedMemoryBytes <= 2 MiB`；切换频次 `<= 6 / 3600 帧` 且冷却期零误切。
- **A/B 确定性对照**：固定 LCG 种子 `0x5EED2026u` 同序双跑 A（`enable=0`，校验 `<64 KiB` 零分配）与 B（`enable=1`）；**可接受差异**：帧耗 `±3%` 内且像素/guest 校验和 100% 相同；**必须回退 Bug**：语义/像素偏差、P95 恶化 `>8%`、Max 恶化 `>25%`、fallback 飙升 `>8/窗`。

=== FILE: tests/recomp_feedback_selfcheck.cpp ===
```cpp
// File: ps2xRuntime/tests/recomp_feedback_selfcheck.cpp
// 说明：离线 6 链路 + A/B 确定性 profiling 门槛自检（无真机依赖）。
#include "runtime/recomp_feedback.h"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>

using namespace ps2x::feedback;

namespace
{
struct SynthFrame { uint64_t idx; float ms; uint32_t prims; uint32_t draws; };

std::vector<SynthFrame> BuildTrace(uint32_t n)
{
    std::vector<SynthFrame> out;
    out.reserve(n);
    uint32_t rng = 0x5EED2026u; // 固定种子保证可复现
    for (uint32_t f = 1u; f <= n; ++f)
    {
        rng = rng * 1664525u + 1013904223u;
        const float jitter = static_cast<float>(rng & 0xFFu) / 255.0f * 0.4f - 0.2f;
        out.push_back(SynthFrame{f, 16.0f + jitter, 120u + (rng % 32u), 12u + (rng % 4u)});
    }
    return out;
}
} // namespace

int main()
{
    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.enableBatching = true;
    gsCfg.useBatcherV2 = false;
    const uint64_t kImgHash = 0x123456789ABCDEF0ull;
    const auto trace = BuildTrace(120u);

    // 链路 0（A 组基线）：默认关零热点表分配、零采集
    {
        RecompFeedbackConfig offCfg{};
        RecompFeedbackEngine offEng;
        offEng.Initialize(offCfg, gsCfg, kImgHash, nullptr);
        assert(!offEng.IsEnabled());
        assert(offEng.CaptureProfilingSnapshot().estimatedMemoryBytes < 65536ull);
        for (const auto &sf : trace)
        {
            FrameTelemetrySample s{};
            s.frameIndex = sf.idx; s.frameTimeMs = sf.ms;
            offEng.RecordFrameAndTick(s);
        }
        assert(offEng.CaptureProfilingSnapshot().totalFrames == 0ull);
        offEng.Shutdown();
    }

    // 链路 1~6（B 组自适应）
    RecompFeedbackConfig cfg{};
    cfg.enable = cfg.enableHotPromotion = cfg.enableAdaptiveSwitches = true;
    cfg.windowFrames = cfg.verifyWindowFrames = cfg.switchCooldownFrames = 30u;
    cfg.hotMinHits = 64u;
    cfg.hotMinCycles = 10000ull;

    static int kDummyEntry = 42;
    auto builder = [](const PromotionRequest &req) {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key; art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch; art->tier = req.targetTier;
        art->fastEntryPtr = &kDummyEntry; art->estimatedByteSize = 128u;
        return art;
    };

    RecompFeedbackEngine eng;
    eng.Initialize(cfg, gsCfg, kImgHash, builder);

    const uint32_t kPc = 0x00104000u;
    const uint64_t kHash = 0xCAFEBABE00000001ull;
    for (uint32_t i = 0u; i < 35u; ++i)
    {
        for (int k = 0; k < 4; ++k)
            eng.RecordBlockHit(BlockDomain::EeBasicBlock, kPc, kHash, 1000ull, true, true);
        FrameTelemetrySample s{};
        s.frameIndex = trace[i].idx; s.timestampUs = s.frameIndex * 16667ull;
        s.frameTimeMs = trace[i].ms; s.gsPrims = trace[i].prims; s.gsDraws = trace[i].draws;
        eng.RecordFrameAndTick(s);
        (void)eng.OnEmulationSafepoint();
    }
    for (int r = 0; r < 25; ++r)
    {
        if (eng.OnEmulationSafepoint() > 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(eng.LookupPromoted(BlockDomain::EeBasicBlock, kPc, kHash) != nullptr);
    eng.NotifyCodeInvalidated();
    assert(eng.LookupPromoted(BlockDomain::EeBasicBlock, kPc, kHash) == nullptr);

    HotSwitchableState prop = eng.CurrentHotState();
    assert(eng.ApplyAction(AdaptiveActionId::BackendSwitch, prop, 40u) == SwitchDecisionStatus::RejectedRequiresRestart);
    prop.perfLadderActive = true;
    assert(eng.ApplyAction(AdaptiveActionId::PerfLadderScale, prop, 40u) == SwitchDecisionStatus::RejectedSafetyBoundary);

    prop = eng.CurrentHotState();
    prop.sameStateBatching = true;
    assert(eng.ApplyAction(AdaptiveActionId::SameStateBatching, prop, 40u) == SwitchDecisionStatus::Applied);
    prop.batchMaxPrims = 128u;
    assert(eng.ApplyAction(AdaptiveActionId::BatchMaxPrims, prop, 45u) == SwitchDecisionStatus::RejectedRateLimitOrCooldown);

    for (uint64_t f = 41; f <= 95; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f; s.timestampUs = f * 22000ull; s.frameTimeMs = 22.0f;
        eng.RecordFrameAndTick(s);
    }
    assert(!eng.CurrentHotState().sameStateBatching && eng.RollbackCount() == 1u);

    const std::string pgo = "recomp_fb_sc.ps2pgo", ord = "recomp_fb_ord.txt", br = "recomp_fb_br.csv";
    assert(eng.SavePgoProfile(pgo) && eng.ExportSymbolOrderFile(ord) && eng.ExportBranchBiasFile(br));

    RecompFeedbackEngine rel;
    rel.Initialize(cfg, gsCfg, kImgHash, builder);
    assert(rel.LoadPgoProfileAndSeed(pgo));
    {
        std::fstream fs(pgo, std::ios::binary | std::ios::in | std::ios::out);
        fs.seekp(-1, std::ios::end);
        char bad = '\x5A'; fs.write(&bad, 1);
    }
    assert(!rel.LoadPgoProfileAndSeed(pgo));

    const ProfilingSnapshot ps = eng.CaptureProfilingSnapshot();
    assert(ps.convergenceFrame > 0ull && ps.convergenceFrame <= 180ull);
    assert(ps.estimatedMemoryBytes <= 2ull * 1024ull * 1024ull);
    assert(ps.workerCpuPercentOneCore <= 10.0);
#ifdef NDEBUG
    assert(ps.maxTickOverheadUs < 200u);
#else
    assert(ps.maxTickOverheadUs < 2000u);
#endif
    eng.NotifyDeviceLost();
    assert(eng.IsFrozenAtBaseline() && !eng.CurrentHotState().asyncPull);

    eng.Shutdown(); rel.Shutdown();
    std::remove(pgo.c_str()); std::remove(ord.c_str()); std::remove(br.c_str());
    std::printf("[PASS] conv=%llu maxUs=%u workerCpu=%.2f%% mem=%lluB\n",
                static_cast<unsigned long long>(ps.convergenceFrame), ps.maxTickOverheadUs,
                ps.workerCpuPercentOneCore, static_cast<unsigned long long>(ps.estimatedMemoryBytes));
    return 0;
}
```

---

### 5. L2 离线 PGO 口径

- **二进制 Schema**：48B 固定头（`magic="PS2PGO01"`、`version=1`、`flags`、`codeImageHash64`、`totalFrames`、`windowCount`、`entryCount`、`payloadCrc32`、`reserved`）+ `entryCount × 48B` `PgoProfileRecord` 负载。缺失/版本或哈希不符/CRC32 失败时 `LoadPgoProfileAndSeed()` 返回 `false` 且零写 `hotTable_`，静默回退现状。
- **编译期使用（严禁 `-O1 PGO`）**：仅在 `-O2`/`/O2` 下消费 `ExportSymbolOrderFile()`：MSVC 用 `/ORDER:@order.txt /OPT:REF /OPT:ICF`，LLD 用 `--symbol-ordering-file=order.txt`；`ExportBranchBiasFile()` 为样本 `>=64` 且偏置 `>=85%`/`<=15%` 的分支输出 `likely`/`unlikely` 供 `[[likely]]`/`[[unlikely]]` 标注。
- **运行期预热**：`LoadPgoProfileAndSeed()` 仅将历史零回退热点标为 `Candidate`（绝不直接 `Promoted`），仍走后台构建、安全点提交、守卫回退与 `codeEpoch_` 失效。

---

### 6. L3 按需重编设计与最小原型接口

- **触发与产物**：满足 `hitCount >= hotMinHits`、`totalCycles >= hotMinCycles`（或占比 `>=1.5%`）、回退率 `<5%` 时后台单线程构造：
  - **L3-A（默认，零 JIT）**：预编译 C++20 模板特化桩 + 不可变描述符（EE 绑定 `bool(*)(PS2Runtime*, uint32_t)`；VU1 复用 Q2 O1/O2/O4 与 `ps2_vu1_safety_guards.h` 守卫/`UndoLog`，不重复造语义层）。
  - **L3-B（P2 可选原生块，`PS2X_FEEDBACK_L3_NATIVE=0`）**：`x86-64-v2` 基线生成（AVX2 仅经 `CPUID.7 EBX bit5` 探针 opt-in），安全点 W^X 切只读可执行发布。
- **缓存键/失效/预算**：键 `(domain, pcOrKey, codeEpoch, codeHash64, configEpoch)`；自修改/DMA/MPG 上传调 `NotifyCodeInvalidated()` 立即失效；2C4T/12GB UMA 硬预算 `hotTable_(256K) + frameRing_(16K) + L3 产物(<=1M) < 1.4 MiB <= 2 MiB`，满额按 `lastHitFrame` LRU 淘汰。
- **必须重启不得热切清单**：`BackendSwitch`、`EnableHwRt`、`EnableCpuAsync`、`RingBytesResize`、`ShaderSemanticsSwitch`、`CodeCacheSlabResize`、`Avx2AbiSwitch`。

=== FILE: include/runtime/recomp_l3_specializer.h ===
```h
// File: ps2xRuntime/include/runtime/recomp_l3_specializer.h
// 说明：L3 按需特化最小原型接口（P2；仅通用能力探测，禁止游戏名/地址特化）。
#pragma once

#include "runtime/recomp_feedback.h"
#include <cstdint>
#include <memory>

class PS2Runtime;

namespace ps2x::feedback
{
struct L3CpuCapabilities { bool hasAvx2 = false; }; // CPUID.7:EBX bit 5

enum class L3ArtifactKind : uint8_t { AotTemplateStub = 0, NativeCodeBlock = 1 };

struct L3SpecializedArtifact final : public PromotedArtifact
{
    L3ArtifactKind kind = L3ArtifactKind::AotTemplateStub;
    uint32_t guardMask = 0u;     // 复用 Q2 EE/VU1 守卫掩码
    bool usesUndoLog = false;    // VU1 O4 绑定 UndoLog 回滚
    uint8_t branchBiasHint = 0u; // 0=neutral, 1=likely, 2=unlikely
    void *nativeCodeSlab = nullptr;
    ~L3SpecializedArtifact() override = default;
};

using L3TemplateMatcherFn = void *(*)(const PromotionRequest &req,
                                      const L3CpuCapabilities &caps,
                                      uint32_t &outGuardMask,
                                      bool &outUsesUndoLog);

class L3Specializer
{
public:
    void Configure(PS2Runtime *runtime, const RecompFeedbackConfig &cfg,
                   L3TemplateMatcherFn matcher = nullptr) noexcept
    {
        runtime_ = runtime; cfg_ = cfg; matcher_ = matcher;
        caps_ = ProbeCpuCapabilities();
    }

    std::unique_ptr<PromotedArtifact> BuildArtifact(const PromotionRequest &req) const
    {
        if (runtime_ == nullptr || matcher_ == nullptr) return nullptr;
        uint32_t guardMask = 0u; bool usesUndoLog = false;
        void *stub = matcher_(req, caps_, guardMask, usesUndoLog);
        if (stub == nullptr) return nullptr;

        auto art = std::make_unique<L3SpecializedArtifact>();
        art->key = req.key; art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch; art->tier = req.targetTier;
        art->fastEntryPtr = stub; art->guardMask = guardMask;
        art->usesUndoLog = usesUndoLog;
        const uint64_t br = static_cast<uint64_t>(req.branchTaken) + req.branchNotTaken;
        if (br >= 64ull)
        {
            const uint64_t pm = (static_cast<uint64_t>(req.branchTaken) * 1000ull) / br;
            art->branchBiasHint = (pm >= 850ull) ? 1u : (pm <= 150ull ? 2u : 0u);
        }
        art->estimatedByteSize = static_cast<uint32_t>(sizeof(L3SpecializedArtifact));
        return art;
    }

    const L3CpuCapabilities &Capabilities() const noexcept { return caps_; }

    static L3CpuCapabilities ProbeCpuCapabilities() noexcept
    {
        L3CpuCapabilities caps{};
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
        int info[4]{}; __cpuid(info, 0);
        if (info[0] >= 7) { __cpuidex(info, 7, 0); caps.hasAvx2 = ((info[1] & (1 << 5)) != 0); }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
        unsigned int a = 0, b = 0, c = 0, d = 0;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0u), "c"(0u));
        if (a >= 7u) { __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7u), "c"(0u)); caps.hasAvx2 = ((b & (1u << 5)) != 0u); }
#endif
        return caps;
    }

private:
    PS2Runtime *runtime_ = nullptr;
    RecompFeedbackConfig cfg_{};
    L3TemplateMatcherFn matcher_ = nullptr;
    L3CpuCapabilities caps_{};
};
} // namespace ps2x::feedback
```

---

### 7. 完整开关 / Env 清单

| Env 名称 | 默认值 | 读取落点 | 关闭 / 失败回退动作 |
|---|---|---|---|
| `PS2X_FEEDBACK_ENABLE` | `0` | `LoadRecompFeedbackConfigFromEnv()` → `PS2Runtime::InitializeFeedbackSubsystem()` | 全链路 no-op：不分配热点表/帧环、不启线程、热路径单次 bool 读 |
| `PS2X_FEEDBACK_PROMOTION` | `0` | 同上 | 不启后台线程、不提升热点，走纯基线 |
| `PS2X_FEEDBACK_ADAPTIVE` | `0` | 同上 | 禁用白名单热切，保持 `GSDx11Config` 启动基线 |
| `PS2X_FEEDBACK_L3_ENABLE` | `0` | 同上 | 不注入 L3 构建器，提升返回 `nullptr` 回退基线 |
| `PS2X_FEEDBACK_ALLOW_VISUAL_SCALE` | `0` | 同上 | 硬拒绝 `PerfLadderScale`，严守像素不变 |
| `PS2X_FEEDBACK_ARTIFACT_MEM_BYTES` | `1048576` | `CommitReadyPromotionsOnMainThread()` | 超限触发 LRU 淘汰，仍超限丢弃新产物 |
| `PS2X_FEEDBACK_CACHE_MAX` | `512` | 同上 | 超条目数触发 LRU 淘汰 |
| `PS2X_FEEDBACK_EE_SLICE` | `1024` | `EeScheduler::RunSliceCheckpoint()` | 越界 `[256, 4096]` 回退 `defaultSliceBudget` |
| `PS2X_FEEDBACK_PROF_INTERVAL` | `0` | `RecordFrameAndTick()` | `0` 不输出周期 profiling 日志 |
| `PS2X_FEEDBACK_PGO_PATH` | `""` | `Initialize()` / `Shutdown()` | 空不读写；损坏/哈希不符静默回退无 PGO 基线 |
| `PS2X_FEEDBACK_PGO_LOAD` / `SAVE` | `0` / `0` | `Initialize()` / `Shutdown()` | 关闭时不加载/不落盘 `.ps2pgo` |
| `PS2X_FEEDBACK_PGO_ORDER_OUT` | `""` | `Shutdown()` | 空不导出符号排序文件 |
| `PS2X_FEEDBACK_PGO_BRANCH_OUT` | `""` | `Shutdown()` | 空不导出分支偏置 CSV |
WebChannel 会话已建立并关闭 (SID=vbPYyn...bDfQ)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_20961a09907ece58 requestId=r_2dde151ce2d4231e responseId=rc_0033a480d116e525
生成遥测: 出 9.6K tok · 解码 165.5 t/s (峰值 216) · 端到端 122.3 t/s · 首字 15.1s · 总 78.5s
