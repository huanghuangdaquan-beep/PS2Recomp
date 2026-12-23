struct VU1Interpreter::NativeState
{
    static constexpr uint32_t kMaxUnexpectedNativeRollbacks = 8u;

    ps2x::vu1::Vu1CompiledBlockCache m_nativeBlockCache{};
    ps2x::vu1::Vu1QwordUndoLog m_undoLog{}; // 仅用 HEAD BeginRun() / RollbackAndReturnFalse(vuData)
    ps2x::vu1::Vu1NativeRunStats m_nativeStats{};
    std::atomic<bool> m_nativeInFlight{false};
    uint32_t m_unexpectedRollbacks = 0u;
    bool m_nativeStickyDisabled = false;

    static bool isLowerFlagOrSpecialOp(const DecodedInstructionPair &decoded) noexcept
    {
        if (decoded.iBit)
        {
            return false;
        }
        const uint8_t opHi = static_cast<uint8_t>((decoded.lower >> 25u) & 0x7Fu);
        // 0x10..0x17 与 0x1C 为 FMAC/CLIP/Status 标志读写指令，依赖 4 拍精确标志管线
        if ((opHi >= 0x10u && opHi <= 0x17u) || opHi == 0x1Cu)
        {
            return true;
        }
        return decoded.lowerUsage.readsClip || decoded.lowerUsage.writesClip ||
               decoded.upperUsage.writesClip || decoded.lowerUsage.waitQ || decoded.lowerUsage.waitP;
    }

    static const ps2x::vu1::Vu1CompiledBlock *compileOrLookupBlock(
        VU1Interpreter &self,
        const uint8_t *vuCode,
        uint32_t codeSize,
        PS2Memory *memory,
        uint32_t startPc,
        uint64_t codeGen,
        const ps2x::vu1::Vu1NativeConfig &cfg) noexcept
    {
        NativeState &ns = *self.m_native;
        if (auto *hit = ns.m_nativeBlockCache.lookup(startPc, codeGen, cfg.tier); hit != nullptr)
        {
            return hit;
        }

        ps2x::vu1::Vu1CompiledBlock &block = ns.m_nativeBlockCache.allocateSlot(startPc);
        block.codeGeneration = codeGen;
        block.compiledTier = cfg.tier;

        std::array<ps2x::vu1::Vu1PairFlags, ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock> pairFlags{};
        std::array<uint32_t, 32> vfWriteCycle{};
        std::array<uint32_t, 16> viWriteCycle{};
        uint32_t accWriteCycle = 0u;
        bool seenStoreInBlock = false;

        uint32_t pc = startPc;
        uint32_t count = 0u;
        while (count < ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock && pc + 8u <= codeSize)
        {
            const DecodedInstructionPair decoded = self.getDecodedInstructionPairForPc(vuCode, codeSize, memory, pc);
            // 守卫截断：保留指令、E/D/T 停机位、上下校 VF 冲突、分支、FDIV/EFU/XGKICK、标志读写一律交解释器
            if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved ||
                decoded.eBit || decoded.dBit || decoded.tBit ||
                decoded.upperVfShadowReg != 0u || decoded.suppressedLowerVf != 0u ||
                decoded.lowerUsage.pipeline == PipelineBranch ||
                decoded.lowerUsage.pipeline == PipelineFdiv ||
                decoded.lowerUsage.pipeline == PipelineEfu ||
                decoded.lowerUsage.pipeline == PipelineXgkick ||
                isLowerFlagOrSpecialOp(decoded))
            {
                break;
            }

            const uint32_t curPairCycle = count + 1u;
            bool hasHazard = false;
            const InstructionUsage *usages[2] = {&decoded.upperUsage, &decoded.lowerUsage};
            for (const InstructionUsage *u : usages)
            {
                // 4 拍 FMAC/LSU 冒险检测（RAW / WAW），确保不跳过硬件延迟语义
                for (uint32_t r = 0u; r < u->vfReadCount; ++r)
                {
                    const uint8_t reg = u->vfRead[r].reg;
                    if (reg != 0u && vfWriteCycle[reg] != 0u && (curPairCycle - vfWriteCycle[reg]) < kFmacLatency)
                        hasHazard = true;
                }
                if (u->vfWrite.reg != 0u && vfWriteCycle[u->vfWrite.reg] != 0u &&
                    (curPairCycle - vfWriteCycle[u->vfWrite.reg]) < kFmacLatency)
                    hasHazard = true;
                if (u->viRead != 0u)
                {
                    for (uint32_t vi = 1u; vi < 16u; ++vi)
                    {
                        if ((u->viRead & (1u << vi)) != 0u && viWriteCycle[vi] != 0u &&
                            (curPairCycle - viWriteCycle[vi]) < kFmacLatency)
                            hasHazard = true;
                    }
                }
                if (u->accRead != 0u && accWriteCycle != 0u && (curPairCycle - accWriteCycle) < kAccForwardLatency)
                    hasHazard = true;
            }

            const ps2x::vu1::Vu1LowerStoreDesc storeDesc =
                ps2x::vu1::DecodeVu1LowerStoreOp(decoded.lower, decoded.iBit);
            const bool isStore = (storeDesc.kind != ps2x::vu1::Vu1LowerStoreKind::None);
            if (seenStoreInBlock && decoded.lowerUsage.pipeline == PipelineLsu && !isStore)
            {
                hasHazard = true; // 写后读内存别名保守截断，交精确解释器
            }
            if (hasHazard)
            {
                break;
            }

            bool writesDataMem = false;
            pairFlags[count] = ps2x::vu1::BuildPairFlagsFromRaw(
                decoded.upper, decoded.lower, decoded.iBit, decoded.eBit,
                decoded.dBit, decoded.tBit, decoded.upperUsage.writesClip, false, writesDataMem);

            ps2x::vu1::Vu1CompiledPairDesc &dst = block.pairs[count];
            dst.pc = pc;
            dst.lower = decoded.lower;
            dst.upper = decoded.upper;
            dst.upperDstVf = decoded.upperUsage.vfWrite.reg;
            dst.upperDestMask4 = ps2x::vu1::VuDestFieldToLaneMask(decoded.upperUsage.vfWrite.lanes);
            dst.lowerDstVf = decoded.lowerUsage.vfWrite.reg;
            dst.effectiveLowerVfMask4 = ps2x::vu1::VuDestFieldToLaneMask(decoded.lowerUsage.vfWrite.lanes);
            dst.staticStallCycles = 0u;
            dst.iBit = decoded.iBit;
            dst.eBit = decoded.eBit;
            dst.dBit = decoded.dBit;
            dst.tBit = decoded.tBit;
            dst.isBranch = false;
            dst.writesDataMem = writesDataMem;
            dst.storeDesc = storeDesc;

            if (decoded.upperUsage.vfWrite.reg != 0u)
                vfWriteCycle[decoded.upperUsage.vfWrite.reg] = curPairCycle;
            if (decoded.lowerUsage.vfWrite.reg != 0u)
                vfWriteCycle[decoded.lowerUsage.vfWrite.reg] = curPairCycle;
            for (uint32_t vi = 1u; vi < 16u; ++vi)
            {
                if ((decoded.lowerUsage.viWrite & (1u << vi)) != 0u)
                    viWriteCycle[vi] = curPairCycle;
            }
            if (decoded.upperUsage.accWrite != 0u)
                accWriteCycle = curPairCycle;
            if (isStore)
                seenStoreInBlock = true;

            ++count;
            pc = (pc + 8u) & self.microAddressMask();
            if (pc == startPc)
                break;
        }

        block.pairCount = count;
        block.totalCycles = count;
        block.endsWithBranch = false;

        if (count < 2u)
        {
            block.rejectReason = ps2x::vu1::Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
            block.valid = false;
            ++ns.m_nativeStats.blocksRejected;
            return nullptr;
        }

        const auto reject = ps2x::vu1::ValidateBlockPairsForTier(block, pairFlags, cfg.tier);
        block.rejectReason = reject;
        if (reject != ps2x::vu1::Vu1TranslateRejectReason::Supported)
        {
            block.valid = false;
            ++ns.m_nativeStats.blocksRejected;
            return nullptr;
        }

        block.valid = true;
        ++ns.m_nativeStats.blocksCompiled;
        return &block;
    }

    // 单对执行桥接：所有 16KB 数据写必须经 WriteVu1DataQwordWithUndo 落盘，严禁绕过 UndoLog
    static bool ExecuteCompiledPairBridge(VU1State &state,
                                          uint8_t *vuData,
                                          uint32_t dataSize,
                                          const ps2x::vu1::Vu1CompiledPairDesc &pair,
                                          ps2x::vu1::Vu1QwordUndoLog &undoLog,
                                          void *userCtx)
    {
        auto *self = static_cast<VU1Interpreter *>(userCtx);
        if (self == nullptr || vuData == nullptr || dataSize < ps2x::vu1::kVu1DataMemBytes)
        {
            return false;
        }

        self->m_currentUpperInstruction = pair.upper;
        self->execUpper(pair.upper);
        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;

        if (pair.iBit)
        {
            float immediate = 0.0f;
            std::memcpy(&immediate, &pair.lower, sizeof(immediate));
            state.i = self->normalizeOperand(immediate);
        }
        else if (pair.writesDataMem && pair.storeDesc.kind != ps2x::vu1::Vu1LowerStoreKind::None)
        {
            const uint32_t qwordIdx =
                ps2x::vu1::ComputeAndApplyLowerStoreQwordIndex(state, pair.storeDesc);
            if (pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Sqi ||
                pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Sqd)
            {
                // 与精确解释器 int16_t 符号扩展口径位级对齐
                const uint8_t reg = pair.storeDesc.baseViReg;
                if (reg != 0u && reg < 16u)
                {
                    state.vi[reg] = static_cast<int16_t>(state.vi[reg] & 0xFFFFu);
                }
            }

            uint32_t words[4]{};
            if (pair.storeDesc.kind == ps2x::vu1::Vu1LowerStoreKind::Isw)
            {
                const uint32_t viWord = static_cast<uint32_t>(
                    static_cast<uint16_t>(state.vi[pair.storeDesc.srcReg & 0xFu] & 0xFFFFu));
                words[0] = viWord;
                words[1] = viWord;
                words[2] = viWord;
                words[3] = viWord;
            }
            else
            {
                std::memcpy(words, state.vf[pair.storeDesc.srcReg & 0x1Fu], sizeof(words));
            }
            ps2x::vu1::WriteVu1DataQwordWithUndo(
                vuData, dataSize, qwordIdx, words, pair.storeDesc.laneMask4, undoLog);
        }
        else
        {
            self->execLower(pair.lower, vuData, dataSize, *self->m_activeGs, self->m_activeMemory, pair.upper);
        }

        state.vf[0][0] = 0.0f;
        state.vf[0][1] = 0.0f;
        state.vf[0][2] = 0.0f;
        state.vf[0][3] = 1.0f;
        state.vi[0] = 0;

        if (self->m_stopRequested)
        {
            return false;
        }

        // 推进单拍并提交到期 FMAC 标志，防止 m_flagPipeline[8] 溢出
        state.pc = (pair.pc + 8u) & self->microAddressMask();
        ++self->m_cycle;
        state.cycles = self->m_cycle;
        self->commitReadyPipelines();
        return true;
    }
};

