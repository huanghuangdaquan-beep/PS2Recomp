生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善 VU1 块追踪机制与帧遥测采样系统
[Agent 状态] 完成 VU1 块命中与回退计数逻辑
[Agent 状态] 实现 Present 帧遥测采样与配置同步
[Agent 状态] 编写重编译反馈性能评估基准测试
[Agent 状态] 规划离线 PGO 与按需重编架构
[思考] 梳理您的自动化流水线设置以核对配置状态
模型输出:
结论：从「接线 3：`VU1Interpreter::run`」断点处续写，补完 VU1 三类计数与代次刷新、Present 帧遥测与白名单热切同步、可编译离线合成 trace profiling smoke 及 L2/L3 设计。总闸关闭时各热路径仅执行单次空指针分支，零 QPC、零原子 RMW、零堆分配。

---

### 1. 补完接线 3：VU1 块 hit/fallback 计数（`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`）

- **落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（顶部补充 `#include "runtime/recomp_feedback.h"`，匿名 `namespace` 新增 `HashVu1MicroBlockEntry`，完整替换 `VU1Interpreter::run`）。
- **配套头文件（`ps2xRuntime/include/runtime/ps2_vu1.h`）**：前向声明 `namespace ps2x::feedback { class RecompFeedbackEngine; }`，新增 `Vu1FeedbackStats`（`fastPathHits` / `guardRejects` / `interpreterFallbacks` / `kicks` / `stalls`）、`Vu1FastBlockFn`、`setFeedbackEngine`、`feedbackStats` 及私有成员 `m_feedback` / `m_feedbackStats` / `m_lastVu1FeedbackCodeGen`。

