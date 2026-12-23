void EeScheduler::reset(uint8_t *rdram, const R5900Context &mainContext)
{
    loadPerfConfigFromEnv();
    m_executorThread = std::this_thread::get_id();
    m_rdram = rdram;
    m_readyQueues = {};
    m_readyMask = {0u, 0u};
    m_threads.clear();
    m_semaphores.clear();
    m_eventFlags.clear();
    m_alarms.clear();
    m_intcHandlers.clear();
    m_dmacHandlers.clear();
    m_nextThreadId = kFirstThreadId;
    m_nextInvocationThreadId = -1;
    m_nextSemaphoreId = 1;
    m_nextEventFlagId = 1;
    m_nextAlarmId = 1;
    m_nextIntcHandlerId = 1;
    m_nextDmacHandlerId = 1;
    m_intcHeadOrder = 0;
    m_intcTailOrder = 1000;
    m_dmacHeadOrder = 0;
    m_dmacTailOrder = 1000;
    m_enabledIntcMask = 0xFFFFFFFFu;
    m_enabledDmacMask = 0xFFFFFFFFu;
    setCurrentThread(nullptr);
    m_rescheduleRequested = false;
    m_timeSliceExpired = false;
    m_insideInterrupt = false;
    m_snapshotDirty = false;
    m_pendingEeTimerInterrupts = 0u;
    m_eeCycle = 0u;
    m_iopPendingEeCycles = 0u;
    m_deferredTimerCycles = 0u;
    m_sliceEndCycle = kDefaultTimeSliceCycles;
    m_stopRequested.store(false, std::memory_order_release);
    m_checkpointPending.store(false, std::memory_order_release);
    m_debugPublishCountdown = 0u;
    {
        std::lock_guard lock(m_eventMutex);
        m_events.clear();
        m_deadlines.clear();
        m_pendingInvocations.clear();
    }
    m_eventSequence = 0;
    m_invocationSequence = 0;
    m_vsyncTick = 0;
    m_vsyncFlagAddress = 0;
    m_vsyncTickAddress = 0;
    m_gsVSyncCallback = 0;
    m_gsVSyncCallbackGp = 0;
    m_gsVSyncCallbackSp = 0;
    m_runtime.memory().gs().vsyncTick.store(0u, std::memory_order_release);
    m_runtime.memory().resetEeTimers();

    GuestThread main{};
    main.id = kMainThreadId;
    main.context = mainContext;
    main.entry = mainContext.pc;
    // $sp is live execution state, not the stable initial stack descriptor
    // returned by ReferThreadStatus. SetupThread records that metadata.
    main.stack = 0u;
    main.gp = getRegU32(&mainContext, 28);
    main.initialPriority = 0;
    main.currentPriority = 0;
    main.status = EeThreadStatus::Ready;
    m_threads.emplace(main.id, std::move(main));
    m_readyQueues[0].push_back(kMainThreadId);
    m_readyMask[0] |= 1ull; // 优先级 0 就绪位图同步置位
    scheduleEvent(m_eeCycle + kVBlankPeriodCycles,
                  std::chrono::steady_clock::now() + kVBlankPeriod,
                  EeEvent{EeEventType::VBlankStart, 0, 0});
    publishSnapshot();
}

