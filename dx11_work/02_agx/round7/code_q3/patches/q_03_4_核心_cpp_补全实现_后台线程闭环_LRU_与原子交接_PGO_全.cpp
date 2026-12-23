// ===== 落点：ps2xRuntime/src/lib/recomp_feedback.cpp =====
// 包含以下完整替换/新增函数：Reset, findOrInsertEntry, RecordBlockFallback, LookupPromoted,
// enqueuePromotionRequest, workerThreadMain, evictLruPromotedIfNeeded,
// CommitReadyPromotionsOnMainThread, NotifyCodeInvalidated,
// SavePgoProfile, LoadPgoProfileAndSeed, RevertAction, evaluateAdaptivePolicy

void RecompFeedbackEngine::Reset(uint64_t newCodeImageHash64)
{
    codeImageHash64_ = newCodeImageHash64;
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);

    frameRingWrite_ = 0u;
    frameRingCount_ = 0u;
    totalFrames_ = 0ull;
    framesSinceWindow_ = 0u;
    framesSinceDecay_ = 0u;
    windowTotalCycles_ = 0ull;
    lastAggregate_ = WindowAggregate{};

    for (auto &e : hotTable_)
    {
        e.Clear();
    }
    activeHotEntries_ = 0u;
    promotedCount_ = 0u;
    totalPromotedBytes_ = 0u;
    workerHasPending_.store(false, std::memory_order_release);
    ownedArtifacts_.clear();
    retiredArtifacts_.clear();

    activeState_ = baselineState_;
    previousState_ = baselineState_;
    inVerifyWindow_ = false;
    lastSwitchFrame_ = 0ull;
    switchesInLast3600_ = 0u;
    switchRateWindowStart_ = 0ull;
    rollbackCount_ = 0u;
    frozenAtBaseline_ = false;
    actionCooldownUntil_.fill(0ull);
    actionBackoffLevel_.fill(0u);
    auditLog_.clear();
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
            ++activeHotEntries_;
            return &e;
        }
        if (e.domain == domain && e.pcOrKey == pcOrKey && e.codeEpoch == epoch)
        {
            if (e.codeHash64 == 0ull) e.codeHash64 = codeHash64;
            return &e;
        }
        if (firstColdEvictable == nullptr &&
            (e.state == HotBlockState::Cold || e.codeEpoch != epoch) &&
            e.hitCount < 4u)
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
        return firstColdEvictable;
    }
    return nullptr;
}

void RecompFeedbackEngine::RecordBlockFallback(BlockDomain domain,
                                               uint32_t pcOrKey,
                                               FallbackReason /*reason*/) noexcept
{
    if (!IsEnabled()) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty) return;
        if (e.domain == domain && e.pcOrKey == pcOrKey && e.codeEpoch == epoch)
        {
            if (e.fallbackCount < UINT16_MAX) ++e.fallbackCount;

            if (e.state == HotBlockState::Promoted &&
                e.fallbackCount >= cfg_.maxPromotedFallbacks)
            {
                // 原子置空快路径指针，后续命中立即回退基线
                const PromotedArtifact *oldPtr = e.promoted.exchange(nullptr, std::memory_order_acq_rel);
                if (oldPtr != nullptr && totalPromotedBytes_ >= oldPtr->estimatedByteSize)
                {
                    totalPromotedBytes_ -= oldPtr->estimatedByteSize;
                }
                e.tier = ExecutionTier::Tier0Baseline;
                if (promotedCount_ > 0u) --promotedCount_;
                ++e.demotionCount;

                if (e.demotionCount >= cfg_.maxDemotionsBeforeBlacklist)
                {
                    e.state = HotBlockState::Blacklisted;
                }
                else
                {
                    e.state = HotBlockState::Cooldown;
                    e.cooldownUntilFrame = static_cast<uint32_t>(totalFrames_) + cfg_.demoteCooldownFrames;
                }
            }
            return;
        }
    }
}