```cpp
// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（顶部 include 补充）
#include "runtime/recomp_feedback.h"

// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（匿名 namespace 内新增）
namespace
{
    // 基于微码代次与入口起最多 8 对指令生成块指纹，禁止游戏名或固定地址特化
    uint64_t HashVu1MicroBlockEntry(const uint8_t *vuCode,
                                    uint32_t codeSize,
                                    uint32_t entryPc,
                                    uint64_t codeGen) noexcept
    {
        uint64_t h = 14695981039346656037ull ^ (codeGen * 0x9E3779B97F4A7C15ull);
        h ^= static_cast<uint64_t>(entryPc);
        h *= 1099511628211ull;
        if (vuCode != nullptr && entryPc + 8u <= codeSize)
        {
            const uint32_t maxPairs = std::min<uint32_t>(8u, (codeSize - entryPc) / 8u);
            for (uint32_t i = 0u; i < maxPairs; ++i)
            {
                uint64_t pairBits = 0ull;
                std::memcpy(&pairBits, vuCode + entryPc + i * 8u, sizeof(pairBits));
                h ^= pairBits;
                h *= 1099511628211ull;
            }
        }
        return h;
    }
}

// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（完整替换 VU1Interpreter::run）
void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,
                         uint8_t *vuData, uint32_t dataSize,
                         GS &gs, PS2Memory *memory, uint32_t maxCycles)
{
    m_activeVuData = vuData;
    m_activeVuDataSize = dataSize;
    m_activeGs = &gs;
    m_activeMemory = memory;

    const int previousRoundingMode = std::fegetround();
    const bool useVuRounding = std::fesetround(FE_TOWARDZERO) == 0;
    const uint64_t budgetEnd = m_cycle + maxCycles;
    bool programEnded = false;

    // 总闸关闭时 m_feedback == nullptr，热路径仅单次判空，零 QPC/零原子/零堆分配
    ps2x::feedback::RecompFeedbackEngine *const fb = (m_unit == Unit::VU1) ? m_feedback : nullptr;
    const uint32_t entryPc = m_state.pc & microAddressMask();
    const uint64_t startCycle = m_cycle;
    uint64_t blockHash = 0ull;
    bool hitReservedOp = false;

    if (fb != nullptr)
    {
        ++m_feedbackStats.kicks;
        const uint64_t codeGen = memory != nullptr ? memory->getVU1CodeGeneration() : 0ull;
        if (codeGen != m_lastVu1FeedbackCodeGen)
        {
            m_lastVu1FeedbackCodeGen = codeGen;
            // VIF1/DMA 覆写微码时立即递增代码代次，阻断旧快路径误命中
            fb->NotifyCodeInvalidated();
        }
        blockHash = HashVu1MicroBlockEntry(vuCode, codeSize, entryPc, codeGen);
    }

    // 对接现有管线状态与 E.12 守卫：区分 ①快路径命中 ②守卫拒绝 ③回退精确解释器 三类计数
    if (m_unit == Unit::VU1 && (IsVu1NativeEntryEnabledOnce() || fb != nullptr))
    {
        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
            m_xgkick.active,
            m_state.branchPending,
            m_state.ebit,
            m_stopRequested,
            m_state.haltAfterDelaySlot);
        const bool declinedByGuard = pipelinesPending() || ps2x::vu1::ShouldDeclineNativeEntry(guardState);
        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
        (void)debugCfg;

        if (declinedByGuard)
        {
            if (fb != nullptr)
            {
                // ② 守卫拒绝：存在在途管线/XGKICK/延迟槽/E-bit，留在精确解释器
                ++m_feedbackStats.guardRejects;
                ++m_feedbackStats.interpreterFallbacks;
                if (fb->LookupPromoted(ps2x::feedback::BlockDomain::Vu1MicroBlock, entryPc, blockHash) != nullptr)
                {
                    fb->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                                            entryPc,
                                            ps2x::feedback::FallbackReason::GuardReject);
                }
            }
        }
        else if (IsVu1NativeEntryEnabledOnce() && fb != nullptr)
        {
            const ps2x::feedback::PromotedArtifact *const artifact =
                fb->LookupPromoted(ps2x::feedback::BlockDomain::Vu1MicroBlock, entryPc, blockHash);
            if (artifact != nullptr && artifact->fastEntryPtr != nullptr)
            {
                const auto fastFn = reinterpret_cast<Vu1FastBlockFn>(artifact->fastEntryPtr);
                uint64_t fastCycles = 0ull;
                if (fastFn(m_state, vuData, dataSize, gs, memory, maxCycles, fastCycles))
                {
                    // ① 快路径命中且无 bailout：推进周期并记 RecordBlockHit 后返回
                    ++m_feedbackStats.fastPathHits;
                    m_cycle += fastCycles;
                    m_state.cycles = m_cycle;
                    fb->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                                       entryPc,
                                       blockHash,
                                       fastCycles);
                    if (useVuRounding && previousRoundingMode != -1)
                        std::fesetround(previousRoundingMode);
                    return;
                }
                // 运行期 bailout（UndoLog 已回滚状态）：记 ConflictOrHazard 并回退精确解释器
                ++m_feedbackStats.interpreterFallbacks;
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                                        entryPc,
                                        ps2x::feedback::FallbackReason::ConflictOrHazard);
            }
            else
            {
                // ③ 未提升块：走精确解释器
                ++m_feedbackStats.interpreterFallbacks;
            }
        }
        else if (fb != nullptr)
        {
            // PS2X_VU1_NATIVE=0（默认零 JIT）：仅采集热点周期并走精确解释器
            ++m_feedbackStats.interpreterFallbacks;
        }
    }

    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        commitReadyPipelines();
        if (m_state.pc + 8u > codeSize)
            break;

        const DecodedInstructionPair decoded = getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc);
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved)
        {
            hitReservedOp = true;
            if (fb != nullptr)
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                                        entryPc,
                                        ps2x::feedback::FallbackReason::ReservedOp);
            }
            reportReservedInstruction(decoded.upperUsage.reserved, decoded.upperUsage.reserved ? decoded.upper : decoded.lower);
            break;
        }

        uint64_t readyCycle = calculatePairReadyCycle(decoded);
        while (readyCycle > m_cycle)
        {
            if (fb != nullptr)
                ++m_feedbackStats.stalls;
            if (readyCycle >= budgetEnd)
            {
                advanceTo(budgetEnd);
                break;
            }
            advanceTo(readyCycle);
            readyCycle = calculatePairReadyCycle(decoded);
        }
        if (m_cycle >= budgetEnd)
            break;

        uint8_t writtenVi = 0u;
        int32_t oldVi = 0;
        for (uint32_t reg = 1; reg < 16u; ++reg)
        {
            if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
            {
                writtenVi = static_cast<uint8_t>(reg);
                oldVi = m_state.vi[reg];
                break;
            }
        }

        const VfAccess upperWrite = decoded.upperUsage.vfWrite;
        const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
        const bool hasUpperWrite = upperWrite.reg != 0u;
        const bool hasLowerWrite = lowerWrite.reg != 0u && decoded.suppressedLowerVf != lowerWrite.reg;
        const bool hasDistinctLowerWrite = hasLowerWrite && (!hasUpperWrite || lowerWrite.reg != upperWrite.reg);
        float oldUpperVf[4]{};
        float newUpperVf[4]{};
        float oldLowerVf[4]{};
        float newLowerVf[4]{};
        float oldAcc[4]{};
        float newAcc[4]{};
        if (hasUpperWrite)
            std::memcpy(oldUpperVf, m_state.vf[upperWrite.reg], sizeof(oldUpperVf));
        if (hasDistinctLowerWrite)
            std::memcpy(oldLowerVf, m_state.vf[lowerWrite.reg], sizeof(oldLowerVf));
        if (decoded.upperUsage.accWrite != 0u)
            std::memcpy(oldAcc, m_state.acc, sizeof(oldAcc));

        if (decoded.iBit)
        {
            execUpper(decoded.upper);
            float immediate = 0.0f;
            std::memcpy(&immediate, &decoded.lower, sizeof(immediate));
            m_state.i = normalizeOperand(immediate);
        }
        else if (decoded.upperVfShadowReg != 0u)
        {
            float oldVf[4]{};
            float upperVf[4]{};
            std::memcpy(oldVf, m_state.vf[decoded.upperVfShadowReg], sizeof(oldVf));
            execUpper(decoded.upper);
            std::memcpy(upperVf, m_state.vf[decoded.upperVfShadowReg], sizeof(upperVf));
            std::memcpy(m_state.vf[decoded.upperVfShadowReg], oldVf, sizeof(oldVf));
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
            std::memcpy(m_state.vf[decoded.upperVfShadowReg], upperVf, sizeof(upperVf));
        }
        else
        {
            execUpper(decoded.upper);
            m_state.vf[0][0] = 0.0f;
            m_state.vf[0][1] = 0.0f;
            m_state.vf[0][2] = 0.0f;
            m_state.vf[0][3] = 1.0f;
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
        }

        m_viBranchBackupValid = false;

        if (hasUpperWrite)
        {
            std::memcpy(newUpperVf, m_state.vf[upperWrite.reg], sizeof(newUpperVf));
            std::memcpy(m_state.vf[upperWrite.reg], oldUpperVf, sizeof(oldUpperVf));
            const uint32_t latency = decoded.upperUsage.vfLatency != 0u
                                         ? decoded.upperUsage.vfLatency
                                         : decoded.upperUsage.latency;
            queueVfWrite(upperWrite.reg, upperWrite.lanes, newUpperVf, latency);
        }
        if (hasDistinctLowerWrite)
        {
            std::memcpy(newLowerVf, m_state.vf[lowerWrite.reg], sizeof(newLowerVf));
            std::memcpy(m_state.vf[lowerWrite.reg], oldLowerVf, sizeof(oldLowerVf));
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, lowerWrite.lanes, newLowerVf, latency);
        }
        if (decoded.upperUsage.accWrite != 0u)
        {
            std::memcpy(newAcc, m_state.acc, sizeof(newAcc));
            std::memcpy(m_state.acc, oldAcc, sizeof(oldAcc));
            queueAccWrite(decoded.upperUsage.accWrite, newAcc, kAccForwardLatency);
        }
        if (writtenVi != 0u)
        {
            const int32_t newVi = m_state.vi[writtenVi];
            m_state.vi[writtenVi] = oldVi;
            const uint32_t latency = decoded.lowerUsage.viLatency != 0u
                                         ? decoded.lowerUsage.viLatency
                                         : decoded.lowerUsage.latency;
            queueViWrite(writtenVi, newVi, latency);
        }

        markPairWrites(decoded);
        if (writtenVi != 0u && decoded.lowerUsage.delaysNextBranchRead)
            recordViWriteForBranch(writtenVi, oldVi);

        m_state.vf[0][0] = 0.0f;
        m_state.vf[0][1] = 0.0f;
        m_state.vf[0][2] = 0.0f;
        m_state.vf[0][3] = 1.0f;
        m_state.vi[0] = 0;

        uint32_t nextPc = m_state.pc + 8u;
        if (nextPc >= codeSize)
            nextPc = 0u;
        m_state.pc = nextPc;

        if (m_state.branchPending)
        {
            if (m_state.branchDelay == 0u)
            {
                m_state.pc = m_state.branchTarget & microAddressMask();
                m_state.branchPending = false;
            }
            else
            {
                --m_state.branchDelay;
            }
        }

        const bool dHalt = decoded.dBit && m_state.dBitEnabled;
        const bool tHalt = decoded.tBit && m_state.tBitEnabled;
        const bool haltBit = dHalt || tHalt;
        const bool haltBranch = haltBit && decoded.lowerUsage.pipeline == PipelineBranch;

        if (m_state.haltAfterDelaySlot)
        {
            m_state.stoppedByD = m_pendingHaltD;
            m_state.stoppedByT = m_pendingHaltT;
            programEnded = true;
        }
        else if (m_state.ebit)
            programEnded = true;
        else if (haltBit && !haltBranch)
        {
            m_state.stoppedByD = dHalt;
            m_state.stoppedByT = tHalt;
            programEnded = true;
        }
        else if (decoded.eBit)
            m_state.ebit = true;
        else if (haltBranch)
        {
            m_state.haltAfterDelaySlot = true;
            m_pendingHaltD = dHalt;
            m_pendingHaltT = tHalt;
        }

        advanceOneCycle();
        if (programEnded)
            break;
    }

    if (programEnded)
    {
        flushPipelines();
        m_state.ebit = false;
        m_state.haltAfterDelaySlot = false;
        m_pendingHaltD = false;
        m_pendingHaltT = false;
    }
    m_state.cycles = m_cycle;

    // 精确解释器正常完成后上报本块周期，驱动热点识别
    if (fb != nullptr && !hitReservedOp && m_cycle > startCycle)
    {
        fb->RecordBlockHit(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                           entryPc,
                           blockHash,
                           m_cycle - startCycle);
    }

    if (useVuRounding && previousRoundingMode != -1)
        std::fesetround(previousRoundingMode);
}
```

