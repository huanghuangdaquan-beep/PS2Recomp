void RecompFeedbackEngine::applyLazyDecayToEntry(HotBlockEntry &e) noexcept
{
    // 无符号 16 位模差计算经过的衰减窗口数，O(1) 完成等价指数衰减
    const uint16_t delta = static_cast<uint16_t>(decayGeneration_ - e.lastDecayGen);
    if (delta > 0u)
    {
        const uint32_t shift = (delta >= 31u) ? 31u : static_cast<uint32_t>(delta);
        e.hitCount >>= shift;
        e.totalCycles >>= shift;
        e.branchTaken >>= shift;
        e.branchNotTaken >>= shift;
        e.lastDecayGen = decayGeneration_;
    }
    // 冷却到期即时恢复为 Cold，不依赖 300 帧全表扫描
    if (e.state == HotBlockState::Cooldown &&
        static_cast<uint32_t>(totalFrames_) >= e.cooldownUntilFrame)
    {
        e.state = HotBlockState::Cold;
        e.fallbackCount = 0u;
    }
}

void RecompFeedbackEngine::markDirtyCandidate(size_t slotIdx, HotBlockEntry &e) noexcept
{
    if (e.inDirtyCandidateList != 0u) return;
    if (dirtyCandidateCount_ >= kHotTableCapacity) return;
    dirtyCandidateSlots_[dirtyCandidateCount_++] = static_cast<uint16_t>(slotIdx);
    e.inDirtyCandidateList = 1u;
}

HotBlockEntry *RecompFeedbackEngine::findOrInsertEntry(BlockDomain domain,
                                                       uint32_t pcOrKey,
                                                       uint64_t codeHash64) noexcept
{
    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    HotBlockEntry *firstColdEvictable = nullptr;

    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty)
        {
            e.Clear();
            e.domain = domain;
            e.pcOrKey = pcOrKey;
            e.codeEpoch = epoch;
            e.codeHash64 = codeHash64;
            e.state = HotBlockState::Cold;
            e.tier = ExecutionTier::Tier0Baseline;
            e.lastDecayGen = decayGeneration_; // 新槽位对齐当前衰减代数，防止首次命中误衰减
            ++activeHotEntries_;
            return &e;
        }
        if (e.domain == domain && e.pcOrKey == pcOrKey && e.codeEpoch == epoch)
        {
            if (e.codeHash64 == 0ull) e.codeHash64 = codeHash64;
            return &e;
        }
        const bool staleEpoch = (e.codeEpoch != epoch);
        if (firstColdEvictable == nullptr &&
            (staleEpoch || e.state == HotBlockState::Cold) &&
            (staleEpoch || e.hitCount < 4u))
        {
            firstColdEvictable = &e;
        }
    }

    if (firstColdEvictable != nullptr)
    {
        firstColdEvictable->Clear();
        firstColdEvictable->domain = domain;
        firstColdEvictable->pcOrKey = pcOrKey;
        firstColdEvictable->codeEpoch = epoch;
        firstColdEvictable->codeHash64 = codeHash64;
        firstColdEvictable->state = HotBlockState::Cold;
        firstColdEvictable->tier = ExecutionTier::Tier0Baseline;
        firstColdEvictable->lastDecayGen = decayGeneration_;
        return firstColdEvictable;
    }
    return nullptr;
}

void RecompFeedbackEngine::RecordBlockHit(BlockDomain domain,
                                          uint32_t pcOrKey,
                                          uint64_t codeHash64,
                                          uint64_t cycles,
                                          bool hasBranch,
                                          bool branchTaken) noexcept
{
    if (!IsEnabled()) return;

    HotBlockEntry *e = findOrInsertEntry(domain, pcOrKey, codeHash64);
    if (e == nullptr) return;

    if (cfg_.enableIncrementalTick)
    {
        applyLazyDecayToEntry(*e);
    }

    ++e->hitCount;
    e->totalCycles += cycles;
    e->lastHitFrame = static_cast<uint32_t>(totalFrames_);
    windowTotalCycles_ += cycles;

    if (hasBranch)
    {
        if (branchTaken) ++e->branchTaken;
        else ++e->branchNotTaken;
    }

    // 增量模式：仅在跨越最低命中阈值且处于可提升态时记入脏候选表，冷尾块零入队
    if (cfg_.enableIncrementalTick &&
        e->inDirtyCandidateList == 0u &&
        (e->state == HotBlockState::Cold || e->state == HotBlockState::Candidate) &&
        e->hitCount >= cfg_.hotMinHits)
    {
        const size_t slotIdx = static_cast<size_t>(e - hotTable_.data());
        markDirtyCandidate(slotIdx, *e);
    }
}

