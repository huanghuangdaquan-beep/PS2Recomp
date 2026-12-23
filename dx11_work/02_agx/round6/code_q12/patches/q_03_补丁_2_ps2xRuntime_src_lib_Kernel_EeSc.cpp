GuestThread *EeScheduler::currentThread()
{
    return m_perfConfig.fastSched ? m_currentThreadPtr : thread(m_currentThreadId);
}

const GuestThread *EeScheduler::currentThread() const
{
    return m_perfConfig.fastSched ? m_currentThreadPtr : thread(m_currentThreadId);
}

void EeScheduler::enqueueReady(GuestThread &item, bool front)
{
    assert(item.currentPriority >= 0 && item.currentPriority < kPriorityCount);
    item.status = EeThreadStatus::Ready;
    const unsigned p = static_cast<unsigned>(item.currentPriority);
    auto &queue = m_readyQueues[p];
    if (front)
    {
        queue.push_front(item.id);
    }
    else
    {
        queue.push_back(item.id);
    }
    m_readyMask[p >> 6] |= (1ull << (p & 63u));
}

void EeScheduler::removeReady(GuestThread &item)
{
    if (item.status != EeThreadStatus::Ready)
    {
        return;
    }
    const unsigned p = static_cast<unsigned>(item.currentPriority);
    auto &queue = m_readyQueues[p];
    auto it = std::find(queue.begin(), queue.end(), item.id);
    assert(it != queue.end());
    queue.erase(it);
    if (queue.empty())
    {
        m_readyMask[p >> 6] &= ~(1ull << (p & 63u));
    }
}

GuestThread *EeScheduler::selectReady()
{
    if (m_perfConfig.fastSched)
    {
        // O(1) 位图查找最高优先级（数值最小）非空就绪队列，Haswell 上编译为 tzcnt/bsf
        int p = -1;
        if (m_readyMask[0] != 0u)
        {
            p = std::countr_zero(m_readyMask[0]);
        }
        else if (m_readyMask[1] != 0u)
        {
            p = 64 + std::countr_zero(m_readyMask[1]);
        }
        if (p < 0)
        {
            return nullptr;
        }
        auto &queue = m_readyQueues[static_cast<size_t>(p)];
        const int id = queue.front();
        queue.pop_front();
        if (queue.empty())
        {
            const unsigned up = static_cast<unsigned>(p);
            m_readyMask[up >> 6] &= ~(1ull << (up & 63u));
        }
        GuestThread *selected = thread(id);
        assert(selected != nullptr);
        assert(selected->status == EeThreadStatus::Ready);
        return selected;
    }

    for (size_t p = 0; p < m_readyQueues.size(); ++p)
    {
        auto &queue = m_readyQueues[p];
        if (queue.empty())
        {
            continue;
        }
        const int id = queue.front();
        queue.pop_front();
        if (queue.empty())
        {
            m_readyMask[p >> 6] &= ~(1ull << (p & 63u));
        }
        GuestThread *selected = thread(id);
        assert(selected != nullptr);
        assert(selected->status == EeThreadStatus::Ready);
        return selected;
    }
    return nullptr;
}

void EeScheduler::makeRunning(GuestThread &item)
{
    assert(m_currentThreadId == 0);
    assert(item.status == EeThreadStatus::Ready);
    item.status = EeThreadStatus::Running;
    setCurrentThread(&item);
    renewTimeSlice();
}

void EeScheduler::blockCurrent(EeWaitState wait)
{
    GuestThread *self = currentThread();
    assert(self != nullptr);
    self->wait = std::move(wait);
    self->status = self->suspendCount == 0 ? EeThreadStatus::Waiting : EeThreadStatus::WaitingSuspended;
    setCurrentThread(nullptr);
    maybePublishSnapshot();
    throw EeDispatcherTransfer{};
}

void EeScheduler::applyPendingPreemption()
{
    if (!m_rescheduleRequested)
    {
        return;
    }
    if (m_currentThreadId == 0)
    {
        m_rescheduleRequested = false;
        m_timeSliceExpired = false;
        return;
    }
    GuestThread *self = currentThread();
    assert(self != nullptr);
    enqueueReady(*self, !m_timeSliceExpired);
    setCurrentThread(nullptr);
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
}

void EeScheduler::processPendingEvents()
{
    assertExecutor();
    flushPendingTimers();
    processDueDeadlines();
    const uint32_t timerInterrupts = m_pendingEeTimerInterrupts;
    m_pendingEeTimerInterrupts = 0u;
    for (uint32_t timer = 0u; timer < 4u; ++timer)
    {
        if ((timerInterrupts & (1u << timer)) != 0u)
        {
            dispatchIrq(false, 9u + timer);
        }
    }
    std::deque<EeEvent> pending;
    {
        std::lock_guard lock(m_eventMutex);
        pending.swap(m_events);
    }
    for (const EeEvent &event : pending)
    {
        processEvent(event);
    }

    {
        std::lock_guard lock(m_eventMutex);
        const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
        const bool cycleEventDue = nextEventCycle != 0u && m_eeCycle >= nextEventCycle;
        const bool pendingWork = !m_events.empty() || cycleEventDue || m_stopRequested.load(std::memory_order_acquire);
        m_checkpointPending.store(pendingWork, std::memory_order_release);
    }
    applyPendingPreemption();
}

bool EeScheduler::hasReadyAtOrAbovePriority(int priority) const
{
    const int last = std::clamp(priority, 0, kPriorityCount - 1);
    if (m_perfConfig.fastSched)
    {
        // O(1) 位掩码检测 [0..last] 区间内是否存在就绪线程
        if (last < 64)
        {
            const uint64_t mask0 = (last == 63) ? ~0ull : ((1ull << (last + 1)) - 1ull);
            return (m_readyMask[0] & mask0) != 0u;
        }
        if (m_readyMask[0] != 0u)
        {
            return true;
        }
        const int hi = last - 64;
        const uint64_t mask1 = (hi == 63) ? ~0ull : ((1ull << (hi + 1)) - 1ull);
        return (m_readyMask[1] & mask1) != 0u;
    }

    for (int p = 0; p <= last; ++p)
    {
        if (!m_readyQueues[static_cast<size_t>(p)].empty())
        {
            return true;
        }
    }
    return false;
}