---

### 2. 接线 4：Present 帧遥测采样 + 白名单热切同步（`gs_dx11_backend.h` / `gs_dx11_backend.cpp`）

- **配置项依赖（`struct GSDx11Config`，若未声明则补齐）**：
  - `uint32_t batchMaxPrims = 256u;`（`PS2X_DX11_BATCH_MAX_PRIMS`，区间 `[16, 4096]`）
  - `uint32_t batcherV2MaxPrims = 256u;`（`PS2X_DX11_BATCHER_V2_MAX_PRIMS`，区间 `[16, 4096]`）
- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`（仅前向声明 `RecompFeedbackEngine`，保存非拥有指针）

```cpp
namespace ps2x::feedback
{
    class RecompFeedbackEngine;
}

// 在 class GSDx11Backend public 区域新增：
public:
    using EeSliceSyncFn = std::function<void(uint32_t)>;
    void SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                           EeSliceSyncFn eeSliceSync = nullptr) noexcept;

// 在 class GSDx11Backend private 区域新增：
private:
    void SampleTelemetryAndSyncHotSwitchLocked() noexcept;

    ps2x::feedback::RecompFeedbackEngine *feedback_ = nullptr; // 关闭时恒为 nullptr，零 QPC
    EeSliceSyncFn eeSliceSyncFn_;
    uint64_t feedbackFrameIndex_ = 0ull;
    uint64_t prevSampleTimestampUs_ = 0ull;
    uint64_t prevAcceptedCount_ = 0ull;
    uint64_t prevFallbackCount_ = 0ull;
    uint64_t frameDrawCalls_ = 0ull;
    uint64_t frameUploadBytes_ = 0ull;
