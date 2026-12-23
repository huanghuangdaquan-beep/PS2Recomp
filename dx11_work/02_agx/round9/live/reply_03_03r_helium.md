生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善 VU1 计数机制及帧遥测热切同步
[Agent 状态] 补完 VU1 块命中计数与回退逻辑
[Agent 状态] 实现 Present 帧遥测采样与白名单热切
[Agent 状态] 构建重编反馈分析模拟测试用例
[Agent 状态] 规划离线 PGO 导出与按需重编设计
[思考] 继续生成您的接线计数说明
模型输出:
结论：从「接线 3：`VU1Interpreter::run`」断点处继续，补齐 VU1 三类计数与代次刷新、Present 帧遥测采样与白名单热切同步、可编译离线合成 trace profiling smoke（含编译脚本说明），以及 P2 阶段的 L2/L3 设计。总闸关闭时各处热路径均仅执行单次空指针判空分支（零 QPC、零原子 RMW、零堆分配）。

---

### 1. 补完接线 3：VU1 块 hit/fallback 计数（`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`）

- **落点**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`，文件顶部补充 `#include "runtime/recomp_feedback.h"`，匿名 `namespace` 新增 `HashVu1MicroBlockEntry`，完整替换 `VU1Interpreter::run`。
- **配套头文件声明**（若尚未合入 `ps2xRuntime/include/runtime/ps2_vu1.h`）：
  - 前向声明 `namespace ps2x::feedback { class RecompFeedbackEngine; }`；
  - 新增 `struct Vu1FeedbackStats`（`fastPathHits` / `guardRejects` / `interpreterFallbacks` / `kicks` / `stalls`）、`using Vu1FastBlockFn`、`setFeedbackEngine`、`feedbackStats` 与私有成员 `m_feedback` / `m_feedbackStats` / `m_lastVu1FeedbackCodeGen`。

```cpp
// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（顶部 include 补充）
#include "runtime/recomp_feedback.h"

// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp（匿名 namespace 内新增）
namespace
{
    // 基于当前微程序代次与入口起最多 8 对指令生成块指纹，不特化任何固定 PC 或游戏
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

    // 反馈采样总闸：m_feedback == nullptr 时单次判空跳过，零 QPC/零原子 RMW/零堆分配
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
            // 微码被 VIF1/DMA 覆写时刷新代码代次，确保旧块不会误命中
            fb->NotifyCodeInvalidated();
        }
        blockHash = HashVu1MicroBlockEntry(vuCode, codeSize, entryPc, codeGen);
    }

    // 对接现有管线状态与 E.12 入口守卫：区分 ①快路径命中 ②守卫拒绝 ③回退精确解释器 三类计数
    if (m_unit == Unit::VU1 && (IsVu1NativeEntryEnabledOnce() || fb != nullptr))
    {
        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
            m_xgkick.active,
            m_state.branchPending,
            m_state.ebit,
            m_stopRequested,
            m_state.haltAfterDelaySlot);
        const bool pipelineBusy = pipelinesPending();
        const bool declinedByGuard = pipelineBusy || ps2x::vu1::ShouldDeclineNativeEntry(guardState);
        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
        (void)debugCfg;

        if (declinedByGuard)
        {
            if (fb != nullptr)
            {
                // ② 守卫拒绝：管线未排空或 XGKICK/延迟槽/E-bit 处于在途状态，强制留在精确解释器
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
                    // ① 快路径命中且无 bailout：累加周期并记录命中后直接返回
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
                // 快路径运行期 bailout（UndoLog 已回滚寄存器与 16KiB 数据）：记录冲突并回退精确解释器
                ++m_feedbackStats.interpreterFallbacks;
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::Vu1MicroBlock,
                                        entryPc,
                                        ps2x::feedback::FallbackReason::ConflictOrHazard);
            }
            else
            {
                // ③ 未提升冷/候选块：回退精确解释器
                ++m_feedbackStats.interpreterFallbacks;
            }
        }
        else if (fb != nullptr)
        {
            // PS2X_VU1_NATIVE=0（默认零 JIT）：守卫通过也走精确解释器，仅采集热点周期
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
            std::memcpy(oldVf,
                        m_state.vf[decoded.upperVfShadowReg],
                        sizeof(oldVf));
            execUpper(decoded.upper);
            std::memcpy(upperVf,
                        m_state.vf[decoded.upperVfShadowReg],
                        sizeof(upperVf));
            std::memcpy(m_state.vf[decoded.upperVfShadowReg],
                        oldVf,
                        sizeof(oldVf));
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
            std::memcpy(m_state.vf[decoded.upperVfShadowReg],
                        upperVf,
                        sizeof(upperVf));
        }
        else
        {
            execUpper(decoded.upper);
            // vf0 为常量 (0,0,0,1)：上半指令写入仅用于保留 MAC 标志，下半指令必须仍读到常量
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
            const uint32_t latency =
                decoded.upperUsage.vfLatency != 0u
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
            // ACC 前递到下一条上半指令；其算术标志仍遵循 FMAC 4 周期时序
            queueAccWrite(decoded.upperUsage.accWrite, newAcc,
                          kAccForwardLatency);
        }
        if (writtenVi != 0u)
        {
            const int32_t newVi = m_state.vi[writtenVi];
            m_state.vi[writtenVi] = oldVi;
            const uint32_t latency =
                decoded.lowerUsage.viLatency != 0u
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

    // 正常执行完精确解释器后向热点表汇报本次 VU1 块周期，驱动后台提升评估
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

- **落点 1**：`ps2xRuntime/include/runtime/gs/dx11/gs_dx11_backend.h`（仅前向声明 `RecompFeedbackEngine`，保存非拥有指针与帧增量状态）

```cpp
// 在 gs_dx11_backend.h 顶部前向声明：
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

