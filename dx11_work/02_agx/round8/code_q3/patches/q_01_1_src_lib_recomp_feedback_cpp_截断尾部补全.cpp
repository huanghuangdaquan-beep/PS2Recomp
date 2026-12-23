// 落点：ps2xRuntime/src/lib/recomp_feedback.cpp（紧接 ExportBranchBiasFile() 之后至文件末尾）
bool RecompFeedbackEngine::isActionRequiresRestart(AdaptiveActionId action) const noexcept
{
    // >=100 为不可热切项（后端切换/HW_RT/异步线程模型/环大小/着色器语义/代码缓存/AVX2 ABI）
    return static_cast<uint8_t>(action) >= 100u;
}

bool RecompFeedbackEngine::checkMutexConstraints(AdaptiveActionId action,
                                                 const HotSwitchableState &proposed) const noexcept
{
    if (deviceLost_.load(std::memory_order_acquire)) return false;

    // compare 模式下强制同步，严禁放宽 asyncPull / 区域回拷 / 视觉缩放
    if (gsStaticCfg_.enableCompare)
    {
        if (action == AdaptiveActionId::AsyncPull && proposed.asyncPull) return false;
        if (action == AdaptiveActionId::RegionPresentPull && proposed.regionPresentPull) return false;
        if (action == AdaptiveActionId::PerfLadderScale && proposed.perfLadderActive) return false;
    }

    // BatcherV2 与旧 sameStateBatching 互斥；子参数依赖主开关已启用
    if (action == AdaptiveActionId::SameStateBatching && gsStaticCfg_.useBatcherV2 && proposed.sameStateBatching)
        return false;
    if (action == AdaptiveActionId::BatcherV2MaxPrims && !gsStaticCfg_.useBatcherV2)
        return false;
    if (action == AdaptiveActionId::BatchMaxPrims && !gsStaticCfg_.enableBatching)
        return false;
    return true;
}

SwitchDecisionStatus RecompFeedbackEngine::ApplyAction(AdaptiveActionId action,
                                                       const HotSwitchableState &proposed,
                                                       uint64_t currentFrame)
{
    return TryApplyHotSwitch(action, proposed, currentFrame);
}

SwitchDecisionStatus RecompFeedbackEngine::TryApplyHotSwitch(AdaptiveActionId action,
                                                             const HotSwitchableState &proposed,
                                                             uint64_t currentFrame)
{
    const WindowAggregate snapAgg = LastWindowAggregate();
    auto recordAudit = [this, currentFrame, action, &snapAgg](SwitchDecisionStatus st) {
        auditLog_.push_back(SwitchAuditRecord{currentFrame, action, st, snapAgg.p95FrameMs});
        return st;
    };

    if (frozenAtBaseline_.load(std::memory_order_acquire))
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (isActionRequiresRestart(action))
        return recordAudit(SwitchDecisionStatus::RejectedRequiresRestart);
    if (action == AdaptiveActionId::PerfLadderScale && !cfg_.allowVisualScaling)
        return recordAudit(SwitchDecisionStatus::RejectedSafetyBoundary);
    if (!checkMutexConstraints(action, proposed))
        return recordAudit(SwitchDecisionStatus::RejectedMutexConstraint);

    const size_t actIdx = static_cast<size_t>(action);
    if (currentFrame < actionCooldownUntil_[actIdx])
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (lastSwitchFrame_ > 0ull && (currentFrame - lastSwitchFrame_) < cfg_.switchCooldownFrames)
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    if (currentFrame - switchRateWindowStart_ >= 3600ull)
    {
        switchRateWindowStart_ = currentFrame;
        switchesInLast3600_ = 0u;
    }
    if (switchesInLast3600_ >= cfg_.maxSwitchesPer3600Frames)
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);

    // 夹紧合法区间并通过双缓冲无锁发布给模拟线程与 GS 线程
    previousState_ = activeState_;
    activeState_ = proposed;
    activeState_.batchMaxPrims = std::clamp(activeState_.batchMaxPrims, 1u, 256u);
    activeState_.batcherV2MaxPrims = std::clamp(activeState_.batcherV2MaxPrims, 1u, 1024u);
    activeState_.eeSliceBudget = std::clamp(activeState_.eeSliceBudget, 256u, 4096u);
    publishHotState(activeState_);

    inVerifyWindow_ = true;
    pendingVerifyAction_ = action;
    verifyStartFrame_ = currentFrame;
    preSwitchP95Ms_ = snapAgg.p95FrameMs;
    preSwitchMaxMs_ = snapAgg.maxFrameMs;
    preSwitchFallbacks_ = snapAgg.totalFallbackCount;

    lastSwitchFrame_ = currentFrame;
    ++switchesInLast3600_;
    switchesAppliedTotal_.fetch_add(1u, std::memory_order_relaxed);
    return recordAudit(SwitchDecisionStatus::Applied);
}