```

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（顶部补充 `#include "runtime/recomp_feedback.h"`、`#include <algorithm>`、`#include <chrono>`，新增 `SetFeedbackEngine`、`SampleTelemetryAndSyncHotSwitchLocked`，并完整替换 `GSDx11Backend::Present`）

```cpp
// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
#include "runtime/recomp_feedback.h"
#include <algorithm>
#include <chrono>

void GSDx11Backend::SetFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine,
                                      EeSliceSyncFn eeSliceSync) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    feedback_ = engine;
    eeSliceSyncFn_ = std::move(eeSliceSync);
    feedbackFrameIndex_ = 0ull;
    prevSampleTimestampUs_ = 0ull;
    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;
}

void GSDx11Backend::SampleTelemetryAndSyncHotSwitchLocked() noexcept
{
    if (feedback_ == nullptr || !feedback_->IsEnabled())
    {
        return;
    }

    // 仅在反馈总闸开启时调用时钟，关闭路径零 QPC
    const auto nowUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    const float frameMs = (prevSampleTimestampUs_ != 0ull && nowUs > prevSampleTimestampUs_)
                              ? static_cast<float>(nowUs - prevSampleTimestampUs_) * 0.001f
                              : 16.667f;
    prevSampleTimestampUs_ = nowUs;

    ps2x::feedback::FrameTelemetrySample sample{};
    sample.frameIndex = ++feedbackFrameIndex_;
    sample.timestampUs = nowUs;
    sample.frameTimeMs = frameMs;
    sample.gsPrims = static_cast<uint32_t>(
        std::min<uint64_t>(acceptedCount_ - prevAcceptedCount_, 0xFFFFFFFFull));
    sample.gsDraws = static_cast<uint32_t>(std::min<uint64_t>(frameDrawCalls_, 0xFFFFFFFFull));
    sample.gsUploadBytes = static_cast<uint32_t>(std::min<uint64_t>(frameUploadBytes_, 0xFFFFFFFFull));
    sample.fallbackCount = static_cast<uint32_t>(
        std::min<uint64_t>(fallbackCount_ - prevFallbackCount_, 0xFFFFFFFFull));
    sample.backendChoice = (dxReady_ && !deviceLost_) ? 1u : 0u;

    prevAcceptedCount_ = acceptedCount_;
    prevFallbackCount_ = fallbackCount_;
    frameDrawCalls_ = 0ull;
    frameUploadBytes_ = 0ull;

    // 写入帧环形缓冲；窗口边界异步触发后台热点评估与白名单决策
    feedback_->RecordFrameAndTick(sample);

    // 仅同步白名单可热切项；BackendSwitch/EnableHwRt/EnableCpuAsync/RingBytesResize/
    // ShaderSemanticsSwitch 由决策层 TryApplyHotSwitch 直接拒绝，此处绝不触碰
    const ps2x::feedback::HotSwitchableState &hs = feedback_->CurrentHotState();

    config_.sameStateBatching = hs.sameStateBatching;
    config_.batchMaxPrims = std::clamp(hs.batchMaxPrims, 16u, 4096u);
    config_.regionPresentPull = hs.regionPresentPull;

    // 互斥约束 1：compare 模式强制同步回读，禁止热切打开 asyncPull
    config_.asyncPull = config_.enableCompare ? false : hs.asyncPull;

    // 互斥约束 2：V2 batcher 子开关强依赖主开关 useBatcherV2 且实例就绪
    if (config_.useBatcherV2 && batcherV2Ready_ && batcherV2_)
    {
        config_.batcherV2MaxPrims = std::clamp(hs.batcherV2MaxPrims, 16u, 4096u);
    }

    // 异步下发 eeSliceBudget 至 EeScheduler，在下次安全点生效，零锁竞争
    if (eeSliceSyncFn_)
    {
        eeSliceSyncFn_(std::clamp(hs.eeSliceBudget, 256u, 4096u));
    }
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_)
        {
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }

    // 帧边界采样与白名单热切同步（关闭时 feedback_==nullptr，单次判空跳过）
    if (feedback_ != nullptr)
    {
        SampleTelemetryAndSyncHotSwitchLocked();
    }

    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}
```