- **落点 2**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp`（顶部补充 `#include "runtime/recomp_feedback.h"`、`#include <algorithm>`、`#include <chrono>`，新增 `SetFeedbackEngine`、`SampleTelemetryAndSyncHotSwitchLocked`，并完整替换 `GSDx11Backend::Present`）。
- **新增配置字段**（归属 `struct GSDx11Config`，若当前树尚未声明则补齐）：
  - `uint32_t batchMaxPrims = 256u;`（`PS2X_DX11_BATCH_MAX_PRIMS`: `[16, 4096]`）
  - `uint32_t batcherV2MaxPrims = 256u;`（`PS2X_DX11_BATCHER_V2_MAX_PRIMS`: `[16, 4096]`）

```cpp
// 落点：ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp（顶部 include 补充）
#include "runtime/recomp_feedback.h"
#include <algorithm>
#include <chrono>

// 新增：绑定反馈引擎与 EE 切片预算同步回调（在 PS2Runtime::run 装配后端后调用一次）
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

// 新增：帧边界遥测采样 + 白名单热切同步（必须在持有 mtx_ 且 feedback_ != nullptr 时调用）
void GSDx11Backend::SampleTelemetryAndSyncHotSwitchLocked() noexcept
{
    if (feedback_ == nullptr || !feedback_->IsEnabled())
    {
        return;
    }

    // 仅在总闸开启时读取单调时钟，关闭路径零 QPC 开销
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

    // 写入帧级环形缓冲；窗口边界自动触发聚合、热点候选异步入队与白名单自适应评估
    feedback_->RecordFrameAndTick(sample);

    // 白名单热切同步：必须重启项（BackendSwitch / EnableHwRt / EnableCpuAsync /
    // RingBytesResize / ShaderSemanticsSwitch）已在决策层 TryApplyHotSwitch 直接拒绝，不在此处触碰
    const ps2x::feedback::HotSwitchableState &hs = feedback_->CurrentHotState();

    config_.sameStateBatching = hs.sameStateBatching;
    config_.batchMaxPrims = std::clamp(hs.batchMaxPrims, 16u, 4096u);
    config_.regionPresentPull = hs.regionPresentPull;

    // 互斥约束 1：enableCompare 模式下强制同步回读，禁止热切开启 asyncPull
    config_.asyncPull = config_.enableCompare ? false : hs.asyncPull;

    // 互斥约束 2：V2 batcher 子开关强依赖主开关 useBatcherV2 且实例就绪，主开关关闭时忽略
    if (config_.useBatcherV2 && batcherV2Ready_ && batcherV2_)
    {
        config_.batcherV2MaxPrims = std::clamp(hs.batcherV2MaxPrims, 16u, 4096u);
    }

    // 同步 EE 调度切片预算到 EeScheduler（原子写，在下次安全点生效，零锁竞争）
    if (eeSliceSyncFn_)
    {
        eeSliceSyncFn_(std::clamp(hs.eeSliceBudget, 256u, 4096u));
    }
}

// 完整替换：GSDx11Backend::Present
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页 PullGpu 回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        // P1-5：显示区域（display1/2 矩形）∩ GPU 脏页集再回拷；无 GPU 写（脏页空）则跳过。
        // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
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
            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }
            // R7-1：异步回读或保留离屏脏页时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页才清标记。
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

    // 帧边界遥测采样与白名单热切同步（关闭时 feedback_==nullptr，单次判空跳过、零 QPC）
    if (feedback_ != nullptr)
    {
        SampleTelemetryAndSyncHotSwitchLocked();
    }

    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}
```