const PromotedArtifact *RecompFeedbackEngine::LookupPromoted(BlockDomain domain,
                                                             uint32_t pcOrKey,
                                                             uint64_t codeHash64) const noexcept
{
    if (!IsEnabled()) return nullptr;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    const size_t start = hashSlot(domain, pcOrKey, epoch);
    for (size_t probe = 0; probe < 16u; ++probe)
    {
        const HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
        if (e.state == HotBlockState::Empty) return nullptr;
        if (e.domain == domain && e.pcOrKey == pcOrKey && e.codeEpoch == epoch)
        {
            // acquire 语义读取安全点发布的不可变产物指针
            const PromotedArtifact *art = e.promoted.load(std::memory_order_acquire);
            if (e.state == HotBlockState::Promoted &&
                art != nullptr &&
                art->codeHash64 == codeHash64 &&
                art->configEpoch == configEpoch_.load(std::memory_order_relaxed))
            {
                return art;
            }
            return nullptr;
        }
    }
    return nullptr;
}

void RecompFeedbackEngine::enqueuePromotionRequest(const HotBlockEntry &entry,
                                                   ExecutionTier targetTier) noexcept
{
    PromotionRequest req{};
    req.key = entry.Key();
    req.codeHash64 = entry.codeHash64;
    req.configEpoch = configEpoch_.load(std::memory_order_relaxed);
    req.targetTier = targetTier;

    if (requestQueue_.TryPush(std::move(req)))
    {
        workerHasPending_.store(true, std::memory_order_release);
        workerWakeCv_.notify_one();
    }
}

void RecompFeedbackEngine::workerThreadMain()
{
#ifdef _WIN32
    // 低优先级运行，保证 2C4T 下不抢占主模拟线程与 GS 渲染线程
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif

    while (!workerStop_.load(std::memory_order_acquire))
    {
        PromotionRequest req{};
        bool didWork = false;

        for (uint32_t i = 0; i < cfg_.maxWorkerBatchPerTick; ++i)
        {
            if (!requestQueue_.TryPop(req)) break;
            didWork = true;

            // 过期 epoch 请求直接跳过
            if (req.key.codeEpoch != codeEpoch_.load(std::memory_order_acquire) ||
                req.configEpoch != configEpoch_.load(std::memory_order_acquire))
            {
                continue;
            }

            if (builder_)
            {
                std::unique_ptr<PromotedArtifact> art = builder_(req);
                if (art != nullptr)
                {
                    // 单写者推入 readyQueue_；队列满则丢弃由后续窗口重试
                    (void)readyQueue_.TryPush(std::move(art));
                }
            }
        }

        if (!didWork)
        {
            workerHasPending_.store(false, std::memory_order_release);
            std::unique_lock<std::mutex> lk(workerWakeMutex_);
            // 检查 workerStop_ 或新入队标志，消除丢失唤醒同时保持空闲 0% CPU
            workerWakeCv_.wait_for(lk, std::chrono::milliseconds(50), [this]() {
                return workerStop_.load(std::memory_order_acquire) ||
                       workerHasPending_.load(std::memory_order_acquire);
            });
        }
    }
}

bool RecompFeedbackEngine::evictLruPromotedIfNeeded(uint32_t incomingBytes) noexcept
{
    while (promotedCount_ >= cfg_.maxPromotedCacheEntries ||
           (totalPromotedBytes_ + incomingBytes) > kMaxPromotedArtifactBytes)
    {
        HotBlockEntry *oldest = nullptr;
        for (auto &e : hotTable_)
        {
            if (e.state != HotBlockState::Promoted) continue;
            if (oldest == nullptr || e.lastHitFrame < oldest->lastHitFrame)
            {
                oldest = &e;
            }
        }
        if (oldest == nullptr) return false;

        const PromotedArtifact *oldPtr = oldest->promoted.exchange(nullptr, std::memory_order_acq_rel);
        if (oldPtr != nullptr && totalPromotedBytes_ >= oldPtr->estimatedByteSize)
        {
            totalPromotedBytes_ -= oldPtr->estimatedByteSize;
        }
        oldest->tier = ExecutionTier::Tier0Baseline;
        oldest->state = HotBlockState::Cold;
        if (promotedCount_ > 0u) --promotedCount_;
    }
    return (totalPromotedBytes_ + incomingBytes) <= kMaxPromotedArtifactBytes;
}

