// === 插入位置：ps2xRuntime/src/lib/Kernel/EeScheduler.cpp (原 lines 295-306 查表分派正上方) ===
// 需在文件顶部包含：
// #include "runtime/ee_recomp_config.h"
// #include "runtime/recomp_selfcheck.h"
{
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (eeCfg.closedLoop &&
        !ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped() &&
        !m_runtime.hasPendingRecompSafepoint())
    {
        // 连续执行最多 8 次相邻/尾调用重编译函数；任一边界条件触发即无缝落回原 295-306 分派
        const uint32_t burstBudget = eeCfg.effectiveSliceCycles();
        uint32_t burstSteps = 0u;
        while (burstSteps < 8u && !checkpointDue(kGuestDispatchCycles))
        {
            auto fastFn = m_runtime.lookupFunction(context.pc);
            if (!fastFn)
            {
                // 仅记非粘性缺函数计数，不置永久标志，交由下方原有 missing-function/解释器处理
                m_runtime.eeSafepointControl().missingFuncFallbacks.fetch_add(1ull, std::memory_order_relaxed);
                m_runtime.eeSafepointControl().fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
                break;
            }
            const uint32_t prevPc = context.pc;
            fastFn(m_rdram, &context, &m_runtime);
            ++burstSteps;

            // 若 PC 未前进（疑似自旋/停机）、触发安全点、熔断或切片预算到期，立刻退出 burst
            if (context.pc == prevPc ||
                ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped() ||
                m_runtime.hasPendingRecompSafepoint() ||
                burstSteps * kGuestDispatchCycles >= burstBudget)
            {
                break;
            }
        }
    }
    // 原 295-306 精确查表与 missing-function 分派逻辑保持零改动，无缝承接上述所有退出路径
}