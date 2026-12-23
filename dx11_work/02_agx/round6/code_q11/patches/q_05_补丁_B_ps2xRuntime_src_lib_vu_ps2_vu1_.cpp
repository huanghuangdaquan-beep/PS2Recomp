// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 3] 管线入队、O2 活跃位掩码提交、O3 位扫描调度（PS2X_VU1_OPT_SCHED=0 时走旧线性扫描路径，零改动）

void VU1Interpreter::updateFmacFlags(const uint8_t laneFlags[4], uint8_t dest,
                                     uint32_t extraSticky)
{
    if (dest == 0u)
        return;

    uint32_t mac = 0u;
    uint32_t status = 0u;
    for (uint32_t component = 0; component < 4u; ++component)
    {
        const uint8_t lane = laneForComponent(component);
        if ((dest & lane) == 0u)
            continue;

        const uint32_t flags = laneFlags[component];
        if ((flags & 0x1u) != 0u)
            mac |= lane;
        if ((flags & 0x2u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 4;
        if ((flags & 0x4u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 8;
        if ((flags & 0x8u) != 0u)
            mac |= static_cast<uint32_t>(lane) << 12;
        status |= flags;
    }

    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFFFu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.mac = mac;
    entry.status = status;
    entry.extraSticky = extraSticky;
    entry.writesMac = true;
    entry.writesStatus = true;
}

void VU1Interpreter::queueFsset(uint16_t immediate)
{
    // PS2 规范：FSSET 仅覆写 sticky 位（bits 11..6），同周期 Upper FMAC 的当前 Z/S/U/O（bits 3..0）仍应保留。
    uint8_t active = m_flagActiveMask;
    while (active != 0u)
    {
        const uint32_t idx = static_cast<uint32_t>(std::countr_zero(active));
        active &= static_cast<uint8_t>(active - 1u);
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.extraSticky = 0u;
    }

    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFEu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.status = static_cast<uint32_t>(immediate) & 0xFC0u;
    entry.writesSticky = true;
}

void VU1Interpreter::queueClip(uint32_t clip)
{
    m_workingClip = ((m_workingClip << 6) | (clip & 0x3Fu)) & 0xFFFFFFu;
    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFFDu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.clip = m_workingClip;
    entry.writesClip = true;
}

void VU1Interpreter::queueFcset(uint32_t clip)
{
    m_workingClip = clip & 0xFFFFFFu;
    uint8_t active = m_flagActiveMask;
    while (active != 0u)
    {
        const uint32_t idx = static_cast<uint32_t>(std::countr_zero(active));
        active &= static_cast<uint8_t>(active - 1u);
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (entry.valid && entry.issueCycle == m_cycle)
            entry.writesClip = false;
    }
    const uint8_t freeMask = static_cast<uint8_t>(~m_flagActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFAu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_flagActiveMask |= static_cast<uint8_t>(1u << slot);
    FlagPipelineEntry &entry = m_flagPipeline[slot];
    entry = {};
    entry.valid = true;
    entry.issueCycle = m_cycle;
    entry.readyCycle = m_cycle + kFmacLatency;
    entry.clip = m_workingClip;
    entry.writesClip = true;
}

void VU1Interpreter::queueP(float value, uint32_t latency)
{
    uint32_t ignoredFlags = 0u;
    value = normalizeResult(value, ignoredFlags);
    const uint8_t freeMask = static_cast<uint8_t>((~m_efuActiveMask) & 0x3u);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF9u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_efuActiveMask |= static_cast<uint8_t>(1u << slot);
    ScalarPipelineEntry &entry = m_efu[slot];
    entry.valid = true;
    entry.readyCycle = m_cycle + latency;
    entry.value = value;
    m_efuResourceReady = m_cycle + (latency > 0u ? latency - 1u : 0u);
}

void VU1Interpreter::queueStore(uint32_t address, const uint32_t words[4], uint8_t laneMask)
{
    const uint8_t freeMask = static_cast<uint8_t>(~m_storeActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFFCu);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_storeActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingStore &store = m_storePipeline[slot];
    store.valid = true;
    store.readyCycle = m_cycle + 1u;
    store.address = address;
    store.laneMask = laneMask;
    std::copy(words, words + 4, store.words.begin());
}

void VU1Interpreter::queueVfWrite(uint8_t reg, uint8_t laneMask,
                                  const float value[4], uint32_t latency)
{
    if (reg == 0u || laneMask == 0u)
        return;
    const uint16_t freeMask = static_cast<uint16_t>(~m_vfWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF7u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_vfWriteActiveMask |= static_cast<uint16_t>(1u << slot);
    PendingVfWrite &write = m_vfWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.reg = reg;
    write.laneMask = laneMask;
    std::copy(value, value + 4, write.value.begin());
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((laneMask & laneForComponent(component)) != 0u)
            m_vfLatestWrite[reg][component] = write.sequence;
    }
}

void VU1Interpreter::queueViWrite(uint8_t reg, int32_t value, uint32_t latency)
{
    if (reg == 0u)
        return;
    const uint8_t freeMask = static_cast<uint8_t>(~m_viWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(false, 0xFFFFFFF6u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_viWriteActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingViWrite &write = m_viWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.reg = reg;
    write.value = value;
    m_viLatestWrite[reg] = write.sequence;
}

void VU1Interpreter::queueAccWrite(uint8_t laneMask, const float value[4], uint32_t latency)
{
    if (laneMask == 0u)
        return;
    const uint8_t freeMask = static_cast<uint8_t>(~m_accWriteActiveMask);
    if (freeMask == 0u)
    {
        reportReservedInstruction(true, 0xFFFFFFF5u);
        return;
    }
    const uint32_t slot = static_cast<uint32_t>(std::countr_zero(freeMask));
    m_accWriteActiveMask |= static_cast<uint8_t>(1u << slot);
    PendingAccWrite &write = m_accWritePipeline[slot];
    write = {};
    write.valid = true;
    write.readyCycle = m_cycle + latency;
    write.sequence = ++m_nextWriteSequence;
    write.laneMask = laneMask;
    std::copy(value, value + 4, write.value.begin());
    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((laneMask & laneForComponent(component)) != 0u)
            m_accLatestWrite[component] = write.sequence;
    }
}

void VU1Interpreter::commitReadyPipelinesFast()
{
    // O2：仅遍历活跃位掩码，空队列 0 次槽位访问；writesSticky 后置提交确保 FSSET 覆写同周期 sticky 位
    if (m_flagActiveMask != 0u)
    {
        uint8_t stickyDeferred = 0u;
        uint8_t mask = m_flagActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            FlagPipelineEntry &entry = m_flagPipeline[idx];
            if (!entry.valid || entry.readyCycle > m_cycle)
                continue;
            if (entry.writesSticky)
            {
                stickyDeferred |= static_cast<uint8_t>(1u << idx);
                continue;
            }
            if (entry.writesMac)
                m_state.mac = entry.mac;
            if (entry.writesStatus)
            {
                const uint32_t current = entry.status & 0xFu;
                m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
            }
            if (entry.writesClip)
                m_state.clip = entry.clip;
            entry = {};
            m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
        while (stickyDeferred != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(stickyDeferred));
            stickyDeferred &= static_cast<uint8_t>(stickyDeferred - 1u);
            FlagPipelineEntry &entry = m_flagPipeline[idx];
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
            entry = {};
            m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_fdiv.valid && m_fdiv.readyCycle <= m_cycle)
    {
        m_state.q = m_fdiv.value;
        const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
        m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
        m_fdiv = {};
    }

    if (m_efuActiveMask != 0u)
    {
        uint8_t mask = m_efuActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            ScalarPipelineEntry &entry = m_efu[idx];
            if (entry.valid && entry.readyCycle <= m_cycle)
            {
                m_state.p = entry.value;
                entry = {};
                m_efuActiveMask &= static_cast<uint8_t>(~(1u << idx));
            }
        }
    }

    if (m_storeActiveMask != 0u)
    {
        uint8_t mask = m_storeActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingStore &store = m_storePipeline[idx];
            if (!store.valid || store.readyCycle > m_cycle)
                continue;
            if (m_activeVuData && store.address + 16u <= m_activeVuDataSize)
            {
                uint32_t oldWords[4]{};
                std::memcpy(oldWords, m_activeVuData + store.address, sizeof(oldWords));
                for (uint32_t component = 0; component < 4u; ++component)
                {
                    if ((store.laneMask & laneForComponent(component)) != 0u)
                        oldWords[component] = store.words[component];
                }
                std::memcpy(m_activeVuData + store.address, oldWords, sizeof(oldWords));
            }
            store = {};
            m_storeActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_vfWriteActiveMask != 0u)
    {
        uint16_t mask = m_vfWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint16_t>(mask - 1u);
            PendingVfWrite &write = m_vfWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((write.laneMask & laneForComponent(component)) != 0u &&
                    m_vfLatestWrite[write.reg][component] == write.sequence)
                {
                    m_state.vf[write.reg][component] = write.value[component];
                }
            }
            write = {};
            m_vfWriteActiveMask &= static_cast<uint16_t>(~(1u << idx));
        }
    }

    if (m_viWriteActiveMask != 0u)
    {
        uint8_t mask = m_viWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingViWrite &write = m_viWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            if (m_viLatestWrite[write.reg] == write.sequence)
                m_state.vi[write.reg] = static_cast<int16_t>(write.value);
            write = {};
            m_viWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    if (m_accWriteActiveMask != 0u)
    {
        uint8_t mask = m_accWriteActiveMask;
        while (mask != 0u)
        {
            const uint32_t idx = static_cast<uint32_t>(std::countr_zero(mask));
            mask &= static_cast<uint8_t>(mask - 1u);
            PendingAccWrite &write = m_accWritePipeline[idx];
            if (!write.valid || write.readyCycle > m_cycle)
                continue;
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((write.laneMask & laneForComponent(component)) != 0u &&
                    m_accLatestWrite[component] == write.sequence)
                {
                    m_state.acc[component] = write.value[component];
                }
            }
            write = {};
            m_accWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }
}

void VU1Interpreter::commitReadyPipelines()
{
    if (GetVu1OptConfigOnce().optSched)
    {
        commitReadyPipelinesFast();
        return;
    }

    // 默认关路径：保留旧全量线性扫描顺序，同时同步清除位掩码
    uint8_t stickyDeferred = 0u;
    for (uint32_t idx = 0; idx < kMaxFlagEntries; ++idx)
    {
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        if (!entry.valid || entry.readyCycle > m_cycle)
            continue;
        if (entry.writesSticky)
        {
            stickyDeferred |= static_cast<uint8_t>(1u << idx);
            continue;
        }
        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
        m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }
    for (uint32_t idx = 0; idx < kMaxFlagEntries; ++idx)
    {
        if ((stickyDeferred & (1u << idx)) == 0u)
            continue;
        FlagPipelineEntry &entry = m_flagPipeline[idx];
        m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        entry = {};
        m_flagActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    if (m_fdiv.valid && m_fdiv.readyCycle <= m_cycle)
    {
        m_state.q = m_fdiv.value;
        const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
        m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
        m_fdiv = {};
    }

    for (uint32_t idx = 0; idx < m_efu.size(); ++idx)
    {
        ScalarPipelineEntry &entry = m_efu[idx];
        if (entry.valid && entry.readyCycle <= m_cycle)
        {
            m_state.p = entry.value;
            entry = {};
            m_efuActiveMask &= static_cast<uint8_t>(~(1u << idx));
        }
    }

    for (uint32_t idx = 0; idx < kMaxPendingStores; ++idx)
    {
        PendingStore &store = m_storePipeline[idx];
        if (!store.valid || store.readyCycle > m_cycle)
            continue;
        if (m_activeVuData && store.address + 16u <= m_activeVuDataSize)
        {
            uint32_t oldWords[4]{};
            std::memcpy(oldWords, m_activeVuData + store.address, sizeof(oldWords));
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((store.laneMask & laneForComponent(component)) != 0u)
                    oldWords[component] = store.words[component];
            }
            std::memcpy(m_activeVuData + store.address, oldWords, sizeof(oldWords));
        }
        store = {};
        m_storeActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingVfWrites; ++idx)
    {
        PendingVfWrite &write = m_vfWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_vfLatestWrite[write.reg][component] == write.sequence)
            {
                m_state.vf[write.reg][component] = write.value[component];
            }
        }
        write = {};
        m_vfWriteActiveMask &= static_cast<uint16_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingViWrites; ++idx)
    {
        PendingViWrite &write = m_viWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        if (m_viLatestWrite[write.reg] == write.sequence)
            m_state.vi[write.reg] = static_cast<int16_t>(write.value);
        write = {};
        m_viWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }

    for (uint32_t idx = 0; idx < kMaxPendingAccWrites; ++idx)
    {
        PendingAccWrite &write = m_accWritePipeline[idx];
        if (!write.valid || write.readyCycle > m_cycle)
            continue;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_accLatestWrite[component] == write.sequence)
            {
                m_state.acc[component] = write.value[component];
            }
        }
        write = {};
        m_accWriteActiveMask &= static_cast<uint8_t>(~(1u << idx));
    }
}