bool RecompFeedbackEngine::RevertAction(uint64_t currentFrame) noexcept
{
    if (!inVerifyWindow_)
    {
        activeState_ = baselineState_;
        publishHotState(activeState_);
        return false;
    }

    // 自动回滚到动作前状态，并施加 1x/2x/4x/8x 指数退避冷却
    activeState_ = previousState_;
    publishHotState(activeState_);
    ++rollbackCount_;

    const size_t actIdx = static_cast<size_t>(pendingVerifyAction_);
    const uint32_t lvl = std::min(actionBackoffLevel_[actIdx], 3u);
    actionCooldownUntil_[actIdx] = currentFrame +
        (static_cast<uint64_t>(cfg_.demoteCooldownFrames) << lvl);
    actionBackoffLevel_[actIdx] = lvl + 1u;

    const WindowAggregate snapAgg = LastWindowAggregate();
    auditLog_.push_back(SwitchAuditRecord{
        currentFrame, pendingVerifyAction_,
        SwitchDecisionStatus::RolledBackDegraded, snapAgg.p95FrameMs});

    if (rollbackCount_ >= cfg_.maxRollbacksBeforeFreeze)
    {
        activeState_ = baselineState_;
        publishHotState(activeState_);
        frozenAtBaseline_.store(true, std::memory_order_release);
    }
    inVerifyWindow_ = false;
    return true;
}

void RecompFeedbackEngine::evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept
{
    if (!inVerifyWindow_) return;
    if (agg.endFrameIndex < verifyStartFrame_ + cfg_.verifyWindowFrames) return;

    const bool p95Degraded = (preSwitchP95Ms_ > 0.1f) && (agg.p95FrameMs > preSwitchP95Ms_ * cfg_.p95DegradeRatio);
    const bool maxDegraded = (preSwitchMaxMs_ > 0.1f) && (agg.maxFrameMs > preSwitchMaxMs_ * cfg_.maxFrameDegradeRatio);
    const bool fbSpiked = agg.totalFallbackCount > (preSwitchFallbacks_ + 8ull);

    if (p95Degraded || maxDegraded || fbSpiked)
    {
        (void)RevertAction(agg.endFrameIndex);
    }
    else
    {
        uint64_t expectedZero = 0ull;
        convergenceFrame_.compare_exchange_strong(expectedZero, agg.endFrameIndex, std::memory_order_relaxed);
        inVerifyWindow_ = false;
    }
}

ProfilingSnapshot RecompFeedbackEngine::CaptureProfilingSnapshot() const noexcept
{
    ProfilingSnapshot ps{};
    ps.totalFrames = completedFrames_.load(std::memory_order_acquire);
    ps.convergenceFrame = convergenceFrame_.load(std::memory_order_relaxed);
    ps.lastTickOverheadUs = lastTickOverheadUs_.load(std::memory_order_relaxed);
    ps.maxTickOverheadUs = maxTickOverheadUs_.load(std::memory_order_relaxed);
    ps.promotedEntries = promotedCount_;
    ps.lruEvictions = lruEvictions_;
    ps.switchesApplied = switchesAppliedTotal_.load(std::memory_order_relaxed);
    ps.rollbackCount = rollbackCount_;
    ps.frozenAtBaseline = frozenAtBaseline_.load(std::memory_order_acquire);

    const uint64_t nowUs = SteadyNowUs();
    const uint64_t wallUs = (initWallTimeUs_ > 0ull && nowUs > initWallTimeUs_) ? (nowUs - initWallTimeUs_) : 1ull;
    ps.workerCpuPercentOneCore =
        (static_cast<double>(workerCpuTimeUs_.load(std::memory_order_relaxed)) * 100.0) / static_cast<double>(wallUs);

    uint64_t memBytes = sizeof(*this);
    if (hotTable_ != nullptr) memBytes += sizeof(*hotTable_);
    if (frameRing_ != nullptr) memBytes += sizeof(*frameRing_);
    memBytes += promotedArtifactBytes_;
    ps.estimatedMemoryBytes = memBytes;
    return ps;
}

} // namespace ps2x::feedback