---

### 3. Profiling 实测方案 + 可编译合成 Trace Smoke

- **待实机回填静态目标（i3-4170）**：采集+决策 `< 200 µs/帧`；后台线程空闲 `0% CPU`（实测阈值 `< 1.0%`）；产物缓存 `≤ 2 MiB`；切换 `≤ 6 次 / 3600 帧`；固定合成 trace 双跑快照哈希 `hash_run1 == hash_run2`。

=== FILE: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp ===
```cpp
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

constexpr uint32_t kTotalFrames = 3600u;
constexpr uint32_t kWindowFrames = 60u;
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

struct SyntheticRunResult
{
    uint64_t snapshotHash = 0ull;
    uint32_t convergenceFrame = 0u;
    double avgFrameOverheadUs = 0.0;
    double p95FrameOverheadUs = 0.0;
    double maxFrameOverheadUs = 0.0;
    double idleCpuPercent = 0.0;
    size_t promotedBytes = 0u;
    uint32_t promotedCount = 0u;
    uint32_t switchCount = 0u;
    uint32_t rollbackCount = 0u;
    bool guardChecksPassed = true;
};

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
        sample.fallbackCount = 0u;
        sample.backendChoice = 1u;

        engine.RecordFrameAndTick(sample);
        (void)engine.CommitReadyPromotionsOnMainThread();

        const auto t1 = std::chrono::steady_clock::now();
        frameOverheadsUs.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());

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

    double sumUs = 0.0;
    for (double v : frameOverheadsUs) sumUs += v;
    out.avgFrameOverheadUs = sumUs / static_cast<double>(frameOverheadsUs.size());
    std::sort(frameOverheadsUs.begin(), frameOverheadsUs.end());
    out.p95FrameOverheadUs = frameOverheadsUs[static_cast<size_t>(frameOverheadsUs.size() * 95u / 100u)];
    out.maxFrameOverheadUs = frameOverheadsUs.back();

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
    std::printf("worker_idle_cpu_pct=%.2f%% (target~0%%)\n", run1.idleCpuPercent);
    std::printf("hash_run1=0x%016llX hash_run2=0x%016llX match=%s\n",
                static_cast<unsigned long long>(run1.snapshotHash),
                static_cast<unsigned long long>(run2.snapshotHash),
                hashMatch ? "YES" : "NO");
    std::printf("policy_guards=%s status=%s\n",
                (policyOk && run1.guardChecksPassed) ? "PASS" : "FAIL",
                allPass ? "PASS" : "FAIL");

    return allPass ? 0 : 1;
}
```

