// === 插入位置 1：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp 顶部 include ===
#include "runtime/recomp_selfcheck.h"
#include "ps2_vu1_native_blocks.h"

// === 插入位置 2：VU1Interpreter::reset() 末尾 ===
    m_nativeBlockCache.invalidateAll();

// === 替换位置 3：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (替换 lines 1682-1727 native 入口占位) ===
    const auto &nativeCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (nativeCfg.enabled && m_unit == Unit::VU1 && vuData != nullptr && dataSize >= ps2x::vu1::kVu1DataMemBytes)
    {
        ++m_nativeStats.entryAttempts;

        // 0) 全局熔断器已触发时直接绕过 native，零开销回落精确解释器
        if (ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
        {
            ++m_nativeStats.entryDeclinedByKillSwitch;
        }
        else
        {
            // 1) 入口守卫：任一活跃管线/XGKICK/分支/E-bit/停机标志必须拒绝并留在精确解释器
            ps2x::vu1::Vu1EntryGuardState guardState{};
            guardState.xgkickActive = m_xgkick.active;
            guardState.branchPending = m_state.branchPending;
            guardState.ebit = m_state.ebit;
            guardState.stopRequested = m_stopRequested;
            guardState.haltAfterDelaySlot = m_state.haltAfterDelaySlot;

            if (ps2x::vu1::ShouldDeclineNativeEntry(guardState) || pipelinesPending())
            {
                ++m_nativeStats.entryDeclinedByGuard;
            }
            else if (!m_memConcurrencyGuard.TryEnter(nativeCfg.safety.checkSingleWriter))
            {
                ++m_nativeStats.entryDeclinedByConcurrency;
            }
            else
            {
                // 2) 块级循环：每次迭代均在“管线为空”的干净边界启动，失败时 100% 无损回滚
                while (m_cycle < budgetEnd && !m_stopRequested &&
                       !ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
                {
                    const VU1State stateSnapshot = m_state;
                    const uint64_t cycleSnapshot = m_cycle;
                    const uint32_t workingClipSnapshot = m_workingClip;
                    const bool pendingHaltDSnapshot = m_pendingHaltD;
                    const bool pendingHaltTSnapshot = m_pendingHaltT;

                    m_undoLog.BeginRun(ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock);
                    const bool ok = tryExecuteNativeBlock(
                        vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd, m_undoLog);

                    if (!ok || nativeCfg.safety.forceFallbackReplay)
                    {
                        // 3) 逆序回滚 16KB 数据区 + 恢复完整寄存器/标志/停机状态 + 清空本块残留管线
                        (void)m_undoLog.RollbackAndReturnFalse(vuData);
                        m_state = stateSnapshot;
                        m_cycle = cycleSnapshot;
                        m_workingClip = workingClipSnapshot;
                        m_pendingHaltD = pendingHaltDSnapshot;
                        m_pendingHaltT = pendingHaltTSnapshot;
                        clearPendingPipelines(); // 入口保证块前管线为空，回滚清空即精确复原
                        ++m_nativeStats.rollbacksTriggered;
                        if (ok && nativeCfg.safety.forceFallbackReplay)
                            ++m_nativeStats.forceReplayRollbacks;
                        break; // 无缝落入下方原 1701 行精确解释器循环
                    }

                    // 4) 块提交：清空 UndoLog 并提交已就绪管线
                    m_undoLog.Commit();
                    ++m_nativeStats.blocksCommitted;
                    commitReadyPipelines();

                    // 若块末进入 XGKICK/分支/E-D-T 停机或仍存在未结清管线，交还精确解释器推进
                    if (m_xgkick.active || m_state.branchPending || m_state.ebit ||
                        m_state.haltAfterDelaySlot || m_pendingHaltD || m_pendingHaltT ||
                        pipelinesPending())
                    {
                        break;
                    }
                }
                m_memConcurrencyGuard.Leave(nativeCfg.safety.checkSingleWriter);
            }
        }
    }

    // 原 1701 行精确解释器循环保持零改动：
    // while (m_cycle < budgetEnd && !m_stopRequested) { ... }

// === 插入位置 4：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp 文件末尾 ===
bool VU1Interpreter::compileNativeBlockAtPc(uint8_t *vuCode,
                                            uint32_t codeSize,
                                            PS2Memory *memory,
                                            uint32_t startPc,
                                            ps2x::vu1::Vu1NativeTier targetTier,
                                            ps2x::vu1::Vu1CompiledBlock &outBlock)
{
    using namespace ps2x::vu1;

    outBlock = Vu1CompiledBlock{};
    outBlock.startPc = startPc;
    outBlock.codeGeneration = m_cachedCodeGeneration;
    outBlock.compiledTier = targetTier;

    std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> pairFlags{};
    const uint32_t addrMask = microAddressMask();
    uint32_t pc = startPc & addrMask;
    uint32_t accumulatedCycles = 0u;
    bool pendingBranchDelaySlot = false;

    for (uint32_t idx = 0u; idx < Vu1CompiledBlock::kMaxPairsPerBlock; ++idx)
    {
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, pc);

        // 遇 reserved、XGKICK、FDIV/EFU 长管线或 vi 延迟分支读，截断或拒绝
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved ||
            decoded.lowerUsage.pipeline == PipelineXgkick ||
            decoded.lowerUsage.waitQ || decoded.lowerUsage.waitP ||
            decoded.lowerUsage.pipeline == PipelineFdiv ||
            decoded.lowerUsage.pipeline == PipelineEfu ||
            decoded.lowerUsage.delaysNextBranchRead)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
                return false;
            }
            break;
        }

        const bool hasRwHazard =
            (decoded.suppressedLowerVf != 0u &&
             (vfReadLanes(decoded.lowerUsage, decoded.suppressedLowerVf) != 0u ||
              vfReadLanes(decoded.upperUsage, decoded.suppressedLowerVf) != 0u));

        Vu1LowerStoreKind storeKind = Vu1LowerStoreKind::None;
        Vu1PairFlags pf = BuildPairFlagsFromRaw(
            decoded.upper,
            decoded.lower,
            decoded.iBit,
            decoded.eBit,
            decoded.dBit,
            decoded.tBit,
            decoded.upperUsage.writesClip,
            hasRwHazard,
            storeKind);

        if (pf.isBranch && targetTier != Vu1NativeTier::O4)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
                return false;
            }
            break;
        }

        Vu1CompiledPairDesc &desc = outBlock.pairs[idx];
        desc.pc = pc;
        desc.lower = decoded.lower;
        desc.upper = decoded.upper;
        desc.upperDstVf = decoded.upperUsage.vfWrite.reg;
        desc.upperDestMask4 = decoded.upperUsage.vfWrite.lanes;
        desc.lowerDstVf = decoded.lowerUsage.vfWrite.reg;
        desc.effectiveLowerVfMask4 = ComputeLowerVfWriteMaskAfterUpper(
            desc.upperDstVf, desc.upperDestMask4, desc.lowerDstVf, decoded.lowerUsage.vfWrite.lanes);
        desc.storeKind = storeKind;
        desc.iBit = decoded.iBit;
        desc.eBit = decoded.eBit;
        desc.dBit = decoded.dBit;
        desc.tBit = decoded.tBit;
        desc.isBranch = pf.isBranch;
        desc.staticStallCycles = 0u;

        pairFlags[idx] = pf;
        outBlock.pairCount = idx + 1u;
        accumulatedCycles += 1u + desc.staticStallCycles;

        pc = (pc + 8u) & addrMask;

        if (pendingBranchDelaySlot)
        {
            outBlock.endsWithBranch = true;
            break;
        }
        if (pf.isBranch)
        {
            pendingBranchDelaySlot = true;
            continue;
        }
        if (decoded.eBit || decoded.dBit || decoded.tBit)
        {
            break;
        }
    }

    // 截断未闭合的尾分支
    if (pendingBranchDelaySlot && !outBlock.endsWithBranch)
    {
        if (outBlock.pairCount <= 1u)
        {
            outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
            return false;
        }
        --outBlock.pairCount;
        --accumulatedCycles;
    }

    outBlock.reqCleanLaneMask = 0ull;
    outBlock.knownCleanLaneMask = ~0ull;
    outBlock.rejectReason = ValidateBlockPairsForTier(outBlock, pairFlags, targetTier);
    if (outBlock.rejectReason != Vu1TranslateRejectReason::Supported)
    {
        ++m_nativeStats.blocksRejected;
        return false;
    }

    outBlock.totalCycles = accumulatedCycles;
    outBlock.valid = true;
    ++m_nativeStats.blocksCompiled;
    return true;
}