VU1Interpreter::~VU1Interpreter() = default;

const ps2x::vu1::Vu1NativeRunStats *VU1Interpreter::nativeStats() const noexcept
{
    return m_native ? &m_native->m_nativeStats : nullptr;
}

VU1Interpreter::NativeState &VU1Interpreter::ensureNativeState()
{
    if (!m_native)
    {
        m_native = std::make_unique<NativeState>();
    }
    return *m_native;
}

bool VU1Interpreter::hasPendingFmacOrDivOrEfuPipeline() const noexcept
{
    if (m_fdiv.valid)
        return true;
    for (const ScalarPipelineEntry &entry : m_efu)
        if (entry.valid)
            return true;
    for (const FlagPipelineEntry &entry : m_flagPipeline)
        if (entry.valid)
            return true;
    for (const PendingStore &store : m_storePipeline)
        if (store.valid)
            return true;
    for (const PendingVfWrite &write : m_vfWritePipeline)
        if (write.valid)
            return true;
    for (const PendingViWrite &write : m_viWritePipeline)
        if (write.valid)
            return true;
    for (const PendingAccWrite &write : m_accWritePipeline)
        if (write.valid)
            return true;
    return false;
}

bool VU1Interpreter::hasPendingXgkick() const noexcept
{
    return m_xgkick.active;
}