- **编译 `.bat` 说明**：主工程构建脚本无需改动；若接入离线 smoke 回归脚本，仅需追加一行无窗口/无音频独立编译命令：
  ```bat
  cl /nologo /std:c++20 /O2 /EHsc /I ps2xRuntime\include ^
     dx11_work\03_impl\smoke\recomp_feedback_profiling.cpp ^
     ps2xRuntime\src\lib\recomp_feedback.cpp ^
     ps2xRuntime\src\lib\recomp_feedback_config.cpp ^
     ps2xRuntime\src\lib\gs\dx11\gs_dx11_config.cpp ^
     /Fe:dx11_work\03_impl\smoke\recomp_feedback_profiling.exe
  ```

---

### 4. L2 / L3 附加设计（P2）

#### L2 离线 PGO 导出格式与喂法
- **二进制头（`.p2pg`，48 字节小端）**：`magic[4]="P2PG"`（`0x47503250u`）、`version=1`（`uint16_t`）、`headerSize=48`（`uint16_t`）、`flags`（`uint32_t`，bit0=EE / bit1=VU1）、`codeImageHash64`（`uint64_t`，绑定 ELF CRC32 + entry + `PT_LOAD` 布局，禁止游戏名）、`recordCount`（`uint32_t`）、`recordSize`（`uint32_t` == `sizeof(PgoProfileRecord)`）、`payloadCrc32`（`uint32_t`）、`headerCrc32`（`uint32_t`，覆盖前 44 字节）。
- **损坏/不符回退**：启动依次校验 `magic`、`version`、`headerSize`、`recordSize`、`headerCrc32`、`codeImageHash64`、`payloadCrc32`；任一项失败立即丢弃文件并回退冷启动基线，不写入 `hotTable_`。
- **双路喂法（严禁重做已证伪的 `-O1 PGO`）**：
  1. 运行期预热：`PS2X_FEEDBACK_PGO_LOAD=1` 时将有效记录播种为 `HotBlockState::Candidate`；
  2. AOT 符号排序：`ExportSymbolOrderFile` 按 `totalCycles` 降序（次键 `hitCount`）输出函数符号列表，在常规 `-O2` 链接期喂给 `link.exe /ORDER:@pgo_order.txt` 或 LLD `--symbol-ordering-file=pgo_order.txt`，聚拢热函数以降低 i3-4170 32 KiB L1i 与 3 MiB L3 的指令缓存抖动。

