// 落点：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp :: VU1Core::runCycles(...) 循环体顶部
#include "ps2_vu1_native_blocks.h"
#include "runtime/recomp_runtime_gate.h"

{
    const auto &vuCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    auto &recompGate = ps2x::runtime::GetGlobalRecompGate();
    if (vuCfg.enabled && recompGate.isVu1FastPathAllowed())
    {
        const bool hasActivePipeOrKick = hasPendingFmacOrDivOrEfuPipeline() || hasPendingXgkick();
        if (auto *blk = m_nativeBlockCache.lookup(m_state.pc, m_microCodeGeneration, vuCfg.tier))
        {
            const auto outcome = ps2x::vu1::ExecuteVu1NativeBlockWithUndo(
                m_state, m_vuData, kVu1DataMemBytes, *blk, vuCfg,
                hasActivePipeOrKick, m_nativeInFlight, m_undoLog, m_nativeStats,
                &VU1Core::ExecuteCompiledPairBridge, this);
            if (outcome == ps2x::vu1::Vu1BlockExecOutcome::Committed)
            {
                // 整块已精确提交，跳过本轮逐拍解释分发
                continue;
            }
            // DeclinedByGuard / RolledBackFallback：无条件落入下方现有精确解释器
        }
    }
}