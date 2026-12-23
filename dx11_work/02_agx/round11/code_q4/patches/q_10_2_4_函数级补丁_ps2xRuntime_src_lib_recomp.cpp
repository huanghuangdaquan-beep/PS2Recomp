void RecompFeedbackEngine::NotifyCodeInvalidated() noexcept
{
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);
    for (auto &e : hotTable_)
    {
        e.inDirtyCandidateList = 0u;
        if (e.state == HotBlockState::Promoted || e.state == HotBlockState::Promoting)
        {
            const PromotedArtifact *oldPtr = e.promoted.exchange(nullptr, std::memory_order_acq_rel);
            detachOwnedArtifact(oldPtr);
            e.tier = ExecutionTier::Tier0Baseline;
            e.state = HotBlockState::Cold;
        }
    }
    dirtyCandidateCount_ = 0u;
    incrementalEvalCursor_ = 0u;
    promotedCount_ = 0u;
    totalPromotedBytes_ = 0u;
}