bool VU1Interpreter::pipelinesPending() const
{
    if (GetVu1OptConfigOnce().optSched)
    {
        return m_fdiv.valid || m_xgkick.active ||
               m_flagActiveMask != 0u || m_efuActiveMask != 0u ||
               m_storeActiveMask != 0u || m_vfWriteActiveMask != 0u ||
               m_viWriteActiveMask != 0u || m_accWriteActiveMask != 0u;
    }

    if (m_fdiv.valid || m_xgkick.active)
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

uint64_t VU1Interpreter::calculatePairReadyCycle(const DecodedInstructionPair &decoded) const
{
    uint64_t ready = m_cycle;
    const InstructionUsage *usages[2] = {
        &decoded.upperUsage,
        &decoded.lowerUsage};
    for (const InstructionUsage *usage : usages)
    {
        for (uint32_t index = 0; index < usage->vfReadCount; ++index)
        {
            const VfAccess &access = usage->vfRead[index];
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((access.lanes & laneForComponent(component)) != 0u)
                    ready = std::max(ready, m_vfReady[access.reg][component]);
            }
        }
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((usage->accRead & laneForComponent(component)) != 0u)
                ready = std::max(ready, m_accReady[component]);
        }
    }

    if (GetVu1OptConfigOnce().optSched)
    {
        // O3：仅 Lower 读 VI，使用 countr_zero 位扫描跳过空位
        uint16_t viReadMask = static_cast<uint16_t>(decoded.lowerUsage.viRead & ~1u);
        while (viReadMask != 0u)
        {
            const uint32_t reg = static_cast<uint32_t>(std::countr_zero(viReadMask));
            viReadMask &= static_cast<uint16_t>(viReadMask - 1u);
            ready = std::max(ready, m_viReady[reg]);
        }
    }
    else
    {
        for (const InstructionUsage *usage : usages)
        {
            for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
            {
                if ((usage->viRead & (1u << reg)) != 0u)
                    ready = std::max(ready, m_viReady[reg]);
            }
        }
    }

    if (decoded.lowerUsage.pipeline == PipelineFdiv && m_fdiv.valid)
        ready = std::max(ready, m_fdiv.readyCycle);
    if (decoded.lowerUsage.pipeline == PipelineEfu)
        ready = std::max(ready, m_efuResourceReady);
    if (decoded.lowerUsage.waitQ && m_fdiv.valid)
        ready = std::max(ready, m_fdiv.readyCycle);
    if (decoded.lowerUsage.waitP)
    {
        for (const ScalarPipelineEntry &entry : m_efu)
            if (entry.valid)
                ready = std::max(ready, entry.readyCycle);
    }
    if (decoded.lowerUsage.pipeline == PipelineXgkick && m_xgkick.active)
        ready = std::max(ready, m_cycle + 1u);
    return ready;
}