bool VU1Interpreter::tryExecuteNativeBlock(uint8_t *vuCode,
                                           uint32_t codeSize,
                                           uint8_t *vuData,
                                           uint32_t dataSize,
                                           GS &gs,
                                           PS2Memory *memory,
                                           uint64_t budgetEnd)
{
    (void)gs;
    const auto &cfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (!cfg.enabled || m_unit != Unit::VU1)
    {
        return false;
    }
    if (!ps2x::runtime::GetGlobalRecompGate().isVu1FastPathAllowed())
    {
        return false;
    }

    NativeState &ns = ensureNativeState();
    if (ns.m_nativeStickyDisabled)
    {
        return false;
    }

    const bool hasActivePipe = hasPendingFmacOrDivOrEfuPipeline() || hasPendingXgkick();
    if (hasActivePipe || vuCode == nullptr || vuData == nullptr ||
        dataSize < ps2x::vu1::kVu1DataMemBytes || (m_state.pc & 7u) != 0u)
    {
        return false;
    }

    const ps2x::vu1::Vu1EntryGuardState guardState = BuildVu1EntryGuardState(
        m_xgkick.active, m_state.branchPending, m_state.ebit,
        m_stopRequested, m_state.haltAfterDelaySlot);
    if (ps2x::vu1::ShouldDeclineNativeEntry(guardState))
    {
        ++ns.m_nativeStats.entryDeclinedByGuard;
        return false;
    }

    const uint64_t codeGen = memory != nullptr ? memory->getVU1CodeGeneration() : 0ull;
    if (codeGen != m_microCodeGeneration)
    {
        m_microCodeGeneration = codeGen;
        ns.m_nativeBlockCache.invalidateAll();
    }

    const ps2x::vu1::Vu1CompiledBlock *block =
        NativeState::compileOrLookupBlock(*this, vuCode, codeSize, memory, m_state.pc, codeGen, cfg);
    if (block == nullptr || !block->valid || m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    const uint64_t entryCycle = m_cycle;
    // 内部严格调用 undoLog.BeginRun() 与 undoLog.RollbackAndReturnFalse(vuData)
    const ps2x::vu1::Vu1BlockExecOutcome outcome = ps2x::vu1::ExecuteVu1NativeBlockWithUndo(
        m_state,
        vuData,
        dataSize,
        *block,
        cfg,
        hasActivePipe,
        ns.m_nativeInFlight,
        ns.m_undoLog,
        ns.m_nativeStats,
        &NativeState::ExecuteCompiledPairBridge,
        this);

    if (outcome == ps2x::vu1::Vu1BlockExecOutcome::Committed)
    {
        // 同步末尾最多 4 对写寄存器的就绪周期，保证块边界交还精确解释器无周期漂移
        const uint32_t tailStart = block->pairCount > kFmacLatency ? (block->pairCount - kFmacLatency) : 0u;
        for (uint32_t i = tailStart; i < block->pairCount; ++i)
        {
            const DecodedInstructionPair decoded =
                getDecodedInstructionPairForPc(vuCode, codeSize, memory, block->pairs[i].pc);
            const uint64_t savedCycle = m_cycle;
            m_cycle = entryCycle + i;
            markPairWrites(decoded);
            m_cycle = savedCycle;
        }
        return true;
    }

    if (outcome == ps2x::vu1::Vu1BlockExecOutcome::RolledBackFallback)
    {
        // 16KB 数据区与 VU1State 已由 ExecuteVu1NativeBlockWithUndo 无损还原，此处同步还原时钟与管线
        m_cycle = entryCycle;
        m_state.cycles = entryCycle;
        resetScheduler();
        if (!cfg.safety.forceFallbackReplay)
        {
            ++ns.m_unexpectedRollbacks;
            if (ns.m_unexpectedRollbacks >= NativeState::kMaxUnexpectedNativeRollbacks)
            {
                // 粘性硬熔断：连续非预期回滚超阈值，进程剩余期间永久回退精确解释器
                ns.m_nativeStickyDisabled = true;
                ps2x::runtime::GetGlobalRecompGate().tripVu1FastPath();
            }
        }
    }
    return false;
}