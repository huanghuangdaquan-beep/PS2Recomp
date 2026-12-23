// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 4] 替换 decodeInstructionPair / getDecodedInstructionPairForPc / run（O1 懒解码引用缓存 + R2-59 按 lane 合并）

VU1Interpreter::DecodedInstructionPair VU1Interpreter::decodeInstructionPair(const uint8_t *vuCode, uint32_t pc) const
{
    DecodedInstructionPair decoded;
    std::memcpy(&decoded.lower, vuCode + pc, sizeof(decoded.lower));
    std::memcpy(&decoded.upper, vuCode + pc + sizeof(decoded.lower), sizeof(decoded.upper));
    decoded.iBit = (decoded.upper & 0x80000000u) != 0u;
    decoded.eBit = (decoded.upper & 0x40000000u) != 0u;
    decoded.mBit = (decoded.upper & 0x20000000u) != 0u;
    decoded.dBit = (decoded.upper & 0x10000000u) != 0u;
    decoded.tBit = (decoded.upper & 0x08000000u) != 0u;
    decoded.upperUsage = decodeUpperUsage(decoded.upper);
    if (!decoded.iBit)
        decoded.lowerUsage = decodeLowerUsage(decoded.lower);

    // O1/O3：解码期预计算唯一写入 VI 编号
    const uint16_t viWriteMask = static_cast<uint16_t>(decoded.lowerUsage.viWrite & ~1u);
    if (viWriteMask != 0u)
        decoded.lowerUsage.viWriteReg = static_cast<uint8_t>(std::countr_zero(viWriteMask));

    // R2-59 精确规则：同周期 Upper/Lower 写同一 VF 时仅抑制重叠 lane，保留非重叠 lane
    const uint8_t upperWriteReg = decoded.upperUsage.vfWrite.reg;
    const uint8_t lowerWriteReg = decoded.lowerUsage.vfWrite.reg;
    decoded.lowerEffectiveVfLanes = ps2x::vu1::ComputeLowerVfWriteMaskAfterUpper(
        upperWriteReg,
        decoded.upperUsage.vfWrite.lanes,
        lowerWriteReg,
        decoded.lowerUsage.vfWrite.lanes);

    if (upperWriteReg != 0u &&
        (vfReadLanes(decoded.lowerUsage, upperWriteReg) != 0u || lowerWriteReg == upperWriteReg))
    {
        decoded.upperVfShadowReg = upperWriteReg;
        if (lowerWriteReg == upperWriteReg && decoded.lowerEffectiveVfLanes == 0u)
            decoded.suppressedLowerVf = upperWriteReg;
    }
    return decoded;
}