void RecompFeedbackEngine::evaluateHotCandidatesIncremental(uint32_t *outScannedSlots) noexcept
{
    if (!workerStarted_ || promotedCount_ >= cfg_.maxPromotedCacheEntries || dirtyCandidateCount_ == 0u)
    {
        return;
    }

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const uint32_t budget = std::min<uint32_t>(
        cfg_.incrementalScanBudget,
        static_cast<uint32_t>(dirtyCandidateCount_));
    uint32_t dispatched = 0u;
    uint32_t scanned = 0u;

    while (scanned < budget && dirtyCandidateCount_ > 0u && dispatched < cfg_.maxWorkerBatchPerTick)
    {
        if (incrementalEvalCursor_ >= dirtyCandidateCount_)
        {
            incrementalEvalCursor_ = 0u;
        }

        const size_t idx = incrementalEvalCursor_;
        const uint16_t slotIdx = dirtyCandidateSlots_[idx];
        HotBlockEntry &e = hotTable_[slotIdx];
        ++scanned;

        applyLazyDecayToEntry(e);

        // 已提升/正在提升/黑名单/过期 epoch/已跌破命中阈值：O(1) swap-pop 移出脏表
        const bool removable =
            (e.inDirtyCandidateList == 0u) ||
            (e.codeEpoch != epoch) ||
            (e.state != HotBlockState::Cold && e.state != HotBlockState::Candidate) ||
            (e.state == HotBlockState::Cold && e.hitCount < cfg_.hotMinHits);

        if (removable)
        {
            e.inDirtyCandidateList = 0u;
            dirtyCandidateSlots_[idx] = dirtyCandidateSlots_[dirtyCandidateCount_ - 1u];
            --dirtyCandidateCount_;
            continue;
        }

        if (static_cast<uint32_t>(totalFrames_) < e.cooldownUntilFrame)
        {
            ++incrementalEvalCursor_;
            continue;
        }

        const uint32_t fbPermille = (e.hitCount > 0u)
            ? static_cast<uint32_t>((static_cast<uint64_t>(e.fallbackCount) * 1000ull) / e.hitCount)
            : 0u;
        if (fbPermille >= cfg_.maxFallbackPermille)
        {
            ++incrementalEvalCursor_;
            continue;
        }

        const uint64_t sharePermille = (windowTotalCycles_ > 0ull)
            ? (e.totalCycles * 1000ull) / windowTotalCycles_
            : 0ull;

        const bool isHot = (e.hitCount >= cfg_.hotMinHits) &&
                           (e.totalCycles >= cfg_.hotMinCycles ||
                            sharePermille >= cfg_.hotCycleSharePermille);

        if (isHot || e.state == HotBlockState::Candidate)
        {
            const ExecutionTier targetTier = (e.totalCycles >= cfg_.hotMinCycles * 4ull)
                ? ExecutionTier::Tier2Fused
                : ExecutionTier::Tier1FastPath;
            e.state = HotBlockState::Promoting;
            e.inDirtyCandidateList = 0u;
            dirtyCandidateSlots_[idx] = dirtyCandidateSlots_[dirtyCandidateCount_ - 1u];
            --dirtyCandidateCount_;
            enqueuePromotionRequest(e, targetTier);
            ++dispatched;
            continue;
        }

        ++incrementalEvalCursor_;
    }

    if (outScannedSlots != nullptr)
    {
        *outScannedSlots = scanned;
    }
}