bool PS2Runtime::isEeFastDispatchActive() const noexcept
{
    // 严格复用 ee_recomp_config.h 的 fastDispatch (PS2X_RECOMP_FAST_DISPATCH)，不得新造并存开关
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!eeCfg.fastDispatch)
    {
        return false;
    }
    return !ps2x::runtime::GetGlobalRecompGate().eeKillSwitch.isTripped();
}

bool PS2Runtime::replaceFunction(uint32_t address, RecompiledFunction func)
{
    uint32_t slot = 0u;
    if (!generatedFunctionTableSlot(address, slot))
    {
        std::cerr << "[function-table] cannot replace guest PC 0x" << std::hex << address
                  << ": outside generated dense table [0x" << g_ps2RecompiledFunctionTableBase
                  << ", 0x" << g_ps2RecompiledFunctionTableEnd << ")"
                  << std::dec << std::endl;
        return false;
    }

    g_ps2RecompiledFunctionTable[slot] = func;
    // 改写基线稠密表时同步失效 S2 对应槽，防止旧指针残留
    m_fastDispatchTable.invalidate(address);
    return true;
}

bool PS2Runtime::hasFunction(uint32_t address) const
{
    // fastDispatch=0 时完全不查 S2 表，与 HEAD 逐项等价
    if (isEeFastDispatchActive() && m_fastDispatchTable.contains(address))
    {
        return true;
    }
    uint32_t slot = 0u;
    return generatedFunctionTableSlot(address, slot) && g_ps2RecompiledFunctionTable[slot] != nullptr;
}

PS2Runtime::RecompiledFunction PS2Runtime::lookupFunction(uint32_t address)
{
    pushDispatchPc(address);

    const bool fastActive = isEeFastDispatchActive();
    if (fastActive)
    {
        m_fastDispatchTable.setEnabled(true);
        if (RecompiledFunction cached = m_fastDispatchTable.lookup<RecompiledFunction>(address);
            cached != nullptr)
        {
            return cached;
        }
    }

    uint32_t slot = 0u;
    if (generatedFunctionTableSlot(address, slot))
    {
        RecompiledFunction fn = g_ps2RecompiledFunctionTable[slot];
        if (fn != nullptr)
        {
            if (fastActive)
            {
                // S2 未命中时回填基线稠密表函数指针
                m_fastDispatchTable.insert(address, fn, false);
            }
            return fn;
        }
    }

    std::cerr << "Error: No exact recompiled function for guest PC 0x" << std::hex << address
              << " tableBase=0x" << g_ps2RecompiledFunctionTableBase
              << " tableEnd=0x" << g_ps2RecompiledFunctionTableEnd
              << " codeRegion=" << (m_memory.isCodeAddress(address) ? "yes" : "no")
              << " trace=" << formatDispatchHistory()
              << std::dec << std::endl;

    static RecompiledFunction missingFunction = [](uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t badPc = ctx->pc;
        runtime->reportMissingFunction(rdram,
                                       ctx,
                                       badPc,
                                       0u,
                                       PS2Runtime::GuestBranchKind::IndirectJump,
                                       "dispatch");
    };

    return missingFunction;
}

