// 落点：ps2xRuntime/src/lib/ee_scheduler.cpp :: EeScheduler::runSlice(...)
// 替换/包裹现有分派循环（当 fastPathAllowed && cfg.closedLoop 为 false 时直接落入原基线分支）
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/recomp_runtime_gate.h"

uint32_t EeScheduler::runSlice(R5900Context &ctx, uint32_t budgetCycles)
{
    auto &gate = ps2x::runtime::GetGlobalRecompGate();
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();

    // 开关关闭或已被自检熔断：100% 走原有精确分派基线
    if (!gate.isEeFastPathAllowed() || !cfg.closedLoop)
    {
        return runSliceBaseline(ctx, budgetCycles);
    }

    const uint32_t effectiveBudget = (budgetCycles != 0u) ? budgetCycles : cfg.effectiveSliceCycles();
    const uint64_t entrySmcEpoch = gate.safepointCtrl.smcEpoch.load(std::memory_order_acquire);
    uint32_t consumedCycles = 0u;

    // 仅在启用 nativeState 时创建 RAII 作用域；析构时自动按 dirtyMask 写回 R5900Context
    ps2x::ee::EeNativeHotState hotState{};
    hotState.sliceLimit = effectiveBudget;
    ps2x::ee::EeNativeStateScope<R5900Context> nativeScope(hotState, ctx, cfg.nativeState);

    while (consumedCycles < effectiveBudget)
    {
        // 1) 块/函数边界检查紧急安全点标志（非指令中间）
        const uint32_t flags = gate.safepointCtrl.pendingFlags.load(std::memory_order_acquire);
        const uint32_t exitMask =
            ps2x::ee::kSafepointSliceExpired |
            ps2x::ee::kSafepointIrqPending |
            ps2x::ee::kSafepointException |
            ps2x::ee::kSafepointCopUnusable |
            ps2x::ee::kSafepointCop0StateWrite |
            ps2x::ee::kSafepointSmcDirty |
            ps2x::ee::kSafepointMissingFunc |
            ps2x::ee::kSafepointForceFallback;

        if ((flags & exitMask) != 0u ||
            gate.safepointCtrl.smcEpoch.load(std::memory_order_acquire) != entrySmcEpoch)
        {
            // 清除切片耗尽与 SMC 瞬态标记，保留 IRQ/Exception 交给外层调度器精确处理
            gate.safepointCtrl.clearFlag(ps2x::ee::kSafepointSliceExpired);
            gate.safepointCtrl.clearFlag(ps2x::ee::kSafepointSmcDirty);
            gate.safepointCtrl.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
            break;
        }

        // 2) 查找当前 ctx.pc 对应的静态重编译函数
        const uint32_t targetPc = ctx.pc;
        auto *fn = lookupRecompiledFunction(targetPc);
        if (fn == nullptr)
        {
            // 目标 PC 未静态重编译：立即可回退，绝不吞掉指令
            gate.safepointCtrl.raiseFlag(ps2x::ee::kSafepointMissingFunc);
            gate.safepointCtrl.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
            break;
        }

        // 3) 若开启 nativeState，先写回热态再调用（确保被调函数看到最新 R5900Context）
        if (cfg.nativeState)
            ps2x::ee::FlushHotStateToContext(hotState, ctx);

        const uint32_t stepCycles = invokeRecompiledFunction(fn, ctx, effectiveBudget - consumedCycles);
        consumedCycles += (stepCycles != 0u) ? stepCycles : 1u;

        if (cfg.nativeState)
            ps2x::ee::SyncHotStateFromContext(hotState, ctx);

        // 4) 若执行期间触发了外部熔断或强制回退，立即交还调度器
        if (!gate.isEeFastPathAllowed())
        {
            break;
        }
    }

    return consumedCycles;
}