bool VU1Interpreter::tryExecuteNativeBlock(uint8_t *vuCode,
                                           uint32_t codeSize,
                                           uint8_t *vuData,
                                           uint32_t dataSize,
                                           GS &gs,
                                           PS2Memory *memory,
                                           uint64_t budgetEnd,
                                           ps2x::vu1::Vu1QwordUndoLog &undoLog)
{
    using namespace ps2x::vu1;

    const auto &cfg = GetVu1NativeConfigOnce();
    const uint32_t addrMask = microAddressMask();
    const uint32_t startPc = m_state.pc & addrMask;

    Vu1CompiledBlock *block = m_nativeBlockCache.lookup(startPc, m_cachedCodeGeneration, cfg.tier);
    if (block == nullptr)
    {
        Vu1CompiledBlock &slot = m_nativeBlockCache.allocateSlot(startPc);
        if (!compileNativeBlockAtPc(vuCode, codeSize, memory, startPc, cfg.tier, slot))
        {
            return false;
        }
        block = &slot;
    }

    if (m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    for (uint32_t idx = 0u; idx < block->pairCount; ++idx)
    {
        const Vu1CompiledPairDesc &desc = block->pairs[idx];
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, desc.pc);

        const uint64_t readyCycle = calculatePairReadyCycle(decoded);
        if (readyCycle > m_cycle)
        {
            if (cfg.tier == Vu1NativeTier::O1)
            {
                if (readyCycle >= budgetEnd)
                    return false;
                advanceTo(readyCycle);
            }
            else
            {
                // O2/O4 遇未预期动态停顿立即返回 false，交外层完整回滚并退回精确解释器
                return false;
            }
        }

        // 精确计算 SQ/ISW/SQI/SQD 的目标 qword，写前入 UndoLog；容量满则立刻中止回滚
        if (desc.storeKind != Vu1LowerStoreKind::None)
        {
            const uint32_t qwordIdx =
                ComputeLowerDataStoreQwordIndex(desc.lower, desc.storeKind, m_state);
            if (!undoLog.RecordBeforeWrite(vuData, qwordIdx))
            {
                return false;
            }
        }

        m_currentUpperInstruction = desc.upper;
        execUpper(desc.upper);
        if (desc.iBit)
        {
            std::memcpy(&m_state.i, &desc.lower, sizeof(float));
        }
        else
        {
            execLower(desc.lower, vuData, dataSize, gs, memory, desc.upper);
        }

        markPairWrites(decoded);
        m_cycle += 1u;
        m_state.cycles = m_cycle;
        commitReadyPipelines();

        if (m_state.branchPending)
        {
            if (m_state.branchDelay == 0u)
            {
                m_state.pc = m_state.branchTarget & addrMask;
                m_state.branchPending = false;
            }
            else
            {
                --m_state.branchDelay;
                m_state.pc = (desc.pc + 8u) & addrMask;
            }
        }
        else
        {
            m_state.pc = (desc.pc + 8u) & addrMask;
        }

        if (desc.eBit)
        {
            m_state.ebit = true;
            m_state.haltAfterDelaySlot = true;
            break;
        }
        if (desc.dBit && m_state.dBitEnabled)
        {
            m_pendingHaltD = true;
            break;
        }
        if (desc.tBit && m_state.tBitEnabled)
        {
            m_pendingHaltT = true;
            break;
        }

        ++m_nativeStats.pairsExecutedNative;
    }

    return true;
}