PS2Runtime::RecompiledFunction PS2Runtime::resolveSchedulerFunction(const R5900Context &ctx,
                                                                    bool *outUsedPromoted)
{
    if (outUsedPromoted != nullptr)
    {
        *outUsedPromoted = false;
    }

    const uint32_t targetPc = ctx.pc;
    // 默认 0 开关：直接走原 lookupFunction，不触碰 S2 表与反馈 promoted 分支
    if (!isEeFastDispatchActive())
    {
        return lookupFunction(targetPc);
    }

    ps2x::feedback::RecompFeedbackEngine *const fb = m_feedbackEngine.get();
    const bool exlActive = (ctx.cop0_status & COP0_STATUS_EXL) != 0u;

    // 1) 优先查反馈引擎 promoted artifact（带延迟槽与 EXL 异常态守卫）
    if (fb != nullptr)
    {
        const uint64_t blockHash = makeEeBlockHash64(m_codeImageHash64, targetPc);
        const ps2x::feedback::PromotedArtifact *const artifact =
            fb->LookupPromoted(ps2x::feedback::BlockDomain::EeFunction, targetPc, blockHash);
        if (artifact != nullptr)
        {
            const bool guardOk = !ctx.in_delay_slot && !exlActive && artifact->fastEntryPtr != nullptr;
            if (guardOk)
            {
                pushDispatchPc(targetPc);
                auto promotedFn = reinterpret_cast<RecompiledFunction>(artifact->fastEntryPtr);
                m_fastDispatchTable.setEnabled(true);
                m_fastDispatchTable.insert(targetPc, promotedFn, true);
                if (outUsedPromoted != nullptr)
                {
                    *outUsedPromoted = true;
                }
                return promotedFn;
            }
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
        else
        {
            // promoted 未命中：记录回退后依次落入 S2 直映表 -> 现有稠密表
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
    }

    // 2) S2 直映表 -> 3) 现有稠密表（均在 lookupFunction 内完成）
    return lookupFunction(targetPc);
}

bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,
                                     R5900Context *ctx,
                                     uint32_t targetPc,
                                     uint32_t sourcePc,
                                     uint32_t fallthroughPc,
                                     GuestBranchKind kind,
                                     const char *debugName)
{
    ctx->pc = targetPc;
    const bool isCall = (kind == GuestBranchKind::DirectCall || kind == GuestBranchKind::IndirectCall);

    if (m_eeScheduler && m_eeScheduler->checkpointDue(EeScheduler::kGuestDispatchCycles))
    {
        return false;
    }

    ps2x::feedback::RecompFeedbackEngine *const fb = m_feedbackEngine.get();
    if (fb != nullptr)
    {
        m_eeDispatchCounter.fetch_add(1u, std::memory_order_relaxed);
    }

    if (!isCall)
    {
        if (!hasFunction(targetPc))
        {
            if (fb != nullptr)
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::ReservedOp);
            }
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }
        else if (fb != nullptr)
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               makeEeBlockHash64(m_codeImageHash64, targetPc),
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }

        ctx->pc = targetPc;
        return false;
    }

    if (!hasFunction(targetPc))
    {
        if (fb != nullptr)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::ReservedOp);
        }
        reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);

        const MissingFunctionPolicy policy = missingFunctionPolicy();

        if (policy == MissingFunctionPolicy::SkipCallDebug && isCall)
        {
            ctx->pc = fallthroughPc;
            return true;
        }

        if (policy == MissingFunctionPolicy::ContinueToTarget)
        {
            ctx->pc = targetPc;
            return false;
        }

        return false;
    }

    RecompiledFunction targetFn = nullptr;
    bool usedPromotedFastPath = false;
    const bool fastActive = isEeFastDispatchActive();
    const uint64_t blockHash = (fb != nullptr) ? makeEeBlockHash64(m_codeImageHash64, targetPc) : 0ull;
    const bool exlBefore = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;

    // 查询顺序：1) promoted artifact -> 2) S2 直映表 -> 3) 现有稠密表
    if (fb != nullptr)
    {
        const ps2x::feedback::PromotedArtifact *const artifact =
            fb->LookupPromoted(ps2x::feedback::BlockDomain::EeFunction, targetPc, blockHash);
        if (artifact != nullptr)
        {
            const bool guardOk = !ctx->in_delay_slot &&
                                 !exlBefore &&
                                 artifact->fastEntryPtr != nullptr;
            if (guardOk)
            {
                pushDispatchPc(targetPc);
                targetFn = reinterpret_cast<RecompiledFunction>(artifact->fastEntryPtr);
                usedPromotedFastPath = true;
                if (fastActive)
                {
                    m_fastDispatchTable.setEnabled(true);
                    m_fastDispatchTable.insert(targetPc, targetFn, true);
                }
            }
            else
            {
                fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                        targetPc,
                                        ps2x::feedback::FallbackReason::GuardReject);
            }
        }
        else if (fastActive)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuardReject);
        }
        else
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (targetFn == nullptr)
    {
        targetFn = lookupFunction(targetPc);
    }

    const uint32_t entryPc = ctx->pc;
    targetFn(rdram, ctx, this);

    if (fb != nullptr && usedPromotedFastPath)
    {
        const bool exlAfter = (ctx->cop0_status & COP0_STATUS_EXL) != 0u;
        if (!exlBefore && exlAfter)
        {
            fb->RecordBlockFallback(ps2x::feedback::BlockDomain::EeFunction,
                                    targetPc,
                                    ps2x::feedback::FallbackReason::GuestException);
            if (fastActive)
            {
                m_fastDispatchTable.invalidate(targetPc);
            }
        }
        else
        {
            fb->RecordBlockHit(ps2x::feedback::BlockDomain::EeFunction,
                               targetPc,
                               blockHash,
                               EeScheduler::kGuestDispatchCycles,
                               true,
                               true);
        }
    }

    if (isStopRequested() || ctx->pc == 0u)
    {
        return false;
    }

    if (ctx->pc == entryPc)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}

void PS2Runtime::notifyEeCodeModified() noexcept
{
    // SMC 代码页写/SYNCI 失效入口：O(1) 全表失效 S2 分派表，并沿 HEAD 原链路通知调度器与反馈引擎
    m_fastDispatchTable.invalidateAll();
    if (m_eeScheduler)
    {
        m_eeScheduler->markSmcDirty();
    }
    if (m_feedbackEngine)
    {
        m_feedbackEngine->NotifyCodeInvalidated();
    }
}