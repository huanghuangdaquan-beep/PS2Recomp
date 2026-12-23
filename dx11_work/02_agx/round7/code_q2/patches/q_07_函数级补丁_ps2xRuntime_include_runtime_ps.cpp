// === PATCH TARGET C: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (在文件末尾 namespace 外新增两个成员函数实现) ===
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

        // 遇到 reserved、XGKICK、FDIV/EFU 等待或 vi 延迟分支读，立即截断或拒绝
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
            break; // 在当前对之前截断，形成合法前置块
        }

        // 检测上下校读写冲突（h1 + h2|h3 简化为：同对存在被抑制的下校写且伴随交叉读，或同对读后写冲突）
        const bool hasRwHazard =
            (decoded.suppressedLowerVf != 0u &&
             (vfReadLanes(decoded.lowerUsage, decoded.suppressedLowerVf) != 0u ||
              vfReadLanes(decoded.upperUsage, decoded.suppressedLowerVf) != 0u));

        bool writesDataMem = false;
        Vu1PairFlags pf = BuildPairFlagsFromRaw(
            decoded.upper,
            decoded.lower,
            decoded.iBit,
            decoded.eBit,
            decoded.dBit,
            decoded.tBit,
            decoded.upperUsage.writesClip,
            hasRwHazard,
            writesDataMem);

        // O2 要求纯无分支直线段；若遇到分支则在分支前截断（若首对即分支则拒绝）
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
        // R2-59 同 VF 碰撞：上校优先，下校仅保留不重叠 lane
        desc.effectiveLowerVfMask4 = ComputeLowerVfWriteMaskAfterUpper(
            desc.upperDstVf, desc.upperDestMask4, desc.lowerDstVf, decoded.lowerUsage.vfWrite.lanes);
        desc.iBit = decoded.iBit;
        desc.eBit = decoded.eBit;
        desc.dBit = decoded.dBit;
        desc.tBit = decoded.tBit;
        desc.isBranch = pf.isBranch;
        desc.writesDataMem = writesDataMem;
        desc.staticStallCycles = 0u; // O1/O2 无跨对长停顿；O4 可在此填入静态前推停顿拍数

        pairFlags[idx] = pf;
        outBlock.pairCount = idx + 1u;
        accumulatedCycles += 1u + desc.staticStallCycles;

        pc = (pc + 8u) & addrMask;

        if (pendingBranchDelaySlot)
        {
            outBlock.endsWithBranch = true;
            break; // 倒数第二对为分支、当前对为延迟槽，块结束
        }
        if (pf.isBranch)
        {
            pendingBranchDelaySlot = true;
            continue;
        }
        // E-bit / D-bit / T-bit 触发后必须交还精确解释器处理停机与延迟槽
        if (decoded.eBit || decoded.dBit || decoded.tBit)
        {
            break;
        }
    }

    // 若块以未闭合的分支结束（缺少延迟槽），截断掉最后一条分支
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

    // 统一结构守卫验证（R2-52 / E.12）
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
            return false; // 静态结构不支持，回退精确解释器
        }
        block = &slot;
    }

    // 周期预算不足以容纳整个块时，拒绝并交还精确解释器按单拍收尾
    if (m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    // 逐对执行预编译块：复用精确语义实现，确保 FMAC sticky/MAC/CLIP/I/VF00 零偏差
    for (uint32_t idx = 0u; idx < block->pairCount; ++idx)
    {
        const Vu1CompiledPairDesc &desc = block->pairs[idx];
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, desc.pc);

        // 若运行期检测到实际管线存在动态停顿（例如前序未清零的写延迟），立即中止并由外层 UndoLog 回滚
        const uint64_t readyCycle = calculatePairReadyCycle(decoded);
        if (readyCycle > m_cycle)
        {
            if (cfg.tier == Vu1NativeTier::O1)
            {
                // O1 允许推进到 readyCycle（仍在预算内），保持与解释器逐拍一致
                if (readyCycle >= budgetEnd)
                    return false;
                advanceTo(readyCycle);
            }
            else
            {
                // O2/O4 发现未预期的动态停顿，立刻触发回滚退回精确解释器
                return false;
            }
        }

        // 若当前对可能写 16KB 数据区，提前把受影响地址的原始 qword 记入 UndoLog
        if (desc.writesDataMem)
        {
            const uint8_t isReg = VIS(desc.lower);
            const int16_t imm11 = IMM11(desc.lower);
            const uint32_t qwordIdx = static_cast<uint32_t>(m_state.vi[isReg] + imm11) & (kVu1DataMemQwords - 1u);
            undoLog.RecordBeforeWrite(vuData, qwordIdx);
        }

        // 设置当前指令上下文并执行上/下校（保留完整 FMAC sticky/CLIP/I/分支语义）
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

        // 推进管线写记账与周期（块内避免多余外部调度分支）
        markPairWrites(decoded);
        m_cycle += 1u;
        m_state.cycles = m_cycle;
        commitReadyPipelines();

        // 推进 PC（处理分支延迟槽）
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

        // E/D/T 位严格置位并结束当前块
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