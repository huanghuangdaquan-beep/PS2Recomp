// ===== 补充段 2：ps2xRuntime/include/runtime/recomp_feedback.h 中 RecompFeedbackEngine 成员增量 =====
// 1) public 常量区新增内存硬上限（面向 3 MiB L3 / 12 GiB UMA 预算）：
    static constexpr size_t kMaxPromotedArtifactBytes = 2u * 1024u * 1024u; // 产物元数据/缓存上限 2 MiB
    static constexpr size_t kMaxTotalFeedbackBytes    = 4u * 1024u * 1024u; // 反馈子系统总预算上限 4 MiB

// 2) public 方法区新增 ApplyAction（语义别名）与 RevertAction（即时退化回退）及字节统计：
    SwitchDecisionStatus ApplyAction(AdaptiveActionId action,
                                     const HotSwitchableState &proposed,
                                     uint64_t currentFrame)
    {
        return TryApplyHotSwitch(action, proposed, currentFrame);
    }
    bool RevertAction(uint64_t currentFrame, bool freezeToBaseline = false) noexcept;
    size_t TotalPromotedBytes() const noexcept { return totalPromotedBytes_; }
    bool IsWorkerRunning() const noexcept { return workerStarted_; }

// 3) private 辅助与成员区新增：
    bool evictLruPromotedIfNeeded(uint32_t incomingBytes) noexcept;
    size_t totalPromotedBytes_ = 0u;
    std::atomic<bool> workerHasPending_{false};