void VU1Interpreter::markPairWrites(const DecodedInstructionPair &decoded)
{
    const VfAccess lowerWrite = decoded.lowerUsage.vfWrite;
    if (lowerWrite.reg != 0u && decoded.lowerEffectiveVfLanes != 0u)
    {
        const uint32_t latency = decoded.lowerUsage.vfLatency != 0u
                                     ? decoded.lowerUsage.vfLatency
                                     : decoded.lowerUsage.latency;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((decoded.lowerEffectiveVfLanes & laneForComponent(component)) != 0u)
                m_vfReady[lowerWrite.reg][component] = m_cycle + latency;
        }
    }

    const VfAccess upperWrite = decoded.upperUsage.vfWrite;
    if (upperWrite.reg != 0u)
    {
        const uint32_t latency = decoded.upperUsage.vfLatency != 0u
                                     ? decoded.upperUsage.vfLatency
                                     : decoded.upperUsage.latency;
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((upperWrite.lanes & laneForComponent(component)) != 0u)
                m_vfReady[upperWrite.reg][component] = m_cycle + latency;
        }
    }

    if (GetVu1OptConfigOnce().optSched)
    {
        // O3：直接用预计算的唯一 viWriteReg，跳过 15 次循环
        if (decoded.lowerUsage.viWriteReg != 0u)
        {
            m_viReady[decoded.lowerUsage.viWriteReg] =
                m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
        }
    }
    else
    {
        for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)
        {
            if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)
                m_viReady[reg] = m_cycle + (decoded.lowerUsage.viLatency != 0u ? decoded.lowerUsage.viLatency : decoded.lowerUsage.latency);
        }
    }

    for (uint32_t component = 0; component < 4u; ++component)
    {
        if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)
            m_accReady[component] = m_cycle + kAccForwardLatency;
    }
}