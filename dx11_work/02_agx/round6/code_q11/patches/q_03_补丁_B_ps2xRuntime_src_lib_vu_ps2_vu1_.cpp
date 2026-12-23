// === PATCH: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp ===
// [替换 1] 替换 resetScheduler / readBranchVi / recordViWriteForBranch

void VU1Interpreter::resetScheduler()
{
    m_flagActiveMask = 0;
    m_efuActiveMask = 0;
    m_storeActiveMask = 0;
    m_vfWriteActiveMask = 0;
    m_viWriteActiveMask = 0;
    m_accWriteActiveMask = 0;
    m_flagPipeline = {};
    m_fdiv = {};
    m_efu = {};
    m_storePipeline = {};
    m_vfWritePipeline = {};
    m_viWritePipeline = {};
    m_accWritePipeline = {};
    m_xgkick = {};
    m_vfReady = {};
    m_viReady = {};
    m_accReady = {};
    m_vfLatestWrite = {};
    m_viLatestWrite = {};
    m_accLatestWrite = {};
    m_nextWriteSequence = 0;
    m_efuResourceReady = 0;
    m_workingClip = m_state.clip;
    m_viBranchBackupValue = 0;
    m_viBranchBackupExpireCycle = 0;
    m_viBranchBackupReg = 0;
    m_viBranchBackupValid = false;
    m_stopRequested = false;
    m_pendingHaltD = false;
    m_pendingHaltT = false;
}

int32_t VU1Interpreter::readBranchVi(uint8_t reg) const
{
    if (reg == 0u)
        return 0;
    // 仅当分支在紧邻上一条 IALU 写入后的下一周期无停顿发射时返回旧 VI；
    // 若分支所在指令对发生过停顿（m_cycle > m_viBranchBackupExpireCycle），自动失效改读当前状态。
    if (m_viBranchBackupValid &&
        m_viBranchBackupReg == reg &&
        m_cycle <= m_viBranchBackupExpireCycle)
    {
        return m_viBranchBackupValue;
    }
    return m_state.vi[reg];
}

void VU1Interpreter::recordViWriteForBranch(uint8_t reg, int32_t oldValue)
{
    if (reg == 0u)
        return;
    m_viBranchBackupValue = oldValue;
    m_viBranchBackupReg = reg;
    m_viBranchBackupExpireCycle = m_cycle + 1u;
    m_viBranchBackupValid = true;
}