---

### 3. Profiling 实测方案与可编译合成 Trace Smoke

| 观测维度 | 采样口径 | 静态目标（待 i3-4170 实机回填） |
| :--- | :--- | :--- |
| 热点收敛帧数 | 连续两个 60 帧窗口内热点集合对称差变化率 `< 5%` 且无热切 | 记录实际帧数（预期 ≤ 360 帧） |
| 采集+决策耗时 | 单帧 `LookupPromoted` + `RecordBlockHit` + `RecordFrameAndTick` + `CommitReadyPromotionsOnMainThread` | `< 200 µs / 帧` |
| 后台线程占用 | 空闲 200ms 窗口内 `GetProcessTimes` 内核+用户态 CPU 时间占比 | `0% CPU`（实测阈值 `< 1.0%` 容差） |
| 产物缓存字节数 | `engine.TotalPromotedBytes()`（固定结构另有 `hotTable_` 256 KiB + `frameRing_` 16 KiB） | `≤ 2 MiB`（总预算 `≤ 4 MiB`） |
| 切换频次 | 3600 帧内 `AuditLog()` 中 `Applied` / `RolledBackDegraded` 条数 | `≤ 6 次 / 3600 帧` |
| 离线可复现性 | 固定合成 trace 独立双跑，比对 64 位 FNV-1a 快照哈希 | `hash_run1 == hash_run2` |

