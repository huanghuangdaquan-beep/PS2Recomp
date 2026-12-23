bool usedPromotedFastPath = false;
        const uint32_t dispatchPc = context.pc;
        const bool exlBefore = (context.cop0_status & 0x00000002u) != 0u;
        PS2Runtime::RecompiledFunction function =
            m_runtime.resolveSchedulerFunction(context, &usedPromotedFastPath);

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

            // 若在 promoted 快路径执行期间新进入 EXL 异常态，记录回退并失效该槽
            if (usedPromotedFastPath && m_feedback != nullptr)
            {
                const bool exlAfter = (context.cop0_status & 0x00000002u) != 0u;
                if (!exlBefore && exlAfter)
                {
                    m_feedback->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                                    dispatchPc,
                                                    ps2x::feedback::FallbackReason::GuestException);
                    m_runtime.fastDispatchTable().invalidate(dispatchPc);
                }
            }
        }