uint32_t RecompFeedbackEngine::CommitReadyPromotionsOnMainThread() noexcept
{
    // 安全点：统一释放上一安全点退役的产物（主线程单写者无悬空指针风险）
    retiredArtifacts_.clear();

    uint32_t committed = 0u;
    const uint32_t curCodeEpoch = codeEpoch_.load(std::memory_order_relaxed);
    const uint64_t curCfgEpoch = configEpoch_.load(std::memory_order_relaxed);

    std::unique_ptr<PromotedArtifact> art;
    while (readyQueue_.TryPop(art))
    {
        if (art == nullptr) continue;

        if (art->key.codeEpoch != curCodeEpoch ||
            art->configEpoch != curCfgEpoch ||
            !evictLruPromotedIfNeeded(art->estimatedByteSize))
        {
            retireOldArtifact(std::move(art));
            continue;
        }

        const size_t start = hashSlot(art->key.domain, art->key.pcOrKey, curCodeEpoch);
        bool bound = false;
        for (size_t probe = 0; probe < 16u; ++probe)
        {
            HotBlockEntry &e = hotTable_[(start + probe) & (kHotTableCapacity - 1u)];
            if (e.state == HotBlockState::Empty) break;
            if (e.Key() == art->key && e.state == HotBlockState::Promoting)
            {
                const PromotedArtifact *rawPtr = art.get();
                const uint32_t sz = rawPtr->estimatedByteSize;
                ownedArtifacts_.push_back(std::move(art));
                // 原子指针 release 发布，确保产物字段对所有读者可见
                e.tier = rawPtr->tier;
                e.state = HotBlockState::Promoted;
                e.promoted.store(rawPtr, std::memory_order_release);
                ++promotedCount_;
                totalPromotedBytes_ += sz;
                ++committed;
                bound = true;
                break;
            }
        }

        if (!bound && art != nullptr)
        {
            retireOldArtifact(std::move(art));
        }
    }
    return committed;
}

void RecompFeedbackEngine::NotifyCodeInvalidated() noexcept
{
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);
    for (auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Promoted || e.state == HotBlockState::Promoting)
        {
            e.promoted.store(nullptr, std::memory_order_release);
            e.tier = ExecutionTier::Tier0Baseline;
            e.state = HotBlockState::Cold;
        }
    }
    promotedCount_ = 0u;
    totalPromotedBytes_ = 0u;
}

bool RecompFeedbackEngine::SavePgoProfile(const std::string &path) const
{
    std::vector<PgoProfileRecord> records;
    records.reserve(256u);

    for (const auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Empty || e.hitCount == 0u) continue;
        PgoProfileRecord r{};
        r.domain = static_cast<uint8_t>(e.domain);
        r.recommendedTier = static_cast<uint8_t>(e.tier);
        r.pcOrKey = e.pcOrKey;
        r.codeHash64 = e.codeHash64;
        r.hitCount = e.hitCount;
        r.branchTaken = e.branchTaken;
        r.branchNotTaken = e.branchNotTaken;
        r.fallbackCount = e.fallbackCount;
        r.totalCycles = e.totalCycles;
        records.push_back(r);
    }

    PgoFileHeader hdr{};
    std::memcpy(hdr.magic, kPgoMagic, sizeof(kPgoMagic));
    hdr.version = kPgoVersion;
    hdr.flags = 0u;
    hdr.codeImageHash64 = codeImageHash64_;
    hdr.totalFrames = totalFrames_;
    hdr.windowCount = static_cast<uint32_t>(totalFrames_ / std::max(1u, cfg_.windowFrames));
    hdr.entryCount = static_cast<uint32_t>(records.size());
    hdr.payloadCrc32 = 0u;
    hdr.reserved = 0u;

    // 对头字段（payloadCrc32 置零态）+ 负载全量计算 CRC32，防止空表或头篡改漏检
    std::vector<uint8_t> crcBuf(sizeof(hdr) + records.size() * sizeof(PgoProfileRecord));
    std::memcpy(crcBuf.data(), &hdr, sizeof(hdr));
    if (!records.empty())
    {
        std::memcpy(crcBuf.data() + sizeof(hdr), records.data(),
                    records.size() * sizeof(PgoProfileRecord));
    }
    hdr.payloadCrc32 = ComputeCrc32(crcBuf.data(), crcBuf.size());

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (!records.empty())
    {
        ofs.write(reinterpret_cast<const char *>(records.data()),
                  static_cast<std::streamsize>(records.size() * sizeof(PgoProfileRecord)));
    }
    return ofs.good();
}

