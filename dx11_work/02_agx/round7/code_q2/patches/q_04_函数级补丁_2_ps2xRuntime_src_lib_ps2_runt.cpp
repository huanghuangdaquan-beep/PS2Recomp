// === PATCH TARGET B: ps2xRuntime/src/lib/Kernel/EeScheduler.cpp (围绕 295-306 增补闭合循环快路径) ===
// 原 295-306 逻辑完全保留作为默认路径；仅在 PS2X_RECOMP_CLOSED_LOOP=1 时允许连续无表头开销执行
{
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (eeCfg.closedLoop && !m_runtime.hasPendingRecompSafepoint())
    {
        // 连续执行最多 8 次相邻/尾调用重编译函数，直到周期检查点到期、缺函数或触发安全点
        uint32_t burstBudget = eeCfg.effectiveSliceCycles();
        uint32_t burstSteps = 0u;
        while (burstSteps < 8u && !checkpointDue(kGuestDispatchCycles))
        {
            auto fastFn = m_runtime.lookupFunction(context.pc);
            if (!fastFn)
            {
                // 缺函数安全点：记录并立刻回退到原有 missing-function / 解释器处理分支
                m_runtime.eeSafepointControl().raiseFlag(ps2x::ee::kSafepointMissingFunc);
                break;
            }
            fastFn(m_rdram, &context, &m_runtime);
            ++burstSteps;
            if (m_runtime.hasPendingRecompSafepoint() || burstSteps * kGuestDispatchCycles >= burstBudget)
            {
                break;
            }
        }
    }
    // 当开关关闭，或快路径因安全点/缺函数/预算到期退出后，无缝落入原有 295-306 精确分派逻辑
}