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