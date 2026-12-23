// 落点：ps2xRuntime/src/lib/Kernel/EeScheduler.cpp（文件顶部补充 include）
#include "runtime/recomp_feedback.h"

// 新增：反馈引擎绑定、切片预算异步下发、SMC 脏标记
void EeScheduler::setFeedbackEngine(ps2x::feedback::RecompFeedbackEngine *engine) noexcept
{
    m_feedback = engine;
    if (engine != nullptr)
    {
        const uint32_t initBudget = std::clamp(engine->CurrentHotState().eeSliceBudget, 256u, 4096u);
        m_pendingSliceBudget.store(initBudget, std::memory_order_relaxed);
        m_activeSliceBudget = initBudget;
        m_sliceBudgetRemaining = initBudget;
    }
}

void EeScheduler::setPendingFeedbackSliceBudget(uint32_t budget) noexcept
{
    // 严格夹紧到合法像素不变区间 [256, 4096]，避免外部异常值导致饥饿或卡顿
    const uint32_t clamped = std::clamp(budget, 256u, 4096u);
    m_pendingSliceBudget.store(clamped, std::memory_order_relaxed);
}

void EeScheduler::markSmcDirty() noexcept
{
    m_smcDirty.store(true, std::memory_order_release);
    m_checkpointPending.store(true, std::memory_order_release);
}

// 完整替换：EeScheduler::renewTimeSlice
void EeScheduler::renewTimeSlice()
{
    m_sliceEndCycle = m_eeCycle + kDefaultTimeSliceCycles;
    m_timeSliceExpired = false;
    if (m_feedback != nullptr)
    {
        // 在时间片续期边界锁存最新热切 eeSliceBudget，热路径不读原子
        m_activeSliceBudget = std::clamp(m_pendingSliceBudget.load(std::memory_order_relaxed), 256u, 4096u);
        m_sliceBudgetRemaining = m_activeSliceBudget;
    }
}

// 完整替换：EeScheduler::checkpointDue
bool EeScheduler::checkpointDue(uint32_t cycles) noexcept
{
    advanceGuestCycles(cycles);
    if (m_iopPendingEeCycles >= kIopBatchEeCycles)
    {
        flushIopCycles();
    }

    if (m_checkpointPending.load(std::memory_order_acquire) ||
        m_stopRequested.load(std::memory_order_acquire))
    {
        return true;
    }

    const uint64_t nextEventCycle = m_nextDeadlineCycle.load(std::memory_order_acquire);
    if (nextEventCycle != 0u && m_eeCycle >= nextEventCycle)
    {
        m_checkpointPending.store(true, std::memory_order_release);
        return true;
    }

    // 反馈总闸关闭时（m_feedback == nullptr），单次分支直接跳过以下全部检查，与 HEAD 行为零差异
    if (m_feedback != nullptr)
    {
        // 1. SMC 脏标记：代码区被改写，立即通知失效并交还调度器，防止停留在旧快路径闭合循环
        if (m_smcDirty.load(std::memory_order_acquire))
        {
            m_smcDirty.store(false, std::memory_order_release);
            m_feedback->NotifyCodeInvalidated();
            m_checkpointPending.store(true, std::memory_order_release);
            return true;
        }

        // 2. 挂起中断/回调或客机异常/COP0 Status 变更（EXL/EI/DI/BEV）：立即退出交还调度器
        if (!m_pendingInvocations.empty() || m_pendingEeTimerInterrupts != 0u)
        {
            m_checkpointPending.store(true, std::memory_order_release);
            return true;
        }
        if (const GuestThread *running = currentThread())
        {
            const R5900Context &ctx = running->activeContext();
            constexpr uint32_t kCop0StatusExl = 0x00000002u;
            if ((ctx.cop0_status & kCop0StatusExl) != 0u ||
                ctx.cop0_status != m_sliceEntryCop0Status)
            {
                m_checkpointPending.store(true, std::memory_order_release);
                return true;
            }
        }

        // 3. eeSliceBudget 预算耗尽：立即退出当前闭合循环交还调度器，保证安全点及时提交与切换
        if (m_sliceBudgetRemaining <= 1u)
        {
            m_sliceBudgetRemaining = 0u;
            const GuestThread *running = currentThread();
            if (running != nullptr && hasReadyAtOrAbovePriority(running->currentPriority))
            {
                m_rescheduleRequested = true;
                m_timeSliceExpired = true;
            }
            return true;
        }
        --m_sliceBudgetRemaining;
    }

    if (m_eeCycle < m_sliceEndCycle)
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

// 完整替换：EeScheduler::run（仅在客机函数外安全点补齐提交与 COP0 快照）
void EeScheduler::run()
{
    assertExecutor();
    m_running.store(true, std::memory_order_release);

    while (!m_stopRequested.load(std::memory_order_acquire))
    {
        // 主线程安全点：排空后台提升队列并原子发布已校验 epoch 的快路径产物
        if (m_feedback != nullptr)
        {
            (void)m_feedback->CommitReadyPromotionsOnMainThread();
            if (m_sliceBudgetRemaining == 0u)
            {
                m_activeSliceBudget = std::clamp(m_pendingSliceBudget.load(std::memory_order_relaxed), 256u, 4096u);
                m_sliceBudgetRemaining = m_activeSliceBudget;
            }
        }

        processPendingEvents();
        if (m_stopRequested.load(std::memory_order_acquire))
        {
            break;
        }

        if (m_currentThreadId == 0)
        {
            GuestThread *next = selectReady();
            if (!next && m_pendingInvocations.empty())
            {
                copyMainContextToRuntime();
                publishIdleDebugContext();
                publishSnapshot();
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
                m_currentThreadId = owner->id;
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
        if (running->resumeCompletion)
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
        if (m_debugPublishCountdown == 0u)
        {
            copyMainContextToRuntime();
            publishSnapshot();
            m_debugPublishCountdown = kDebugPublishDispatchInterval - 1u;
        }
        else
        {
            --m_debugPublishCountdown;
        }

        publishDebugContext(context);

        if (context.pc == 0u)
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
            m_currentThreadId = 0;
            copyMainContextToRuntime();
            publishIdleDebugContext();
            publishSnapshot();
            continue;
        }

        if (!m_pendingInvocations.empty() && running->invocations.empty())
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

        if (!m_runtime.hasFunction(context.pc))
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
                m_currentThreadId = 0;
            }
            continue;
        }
        PS2Runtime::RecompiledFunction function = m_runtime.lookupFunction(context.pc);

        // 记录进入客机函数前的 COP0 Status，供 checkpointDue 检测异常/状态变更
        m_sliceEntryCop0Status = context.cop0_status;

        if (checkpointDue(kGuestDispatchCycles))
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

        processPendingEvents();
        if (m_rescheduleRequested && m_currentThreadId != 0)
        {
            GuestThread *preempted = currentThread();
            assert(preempted != nullptr);
            enqueueReady(*preempted, !m_timeSliceExpired);
            m_currentThreadId = 0;
            m_rescheduleRequested = false;
            m_timeSliceExpired = false;
        }
    }

    m_guestExecuting.store(false, std::memory_order_release);
    m_running.store(false, std::memory_order_release);
    copyMainContextToRuntime();
    publishSnapshot();
}