const VU1Interpreter::DecodedInstructionPair &VU1Interpreter::getDecodedInstructionPairForPc(
    const uint8_t *vuCode, uint32_t codeSize, PS2Memory *memory, uint32_t pc,
    DecodedInstructionPair &scratch)
{
    if ((pc & 7u) != 0u)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const bool trackedVuCode = memory != nullptr &&
                               ((m_unit == Unit::VU1 && vuCode == memory->getVU1Code()) ||
                                (m_unit == Unit::VU0 && vuCode == memory->getVU0Code()));
    if (!trackedVuCode)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const uint32_t pairIndex = pc / 8u;
    if (pairIndex >= kMaxDecodedPairs)
    {
        scratch = decodeInstructionPair(vuCode, pc);
        return scratch;
    }

    const uint64_t generation = m_unit == Unit::VU1 ? memory->getVU1CodeGeneration() : memory->getVU0CodeGeneration();
    const bool cacheMiss = !m_decodedCodeCacheValid ||
                           m_cachedVuCode != vuCode ||
                           m_cachedMemory != memory ||
                           m_cachedCodeSize != codeSize ||
                           m_cachedCodeGeneration != generation;

    if (GetVu1OptConfigOnce().optSched)
    {
        // O1：按 PC 懒解码 + epoch 戳失效，避免每次 VIF 上传微程序全量预解码 2048 对
        if (cacheMiss)
        {
            ++m_decodedCacheEpoch;
            if (m_decodedCacheEpoch == 0u)
            {
                m_decodedPairStamp.fill(0u);
                m_decodedCacheEpoch = 1u;
            }
            m_cachedVuCode = vuCode;
            m_cachedMemory = memory;
            m_cachedCodeSize = codeSize;
            m_cachedCodeGeneration = generation;
            m_decodedCodeCacheValid = true;
        }
        if (m_decodedPairStamp[pairIndex] != m_decodedCacheEpoch)
        {
            m_decodedCodeCache[pairIndex] = decodeInstructionPair(vuCode, pc);
            m_decodedPairStamp[pairIndex] = m_decodedCacheEpoch;
        }
        return m_decodedCodeCache[pairIndex];
    }

    if (cacheMiss)
        rebuildDecodedCodeCache(vuCode, codeSize, memory, generation);
    return m_decodedCodeCache[pairIndex];
}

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
    const bool optSched = GetVu1OptConfigOnce().optSched;
    bool programEnded = false;

    if (IsVu1NativeEntryEnabledOnce() && m_unit == Unit::VU1 && !pipelinesPending())
    {
        const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
            m_xgkick.active,
            m_state.branchPending,
            m_state.ebit,
            m_stopRequested,
            m_state.haltAfterDelaySlot);
        const ps2x::vu1::Vu1SafetyDebugConfig &debugCfg = GetVu1SafetyDebugConfigOnce();
        (void)debugCfg;
        if (!ps2x::vu1::ShouldDeclineNativeEntry(guardState))
        {
            // 待 native 块落地后绑定 concurrencyGuard + undoLog 回滚闭环
        }
    }

    // O2：循环前先提交一次就绪管线；开启 optSched 时循环体末尾 advanceOneCycle() 已负责提交，不再每周期重复调用
    if (optSched)
        commitReadyPipelines();
    DecodedInstructionPair scratchPair{};

    while (m_cycle < budgetEnd && !m_stopRequested)
    {
        if (!optSched)
            commitReadyPipelines();
        if (m_state.pc + 8u > codeSize)
            break;

        const DecodedInstructionPair &decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, m_state.pc, scratchPair);
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved)
        {
            reportReservedInstruction(decoded.upperUsage.reserved, decoded.upperUsage.reserved ? decoded.upper : decoded.lower);
            break;
        }

        uint64_t readyCycle = calculatePairReadyCycle(decoded);
        while (readyCycle > m_cycle)
        {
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

        const uint8_t writtenVi = decoded.lowerUsage.viWriteReg;
        const int32_t oldVi = writtenVi != 0u ? m_state.vi[writtenVi] : 0;

        const VfAccess upperWrite = decoded.upperUsage.vfWrite;
        const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
        const bool hasUpperWrite = upperWrite.reg != 0u;
        const bool hasLowerWrite = lowerWrite.reg != 0u && decoded.lowerEffectiveVfLanes != 0u;
        const bool sameVfWrite = hasUpperWrite && hasLowerWrite && (lowerWrite.reg == upperWrite.reg);
        const bool hasDistinctLowerWrite = hasLowerWrite && !sameVfWrite;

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
            // 恢复旧值供同周期 Lower 读取
            std::memcpy(m_state.vf[decoded.upperVfShadowReg], oldVf, sizeof(oldVf));
            execLower(decoded.lower, vuData, dataSize, gs, memory, decoded.upper);
            if (sameVfWrite)
            {
                // R2-59：保留 Lower 写入的非冲突 lane，重叠 lane 由 Upper 胜出
                std::memcpy(newLowerVf, m_state.vf[decoded.upperVfShadowReg], sizeof(newLowerVf));
            }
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
            const uint32_t latency =
                decoded.upperUsage.vfLatency != 0u
                    ? decoded.upperUsage.vfLatency
                    : decoded.upperUsage.latency;
            queueVfWrite(upperWrite.reg, upperWrite.lanes, newUpperVf, latency);
        }
        if (sameVfWrite)
        {
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, decoded.lowerEffectiveVfLanes, newLowerVf, latency);
        }
        else if (hasDistinctLowerWrite)
        {
            std::memcpy(newLowerVf, m_state.vf[lowerWrite.reg], sizeof(newLowerVf));
            std::memcpy(m_state.vf[lowerWrite.reg], oldLowerVf, sizeof(oldLowerVf));
            const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                         ? decoded.lowerUsage.vfLatency
                                         : decoded.lowerUsage.latency;
            queueVfWrite(lowerWrite.reg, decoded.lowerEffectiveVfLanes, newLowerVf, latency);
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
    if (useVuRounding && previousRoundingMode != -1)
        std::fesetround(previousRoundingMode);
}