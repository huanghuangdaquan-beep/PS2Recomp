// 在 EeScheduler.cpp 顶部 #include <algorithm> 旁增加：
#include <bit>
#include <cstdlib>

// 替换 EeScheduler::EeScheduler(PS2Runtime &runtime)
EeScheduler::EeScheduler(PS2Runtime &runtime)
    : m_runtime(runtime)
{
    loadPerfConfigFromEnv();
}

void EeScheduler::loadPerfConfigFromEnv() noexcept
{
    m_perfConfig = EeSchedulerPerfConfig{};
    // 读取 PS2_EE_FAST_SCHED（默认 0，未设置或非 "1" 时保持旧路径零改动）
    if (const char *fastEnv = std::getenv("PS2_EE_FAST_SCHED"); fastEnv && fastEnv[0] == '1' && fastEnv[1] == '\0')
    {
        m_perfConfig.fastSched = true;
    }
    // 读取 PS2_EE_CHECKPOINT_STRIDE（默认 1，范围 1..16，仅 fastSched=true 时生效）
    if (m_perfConfig.fastSched)
    {
        if (const char *strideEnv = std::getenv("PS2_EE_CHECKPOINT_STRIDE"); strideEnv && strideEnv[0] != '\0')
        {
            const unsigned long parsed = std::strtoul(strideEnv, nullptr, 10);
            if (parsed >= 1ul && parsed <= 16ul)
            {
                m_perfConfig.checkpointStride = static_cast<uint32_t>(parsed);
            }
        }
    }
    m_timerAdvanceThreshold = static_cast<uint64_t>(kGeneratedCheckpointCycles) * m_perfConfig.checkpointStride;
}

void EeScheduler::setCurrentThread(GuestThread *threadPtr) noexcept
{
    // 同步维护 m_currentThreadId 与指针缓存，std::unordered_map 未 erase 前指针地址稳定
    m_currentThreadPtr = threadPtr;
    m_currentThreadId = threadPtr ? threadPtr->id : 0;
}

bool EeScheduler::hasPendingEventFast() const noexcept
{
    // 无锁快速判定：外部 postEvent/requestStop 会置 m_checkpointPending，定时器溢出置 m_pendingEeTimerInterrupts
    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_pendingEeTimerInterrupts != 0u ||
        m_rescheduleRequested)
    {
        return true;
    }
    // m_nextDeadlineCycle 仅在执行线程修改，relaxed 读取即可
    const uint64_t nextDc = m_nextDeadlineCycle.load(std::memory_order_relaxed);
    return nextDc != 0u && m_eeCycle >= nextDc;
}

void EeScheduler::maybePublishSnapshot()
{
    if (!m_perfConfig.fastSched)
    {
        publishSnapshot();
        return;
    }
    // 快路径下延迟快照构建，避免高频 syscall 内分配并排序 3 个 vector
    m_snapshotDirty = true;
}

void EeScheduler::flushPendingTimers() noexcept
{
    if (m_deferredTimerCycles == 0u)
    {
        return;
    }
    const uint64_t pending = m_deferredTimerCycles;
    m_deferredTimerCycles = 0u;
    m_pendingEeTimerInterrupts |= m_runtime.memory().advanceEeTimers(pending);
    if (m_pendingEeTimerInterrupts != 0u)
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}