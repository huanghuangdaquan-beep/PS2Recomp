// === 替换位置：ps2xRuntime/src/lib/ps2_runtime.cpp (替换 S1 的 PS2Runtime::handleRecompSafepoint) ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    (void)ctx;

    // 0) 全局熔断器处于触发态：无论配置开关状态，立刻抬升强制回退位并退出当前重编译函数
    if (ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
    {
        m_eeSafepoint.raiseFlag(ps2x::ee::kSafepointForceFallback);
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        return true;
    }

    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!cfg.safepoints && !cfg.closedLoop)
    {
        return false; // 开关关闭时永不介入旧路径
    }

    m_eeSafepoint.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
    const uint32_t flags = m_eeSafepoint.pendingFlags.load(std::memory_order_acquire);

    // 1) 中断/异常/COP 不可用/COP0 写/SMC 脏/缺函数/强制回退均必须立即交还调度器
    constexpr uint32_t kExitMask =
        ps2x::ee::kSafepointIrqPending |
        ps2x::ee::kSafepointException |
        ps2x::ee::kSafepointCopUnusable |
        ps2x::ee::kSafepointCop0StateWrite |
        ps2x::ee::kSafepointSmcDirty |
        ps2x::ee::kSafepointMissingFunc |
        ps2x::ee::kSafepointForceFallback;

    if ((flags & kExitMask) != 0u)
    {
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        // 消费瞬态标志（kSafepointForceFallback 保留直至冷却期过或显式重置）
        constexpr uint32_t kTransientClearMask =
            ps2x::ee::kSafepointCop0StateWrite |
            ps2x::ee::kSafepointMissingFunc;
        if ((flags & kTransientClearMask) != 0u)
        {
            m_eeSafepoint.pendingFlags.fetch_and(~kTransientClearMask, std::memory_order_release);
        }
        return true;
    }

    // 2) 周期切片预算耗尽，交还 EeScheduler 执行标准 checkpointDue
    if (accumulatedCycles >= cfg.effectiveSliceCycles())
    {
        return true;
    }

    return false;
}