void EeScheduler::run()
{
    assertExecutor();
    m_running.store(true, std::memory_order_release);

    while (!m_stopRequested.load(std::memory_order_acquire))
    {
        // 快路径：无待处理事件/到期 deadline/定时器中断时跳过加锁与 steady_clock::now()
        if (!m_perfConfig.fastSched || hasPendingEventFast())
        {
            processPendingEvents();
        }
        if (m_stopRequested.load(std::memory_order_acquire)) [[unlikely]]
        {
            break;
        }

        if (m_currentThreadId == 0) [[unlikely]]
        {
            GuestThread *next = selectReady();
            if (!next && m_pendingInvocations.empty())
            {
                flushPendingTimers();
                copyMainContextToRuntime();
                publishIdleDebugContext();
                publishSnapshot();
                m_snapshotDirty = false;
                waitForEvent();
                continue;
            }
            if (next)
            {
                makeRunning(*next);
            }
            else
            {
                GuestThread *owner = &acquireInvocationThread();
                GuestInvocation invocation = std::move(m_pendingInvocations.front());
                m_pendingInvocations.pop_front();
                owner->status = EeThreadStatus::Running;
                setCurrentThread(owner);
                renewTimeSlice();
                if (getRegU32(&invocation.context, 29) == 0u)
                {
                    SET_GPR_U32(&invocation.context, 29, invocationStackTop());
                }
                owner->invocations.push_back(std::move(invocation));
            }
        }

        GuestThread *running = currentThread();
        assert(running != nullptr);
        if (running->resumeCompletion) [[unlikely]]
        {
            auto completion = std::move(running->resumeCompletion);
            running->resumeCompletion = {};
            try
            {
                completion(running->activeContext());
            }
            catch (const EeDispatcherTransfer &)
            {
            }
            if (m_currentThreadId == 0)
            {
                continue;
            }
        }
        R5900Context &context = running->activeContext();
        if (m_debugPublishCountdown == 0u) [[unlikely]]
        {
            copyMainContextToRuntime();
            if (!m_perfConfig.fastSched || m_snapshotDirty)
            {
                publishSnapshot();
                m_snapshotDirty = false;
            }
            if (m_perfConfig.fastSched)
            {
                // 快路径下将调试寄存器采样与 4096 次分发周期对齐，避免每分发 4 次原子写
                publishDebugContext(context);
            }
            m_debugPublishCountdown = kDebugPublishDispatchInterval - 1u;
        }
        else
        {
            --m_debugPublishCountdown;
        }

        if (!m_perfConfig.fastSched)
        {
            publishDebugContext(context);
        }

        if (context.pc == 0u) [[unlikely]]
        {
            if (!running->invocations.empty())
            {
                GuestInvocation completed = std::move(running->invocations.back());
                running->invocations.pop_back();
                if (completed.onComplete)
                {
                    try
                    {
                        completed.onComplete(completed.context, running->activeContext());
                    }
                    catch (const EeDispatcherTransfer &)
                    {
                    }
                }
                continue;
            }
            if (running->id > 0)
                std::cerr << "[EeScheduler] thread " << running->id << " reached pc=0 from branch_pc=0x" << std::hex
                          << context.branch_pc << " ra=0x" << getRegU32(&context, 31) << std::dec
                          << "; treating as thread exit" << std::endl;
            makeDormant(*running);
            setCurrentThread(nullptr);
            copyMainContextToRuntime();
            publishIdleDebugContext();
            publishSnapshot();
            m_snapshotDirty = false;
            continue;
        }

        if (!m_pendingInvocations.empty() && running->invocations.empty()) [[unlikely]]
        {
            GuestInvocation invocation = std::move(m_pendingInvocations.front());
            m_pendingInvocations.pop_front();
            if (getRegU32(&invocation.context, 29) == 0u)
            {
                SET_GPR_U32(&invocation.context, 29, invocationStackTop());
            }
            running->invocations.push_back(std::move(invocation));
            continue;
        }

        if (!m_runtime.hasFunction(context.pc)) [[unlikely]]
        {
            if (!running->invocations.empty())
            {
                context.pc = 0u;
            }
            else
            {
                m_runtime.reportMissingFunction(m_rdram,
                                                &context,
                                                context.pc,
                                                context.pc,
                                                PS2Runtime::GuestBranchKind::DirectJump,
                                                "EE scheduler");
                makeDormant(*running);
                setCurrentThread(nullptr);
            }
            continue;
        }
        PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);

        if (checkpointDue(kGuestDispatchCycles)) [[unlikely]]
        {
            continue;
        }

        try
        {
            m_insideInterrupt = !running->invocations.empty() && running->invocations.back().kind == GuestInvocationKind::Interrupt;
            m_guestExecuting.store(true, std::memory_order_release);
            function(m_rdram, &context, &m_runtime);
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (const EeDispatcherTransfer &)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_insideInterrupt = false;
        }
        catch (...)
        {
            m_guestExecuting.store(false, std::memory_order_release);
            m_running.store(false, std::memory_order_release);
            publishSnapshot();
            throw;
        }

        // 快路径：函数返回后仅在有待处理事件或抢占请求时进入事件处理，省去 3 次锁与时钟查询
        if (!m_perfConfig.fastSched || hasPendingEventFast())
        {
            processPendingEvents();
        }
        if (m_rescheduleRequested && m_currentThreadId != 0) [[unlikely]]
        {
            GuestThread *preempted = currentThread();
            assert(preempted != nullptr);
            enqueueReady(*preempted, !m_timeSliceExpired);
            setCurrentThread(nullptr);
            m_rescheduleRequested = false;
            m_timeSliceExpired = false;
        }
    }

    flushPendingTimers();
    m_guestExecuting.store(false, std::memory_order_release);
    m_running.store(false, std::memory_order_release);
    copyMainContextToRuntime();
    publishSnapshot();
    m_snapshotDirty = false;
}

bool EeScheduler::checkpointDue(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    if (m_iopPendingEeCycles >= kIopBatchEeCycles) [[unlikely]]
    {
        flushIopCycles();
    }

    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_stopRequested.load(std::memory_order_acquire)) [[unlikely]]
    {
        return true;
    }

    const uint64_t nextEventCycle = m_perfConfig.fastSched
                                        ? m_nextDeadlineCycle.load(std::memory_order_relaxed)
                                        : m_nextDeadlineCycle.load(std::memory_order_acquire);
    if (nextEventCycle != 0u && m_eeCycle >= nextEventCycle) [[unlikely]]
    {
        m_checkpointPending.store(true, std::memory_order_release);
        return true;
    }

    if (m_eeCycle < m_sliceEndCycle) [[likely]]
    {
        return false;
    }

    const GuestThread *running = currentThread();
    if (running != nullptr && hasReadyAtOrAbovePriority(running->currentPriority))
    {
        m_rescheduleRequested = true;
        m_timeSliceExpired = true;
        return true;
    }

    renewTimeSlice();
    return false;
}

void EeScheduler::accountCycles(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    flushPendingTimers();
    flushIopCycles();
}

void EeScheduler::advanceGuestCycles(uint32_t cycles) noexcept
{
    const uint64_t elapsed = std::max<uint64_t>(1u, cycles);
    m_eeCycle += elapsed;
    m_iopPendingEeCycles += elapsed;

    // 仅当 fastSched=true 且 checkpointStride > 1 时合并 advanceEeTimers；默认 stride=1 保持精确步进
    if (m_perfConfig.fastSched && m_perfConfig.checkpointStride > 1u)
    {
        m_deferredTimerCycles += elapsed;
        if (m_deferredTimerCycles >= m_timerAdvanceThreshold)
        {
            flushPendingTimers();
        }
        return;
    }

    m_pendingEeTimerInterrupts |= m_runtime.memory().advanceEeTimers(elapsed);
    if (m_pendingEeTimerInterrupts != 0u) [[unlikely]]
    {
        m_checkpointPending.store(true, std::memory_order_release);
    }
}