=== FILE: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp ===
```cpp
// File: dx11_work/03_impl/smoke/recomp_feedback_profiling.cpp
// 说明：运行期反馈引擎离线 profiling 与合成 trace 确定性 smoke。
// 约束：无窗口、无音频、不接真实游戏；固定合成热点/帧序列双跑校验快照哈希一致；
//       覆盖总闸关闭零线程、重启项拒绝、compare 互斥约束与空闲后台线程 0% CPU 测量。

#include "runtime/recomp_feedback.h"
#include "runtime/recomp_feedback_config.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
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

// 伪静态快路径占位函数，仅用于提供非空只读指针，不执行实际客机代码
void DummyPromotedFastPath() noexcept {}

// 获取当前进程累计内核+用户态 CPU 微秒（Windows 实测空闲期后台线程占用）
uint64_t GetProcessCpuTimeUs() noexcept
{
#if defined(_WIN32)
    FILETIME creation{}, exitTime{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exitTime, &kernel, &user))
    {
        return 0ull;
    }
    const auto toU64 = [](const FILETIME &ft) noexcept -> uint64_t
    {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32u) | static_cast<uint64_t>(ft.dwLowDateTime);
    };
    return (toU64(kernel) + toU64(user)) / 10ull;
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
        // 固定估算大小（4 KiB/块），保证双跑缓存字节数与快照哈希确定性一致
        art->estimatedByteSize = 4096u;
        builtCount.fetch_add(1u, std::memory_order_release);
        return art;
    };

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kSyntheticImageHash, builder);

    // 校验重启项在决策层被直接拒绝
    {
        const HotSwitchableState proposed = engine.CurrentHotState();
        const SwitchDecisionStatus st1 = engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, proposed, 1u);
        const SwitchDecisionStatus st2 = engine.TryApplyHotSwitch(AdaptiveActionId::EnableHwRt, proposed, 1u);
        if (st1 != SwitchDecisionStatus::RejectedRequiresRestart ||
            st2 != SwitchDecisionStatus::RejectedRequiresRestart)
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

        // 1. 合成 12 个稳定热点块（8 个 EE + 4 个 VU1）与 48 个稀疏冷块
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

        const uint32_t coldIdx = frame % kColdBlockCount;
        const uint32_t coldPc = 0x00200000u + coldIdx * 0x80u;
        engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                              coldPc,
                              SyntheticBlockHash(coldPc, BlockDomain::EeBasicBlock),
                              80ull);

        // 2. 合成确定性帧级遥测样本（固定时间戳避免墙钟抖动污染快照哈希）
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

        // 窗口边界：同步排空本窗口已入队的后台提升并计算热点集合变化率
        if ((frame % kWindowFrames) == 0u)
        {
            for (int spin = 0; spin < 20; ++spin)
            {
                if (engine.CommitReadyPromotionsOnMainThread() > 0u)
                {
                    break;
                }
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
                {
                    curHotSet.insert((static_cast<uint64_t>(dom) << 32u) | pc);
                }
            }

            size_t symDiff = 0u;
            for (uint64_t k : curHotSet)
            {
                if (prevHotSet.find(k) == prevHotSet.end()) ++symDiff;
            }
            for (uint64_t k : prevHotSet)
            {
                if (curHotSet.find(k) == curHotSet.end()) ++symDiff;
            }
            const size_t denom = std::max<size_t>(1u, std::max(curHotSet.size(), prevHotSet.size()));
            const double changeRate = static_cast<double>(symDiff) / static_cast<double>(denom);
            const bool noSwitchInWindow = (engine.AuditLog().size() == prevAuditSize);

            if (!curHotSet.empty() && changeRate < 0.05 && noSwitchInWindow)
            {
                ++stableWindows;
                if (out.convergenceFrame == 0u && stableWindows >= 2u)
                {
                    out.convergenceFrame = frame;
                }
            }
            else
            {
                stableWindows = 0u;
            }

            prevHotSet = std::move(curHotSet);
            prevAuditSize = engine.AuditLog().size();
        }
    }

    // 测量后台线程空闲 200ms 期间的 CPU 占用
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

    uint32_t appliedSwitches = 0u;
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        if (rec.status == SwitchDecisionStatus::Applied ||
            rec.status == SwitchDecisionStatus::RolledBackDegraded)
        {
            ++appliedSwitches;
        }
    }
    out.switchCount = appliedSwitches;

    // 汇总确定性快照哈希（覆盖提升集合、热切状态、最后窗口统计与审计日志）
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

    // 2. compare 模式：尝试开启 asyncPull 必须返回 RejectedMutexConstraint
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
                kTotalFrames,
                kWindowFrames,
                run1.promotedCount,
                run1.promotedBytes,
                RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    std::printf("convergence_frame=%u switches_per_3600=%u rollbacks=%u\n",
                run1.convergenceFrame,
                run1.switchCount,
                run1.rollbackCount);
    std::printf("frame_overhead_us: avg=%.2f p95=%.2f max=%.2f (target<200.00)\n",
                run1.avgFrameOverheadUs,
                run1.p95FrameOverheadUs,
                run1.maxFrameOverheadUs);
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

- **编译 `.bat` 改动说明**：现有主工程构建脚本无需修改。若需纳入离线 smoke 回归，可在独立 smoke 脚本中追加如下编译命令（无窗口/无音频、不链接 raylib/D3D11）：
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
- **二进制头（`.p2pg`，固定 48 字节，小端）**：
  - `magic[4]` = `"P2PG"`（`0x47503250u`）；`version` = `1u`（`uint16_t`）；`headerSize` = `48u`（`uint16_t`）；
  - `flags`（`uint32_t`，bit0 含 EE 记录，bit1 含 VU1 记录）；
  - `codeImageHash64`（`uint64_t`，由 ELF CRC32 + 入口 PC + `PT_LOAD` 布局混合生成，禁止绑定游戏名）；
  - `recordCount`（`uint32_t`）、`recordSize`（`uint32_t`，须严格等于 `sizeof(PgoProfileRecord)`）；
  - `payloadCrc32`（`uint32_t`，覆盖全部记录字节）、`headerCrc32`（`uint32_t`，覆盖头前 44 字节）。
- **校验失败回退**：启动读取依次校验 `magic`、`version`、`headerSize`、`recordSize`、`headerCrc32`、`codeImageHash64`、`payloadCrc32`；任一不符立即整份丢弃并回退冷启动基线，不污染 `hotTable_`。
- **双路喂法（严禁重做已证伪的 `-O1 PGO`）**：
  1. `PS2X_FEEDBACK_PGO_LOAD=1` 时将有效记录播种为 `HotBlockState::Candidate`，跳过冷启动爬坡；
  2. `ExportSymbolOrderFile` 按 `totalCycles` 降序（次键 `hitCount`）导出符号排序文件（`.order`），在常规 `-O2` 链接时喂给 `link.exe /ORDER:@pgo_order.txt` 或 LLD `--symbol-ordering-file=pgo_order.txt`，聚拢热函数以降低 i3-4170 32 KiB L1i 与 3 MiB L3 的 I-Cache/iTLB 抖动。

#### L3 按需重编（默认零 JIT，可选 `PS2X_FEEDBACK_L3_NATIVE=0`）
- **分级口径**：
  - **Tier1（默认，零 JIT）**：后台单线程仅构造不可变 `PromotedArtifact`，绑定到静态预编译的 C++ 特化快路径描述符，不申请可执行内存页。
  - **Tier2（可选，`PS2X_FEEDBACK_L3_NATIVE=1`）**：对高占比热点块生成紧凑 **x86-64-v2** 原生块（仅 `CPUID.7 EBX bit5` 探针通过时启用 AVX2，严禁 AVX-512）；采用严格 **W^X**（`PAGE_READWRITE` 写入 → `PAGE_EXECUTE_READ` + `FlushInstructionCache`），代码池计入 `kMaxPromotedArtifactBytes = 2 MiB`，超限按 LRU 淘汰。
- **守卫与回退**：
  - EE 侧校验 `codeEpoch`、非延迟槽、`EXL==0`、无挂起中断；VU1 侧强制串联 `ShouldDeclineNativeEntry` + `Vu1Mem16KBConcurrencyGuard` + `Vu1QwordUndoLog`。
  - 遇未覆盖指令、冲突或副作用时经 UndoLog 回滚客机寄存器与 16 KiB 数据内存，返回 `false` 交给精确解释器/静态重编译基线重放并计入 `RecordBlockFallback`；达 `maxPromotedFallbacks`（默认 2）降级冷却，达 `maxDemotionsBeforeBlacklist`（默认 3）拉黑。
  - SMC 或 VIF1 覆写代码区触发 `NotifyCodeInvalidated()` 递增 `codeEpoch_`，热路径立即 miss 回退，旧页在安全点转入 `retiredArtifacts_` 延迟释放。
WebChannel 会话已建立并关闭 (SID=5mt66K...kSig)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Helium
会话坐标: conversationId=c_a3257a44f22e25d6 requestId=r_e28d038cc714afe8 responseId=rc_b987e4f81a89bc26
生成遥测: 出 11.1K tok · 解码 283.1 t/s (峰值 443) · 端到端 209.3 t/s · 首字 10.5s · 总 53.0s
