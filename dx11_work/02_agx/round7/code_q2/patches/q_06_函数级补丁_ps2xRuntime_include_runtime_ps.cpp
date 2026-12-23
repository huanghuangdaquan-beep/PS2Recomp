// === PATCH TARGET B: ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (替换 1682-1727 处 native 入口占位) ===
// 在 VU1Interpreter::run(...) 中，budgetEnd 计算完毕后、原 1701 行 while 循环之前：
    const auto &nativeCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (nativeCfg.enabled && m_unit == Unit::VU1 && vuData != nullptr && dataSize >= ps2x::vu1::kVu1DataMemBytes)
    {
        ++m_nativeStats.entryAttempts;

        // 1) 构建入口守卫状态：任一活跃管线/XGKICK/分支/E-bit/停机标志必须拒绝并留在精确解释器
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
            // 检测到 16KB 数据区并发写者，拒绝进入 native，保障线程安全
            ++m_nativeStats.entryDeclinedByConcurrency;
        }
        else
        {
            // 2) 进入块级快速执行循环：每次迭代均在块边界同步，失败则无损回滚并交还精确解释器
            while (m_cycle < budgetEnd && !m_stopRequested)
            {
                // 拍下块前完整 VU1State 与 cycle 快照，用于失败或 forceFallbackReplay 时 100% 还原
                const VU1State stateSnapshot = m_state;
                const uint64_t cycleSnapshot = m_cycle;
                const uint32_t workingClipSnapshot = m_workingClip;

                m_undoLog.BeginRun(64u);
                const bool ok = tryExecuteNativeBlock(
                    vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd, m_undoLog);

                if (!ok || nativeCfg.safety.forceFallbackReplay)
                {
                    // 3) 失败或强制回放验证：逆序回滚全部被写过的 16KB qword，并恢复寄存器/标志快照
                    (void)m_undoLog.RollbackAndReturnFalse(vuData);
                    m_state = stateSnapshot;
                    m_cycle = cycleSnapshot;
                    m_workingClip = workingClipSnapshot;
                    ++m_nativeStats.rollbacksTriggered;
                    if (ok && nativeCfg.safety.forceFallbackReplay)
                        ++m_nativeStats.forceReplayRollbacks;
                    break; // 退出 native 循环，直接落入下方 1701 行精确解释器循环
                }

                // 4) 块提交：清空 UndoLog 并在块边界提交任何已就绪管线
                m_undoLog.Commit();
                ++m_nativeStats.blocksCommitted;
                commitReadyPipelines();

                // 若块末触发了 XGKICK、分支挂起、E-bit 或管线未清空，则交还给精确解释器继续推进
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

    // 原 1701 行精确解释器循环保持零改动：
    // while (m_cycle < budgetEnd && !m_stopRequested) { ... }