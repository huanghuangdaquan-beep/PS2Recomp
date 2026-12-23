// === PATCH TARGET A-impl: ps2xRuntime/src/lib/ps2_runtime.cpp (在 call/跳转中央调度 1475-1533 后新增) ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!cfg.safepoints && !cfg.closedLoop)
    {
        return false; // 开关关闭时永不介入旧路径
    }

    m_eeSafepoint.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
    const uint32_t flags = m_eeSafepoint.pendingFlags.load(std::memory_order_acquire);

    // 1) 若存在中断、异常、COP0 变更、SMC 脏标记或强制回退，必须立刻退出当前重编译函数交还调度器
    if ((flags & (ps2x::ee::kSafepointIrqPending |
                  ps2x::ee::kSafepointException |
                  ps2x::ee::kSafepointCopUnusable |
                  ps2x::ee::kSafepointCop0StateWrite |
                  ps2x::ee::kSafepointSmcDirty |
                  ps2x::ee::kSafepointMissingFunc |
                  ps2x::ee::kSafepointForceFallback)) != 0u)
    {
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        return true;
    }

    // 2) 若仅是周期预算耗尽，检查外层调度器是否需要切片让出（与 checkpointDue 对齐）
    if (accumulatedCycles >= cfg.effectiveSliceCycles())
    {
        // 返回 true 让出到 EeScheduler::step 执行标准 checkpointDue(kGuestDispatchCycles)
        return true;
    }

    // 未命中任何退出条件，允许继续留在块内直跳
    (void)ctx;
    return false;
}