#### L3 按需重编口径（默认零 JIT，可选 `PS2X_FEEDBACK_L3_NATIVE=0`）
- **Tier1（默认，零 JIT）**：后台单线程仅构造不可变 `PromotedArtifact`，映射到静态预编译的 C++ 特化快路径，不分配可执行页。
- **Tier2（可选，`PS2X_FEEDBACK_L3_NATIVE=1`）**：后台单线程对持续高占比热点块生成紧凑 **x86-64-v2** 原生块（仅 `CPUID.7 EBX bit5` 探针通过时启用 AVX2，严禁 AVX-512）；采用严格 **W^X**（`PAGE_READWRITE` 写入 → `PAGE_EXECUTE_READ` + `FlushInstructionCache`），原生块体积计入 `kMaxPromotedArtifactBytes = 2 MiB` 上限，超限按 LRU 淘汰。
- **守卫与回退**：EE 校验 `codeEpoch`、非延迟槽、`EXL==0`、无挂起中断；VU1 强制串联 `ShouldDeclineNativeEntry` + `Vu1Mem16KBConcurrencyGuard` + `Vu1QwordUndoLog`。运行期 bailout 经 UndoLog 回滚状态后交精确解释器/静态重编译基线重放并记 `RecordBlockFallback`；触发 `maxPromotedFallbacks`（默认 2）降级冷却，累计达 `maxDemotionsBeforeBlacklist`（默认 3）拉黑；SMC 或 VIF1 覆写代码区触发 `NotifyCodeInvalidated()` 递增 `codeEpoch_`，旧产物在安全点转入 `retiredArtifacts_` 延迟释放。
WebChannel 会话已建立并关闭 (SID=NCmigL...Y8Ug)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_a3257a44f22e25d6 requestId=r_25c754e9b42e15f9 responseId=rc_af16f2762863a55d
生成遥测: 出 10.2K tok · 解码 163.0 t/s (峰值 606) · 端到端 121.7 t/s · 首字 15.2s · 总 83.5s