bool RecompFeedbackEngine::LoadPgoProfileAndSeed(const std::string &path)
{
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) return false;

    PgoFileHeader hdr{};
    ifs.read(reinterpret_cast<char *>(&hdr), sizeof(hdr));
    if (!ifs.good()) return false;

    if (std::memcmp(hdr.magic, kPgoMagic, sizeof(kPgoMagic)) != 0 ||
        hdr.version != kPgoVersion ||
        hdr.codeImageHash64 != codeImageHash64_ ||
        hdr.entryCount > kHotTableCapacity)
    {
        return false;
    }

    std::vector<PgoProfileRecord> records(hdr.entryCount);
    if (hdr.entryCount > 0u)
    {
        ifs.read(reinterpret_cast<char *>(records.data()),
                 static_cast<std::streamsize>(records.size() * sizeof(PgoProfileRecord)));
        if (!ifs.good()) return false;
    }

    // 复算头+负载全量 CRC32
    PgoFileHeader verifyHdr = hdr;
    verifyHdr.payloadCrc32 = 0u;
    std::vector<uint8_t> crcBuf(sizeof(verifyHdr) + records.size() * sizeof(PgoProfileRecord));
    std::memcpy(crcBuf.data(), &verifyHdr, sizeof(verifyHdr));
    if (!records.empty())
    {
        std::memcpy(crcBuf.data() + sizeof(verifyHdr), records.data(),
                    records.size() * sizeof(PgoProfileRecord));
    }
    if (ComputeCrc32(crcBuf.data(), crcBuf.size()) != hdr.payloadCrc32)
    {
        return false;
    }

    for (const auto &r : records)
    {
        if (r.domain > static_cast<uint8_t>(BlockDomain::Vu1MicroBlock)) continue;
        HotBlockEntry *e = findOrInsertEntry(static_cast<BlockDomain>(r.domain),
                                             r.pcOrKey,
                                             r.codeHash64);
        if (e == nullptr) continue;
        e->hitCount = r.hitCount;
        e->totalCycles = r.totalCycles;
        e->branchTaken = r.branchTaken;
        e->branchNotTaken = r.branchNotTaken;
        if (r.hitCount >= cfg_.hotMinHits && r.fallbackCount == 0u)
        {
            e->state = HotBlockState::Candidate;
        }
    }
    return true;
}

bool RecompFeedbackEngine::RevertAction(uint64_t currentFrame, bool freezeToBaseline) noexcept
{
    if (!inVerifyWindow_ && !freezeToBaseline) return false;

    activeState_ = freezeToBaseline ? baselineState_ : previousState_;
    ++rollbackCount_;

    const size_t actIdx = static_cast<size_t>(pendingVerifyAction_);
    if (actIdx < actionCooldownUntil_.size())
    {
        const uint32_t lvl = std::min(actionBackoffLevel_[actIdx], 3u);
        actionCooldownUntil_[actIdx] = currentFrame +
            (static_cast<uint64_t>(cfg_.demoteCooldownFrames) << lvl);
        actionBackoffLevel_[actIdx] = lvl + 1u;
    }

    auditLog_.push_back(SwitchAuditRecord{
        currentFrame, pendingVerifyAction_,
        SwitchDecisionStatus::RolledBackDegraded, lastAggregate_.p95FrameMs});

    if (freezeToBaseline || rollbackCount_ >= cfg_.maxRollbacksBeforeFreeze)
    {
        activeState_ = baselineState_;
        frozenAtBaseline_ = true;
    }
    inVerifyWindow_ = false;
    return true;
}

void RecompFeedbackEngine::evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept
{
    if (!inVerifyWindow_) return;
    if (agg.endFrameIndex < verifyStartFrame_ + cfg_.verifyWindowFrames) return;

    const bool p95Degraded = (preSwitchP95Ms_ > 0.1f) &&
                             (agg.p95FrameMs > preSwitchP95Ms_ * cfg_.p95DegradeRatio);
    const bool maxDegraded = (preSwitchMaxMs_ > 0.1f) &&
                             (agg.maxFrameMs > preSwitchMaxMs_ * cfg_.maxFrameDegradeRatio);
    const bool fbSpiked = agg.totalFallbackCount > (preSwitchFallbacks_ + 8ull);

    if (p95Degraded || maxDegraded || fbSpiked)
    {
        (void)RevertAction(agg.endFrameIndex, false);
    }
    else
    {
        inVerifyWindow_ = false;
    }
}