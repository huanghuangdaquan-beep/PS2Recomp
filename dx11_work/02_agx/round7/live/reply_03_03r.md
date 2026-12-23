生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 审查你在上一轮编写的代码
模型输出:
### 核对结论与本轮收口裁决

对上一轮 4 个文件逐项核对后，定位出 **5 处必须闭合的缺口/编译隐患**，其余部分均**已实现，无需改动**：

1. **`HotBlockEntry` 尺寸静态断言隐患（编译失败点）**：上一轮 `HotBlockKey`（12B + 4B 对齐填充）+ 后续成员总计 72B，在 `alignas(64)` 下会膨胀为 128B，触发 `static_assert(sizeof(HotBlockEntry) == 64)` 失败；同时 `promoted` 为普通裸指针，未满足单写者 `release` / 读者 `acquire` 原子指针交换口径。本轮重排字段为精确 64B，并将 `promoted` 升级为 `std::atomic<const PromotedArtifact *>`。
2. **缺失显式 `RevertAction` 外部回退入口**：上一轮仅在内部 `evaluateAdaptivePolicy` 中回退，未暴露 `RevertAction()` 供外部比对失配/异常立即触发回退。本轮补齐公开 `RevertAction()`，并给出 `ApplyAction` 语义等价入口。
3. **提升缓存字节预算与 LRU 淘汰未闭合**：上一轮仅限制条目数（512），未按 `estimatedByteSize` 强制执行 2 MiB 产物字节上限，也未实现满容 LRU 淘汰。本轮补齐 `kMaxPromotedArtifactBytes`、`totalPromotedBytes_` 与 `evictLruPromotedIfNeeded()`。
4. **后台线程条件变量丢失唤醒风险**：上一轮 `workerThreadMain` 的 `wait_for` 谓词仅检查 `workerStop_`，未检查 `workerHasPending_`。本轮补齐 `workerHasPending_` 原子标志，消除丢失唤醒同时保持空闲 0% CPU。
5. **PGO 校验与 Selfcheck 入口收口**：PGO CRC32 升级为覆盖头字段+负载（防空表或头篡改漏检）；Selfcheck 补齐可嵌入 CTest 的 `RunRecompFeedbackSelfcheck()` 入口、`< 200 us` 开销断言与 `RecordBlockFallback` 降级→冷却→黑名单链路断言。

---

### 1. 头文件与实现一致性核对表

| 模块 / 方法 | 上一轮状态 | 本轮处理 |
|---|---|---|
| `RecompFeedbackConfig` / `LoadRecompFeedbackConfigFromEnv()` | **已实现，无需改动** | 沿用，无接口变更 |
| `FrameTelemetrySample` / `WindowAggregate` / `SpscRingQueue` | **已实现，无需改动** | 精确 64B，已核对 |
| `Initialize` / `Shutdown` / `Reset` / `IsEnabled` | 已实现 | 补齐 `totalPromotedBytes_`、`workerHasPending_` 复位 |
| `RecordFrameAndTick` | **已实现，无需改动** | 沿用；聚合开销写入 `lastAggregate_.overheadUs` |
| `RecordBlockHit` / `RecordBlockFallback` | 已实现 | 适配重排后的 `HotBlockEntry` 原子指针 `store(nullptr, release)` |
| `LookupPromoted` | 已实现 | 升级为 `e.promoted.load(std::memory_order_acquire)` |
| `CommitReadyPromotionsOnMainThread` / `workerThreadMain` | 缺字节上限、LRU 与唤醒标志 | **本轮给出完整替换实现** |
| `SavePgoProfile` / `LoadPgoProfileAndSeed` / `ExportSymbolOrderFile` | 缺头字段 CRC 覆盖 | **本轮升级全头+负载 CRC32 校验** |
| `TryApplyHotSwitch` (`ApplyAction`) / `RevertAction` / `evaluateAdaptivePolicy` | 缺公开 `RevertAction` | **本轮补齐 `RevertAction` 与 `ApplyAction` 完整实现** |
| `ComputeCrc32` | **已实现，无需改动** | 沿用 IEEE 802.3 多项式实现 |

---

### 2. 四处接线补丁引用字段/枚举核对清单

以下类型与字段全部定义于 `include/runtime/recomp_feedback.h`（`namespace ps2x::feedback`）与 `include/runtime/recomp_feedback_config.h`：

| 引用位置 | 类型 / 字段 | 精确类型与默认值 | Env 读取落点 | 状态 |
|---|---|---|---|---|
| `ps2_runtime.cpp` / `ps2_vu1_core.cpp` | `BlockDomain` | `enum class BlockDomain : uint8_t { EeFunction=0, EeBasicBlock=1, Vu1MicroBlock=2 }` | 运行期静态标识 | **已实现，无需改动** |
| `ps2_runtime.cpp` / `ps2_vu1_core.cpp` | `FallbackReason` | `enum class FallbackReason : uint8_t { None=0, GuardReject=1, ReservedOp=2, ConflictOrHazard=3, GuestException=4, UnsupportedBlendOrClut=5, CompareForcedSync=6 }` | 运行期事件分类 | **已实现，无需改动** |
| `EeScheduler.cpp` | `HotSwitchableState::eeSliceBudget` | `uint32_t = 1024u`（钳制 `[256, 4096]`） | `PS2X_FEEDBACK_EE_SLICE`（`LoadRecompFeedbackConfigFromEnv`） | **已实现，无需改动** |
| GS DX11 `Present` | `HotSwitchableState::sameStateBatching` | `bool = false` | 初始取 `gsStaticCfg_.sameStateBatching`（`PS2X_DX11_SAME_STATE_BATCH`） | **已实现，无需改动** |
| GS DX11 `Present` | `HotSwitchableState::batchMaxPrims` | `uint32_t = 256u`（钳制 `[1, 256]`） | 初始取 `gsStaticCfg_.batchMaxPrims`（`PS2X_DX11_BATCH_MAX`） | **已实现，无需改动** |
| GS DX11 `Present` | `HotSwitchableState::regionPresentPull` | `bool = true` | 初始取 `gsStaticCfg_.regionPresentPull`（`PS2X_DX11_REGION_PULL`） | **已实现，无需改动** |
| GS DX11 `Present` | `HotSwitchableState::asyncPull` | `bool = false`（`enableCompare` 时强制 `false`） | 初始取 `gsStaticCfg_.asyncPull`（`PS2X_DX11_ASYNC_PULL`） | **已实现，无需改动** |
| GS DX11 `Present` | `HotSwitchableState::batcherV2MaxPrims` | `uint32_t = 256u`（钳制 `[1, 1024]`） | 初始取 `gsStaticCfg_.useBatcherV2MaxPrims`（`PS2X_DX11_BATCHER_V2_MAX_PRIMS`） | **已实现，无需改动** |
| GS DX11 `Present` | `FrameTelemetrySample` 全部 12 字段 | `frameIndex(u64=0)`, `timestampUs(u64=0)`, `frameTimeMs(f32=0)`, `gsPrims(u32=0)`, `gsDraws(u32=0)`, `gsUploadBytes(u32=0)`, `gsReadbackBytes(u32=0)`, `eeDispatches(u32=0)`, `vu1Kicks(u32=0)`, `vu1Stalls(u32=0)`, `fallbackCount(u32=0)`, `backendChoice(u8=0)` | 由 `Present()` / EE / VU 实时填充 | **已实现，无需改动** |

---

### 3. 补全后的核心头文件补丁（修正 64B 对齐、原子指针、内存上限与 `RevertAction`）

**落点**：`ps2xRuntime/include/runtime/recomp_feedback.h` — 替换 `HotBlockEntry` 定义，并在 `RecompFeedbackEngine` 中补充内存上限常量、`ApplyAction`/`RevertAction` 声明及私有成员。

```h
// ===== 替换段 1：ps2xRuntime/include/runtime/recomp_feedback.h 中的 HotBlockEntry =====
// 热点表条目（精确 64 字节对齐，4096 槽位 = 256 KiB；promoted 采用原子指针支持单写者/只读共享）
struct alignas(64) HotBlockEntry
{
    uint64_t codeHash64 = 0ull;                                // offset 0..7
    uint64_t totalCycles = 0ull;                               // offset 8..15
    std::atomic<const PromotedArtifact *> promoted{nullptr};   // offset 16..23（主线程安全点 release 写，热路径 acquire 读）
    uint32_t pcOrKey = 0u;                                     // offset 24..27
    uint32_t codeEpoch = 0u;                                   // offset 28..31
    uint32_t hitCount = 0u;                                    // offset 32..35
    uint32_t lastHitFrame = 0u;                                // offset 36..39
    uint32_t branchTaken = 0u;                                 // offset 40..43
    uint32_t branchNotTaken = 0u;                              // offset 44..47
    uint32_t cooldownUntilFrame = 0u;                          // offset 48..51
    uint16_t fallbackCount = 0u;                               // offset 52..53
    uint16_t demotionCount = 0u;                               // offset 54..55
    BlockDomain domain = BlockDomain::EeBasicBlock;            // offset 56
    HotBlockState state = HotBlockState::Empty;                // offset 57
    ExecutionTier tier = ExecutionTier::Tier0Baseline;         // offset 58
    uint8_t pad[5]{};                                          // offset 59..63

    HotBlockKey Key() const noexcept { return HotBlockKey{domain, pcOrKey, codeEpoch}; }

    // 显式复位（因含 std::atomic 成员，禁止默认拷贝赋值）
    void Clear() noexcept
    {
        codeHash64 = 0ull;
        totalCycles = 0ull;
        promoted.store(nullptr, std::memory_order_release);
        pcOrKey = 0u;
        codeEpoch = 0u;
        hitCount = 0u;
        lastHitFrame = 0u;
        branchTaken = 0u;
        branchNotTaken = 0u;
        cooldownUntilFrame = 0u;
        fallbackCount = 0u;
        demotionCount = 0u;
        domain = BlockDomain::EeBasicBlock;
        state = HotBlockState::Empty;
        tier = ExecutionTier::Tier0Baseline;
    }
};
static_assert(sizeof(HotBlockEntry) == 64, "HotBlockEntry must be exactly 64 bytes");
```

```h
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
```

---

### 4. 核心 `.cpp` 补全实现（后台线程闭环、LRU 与原子交接、PGO 全校验、`RevertAction`）

**落点**：`ps2xRuntime/src/lib/recomp_feedback.cpp` — 完整替换下列函数体（其余已实现函数保持不变）。

> **关闭开关时线程不启动说明**：`Initialize()` 仅在 `cfg_.enable && cfg_.enableHotPromotion && builder_` 三者同时成立时创建 `worker_`；当 `PS2X_FEEDBACK_ENABLE=0` 或 `PS2X_FEEDBACK_PROMOTION=0` 时，`workerStarted_` 为 `false`，零线程创建、零内存分配。

```cpp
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
```

---

### 5. 离线 Selfcheck Harness 可编译入口与全链路断言补全

**落点**：`ps2xRuntime/tests/recomp_feedback_selfcheck.cpp` — 升级为可嵌入 CTest 的库入口 + 独立 `main()`，补齐关闭态零线程验证、`< 200 us` 聚合开销断言、`RecordBlockFallback` 降级回退断言与头/体 CRC 损坏断言。

=== FILE: tests/recomp_feedback_selfcheck.cpp ===
```cpp
// File: ps2xRuntime/tests/recomp_feedback_selfcheck.cpp
// 说明：离线确定性自检 harness（不依赖真机或特定游戏），覆盖四条闭环链路：
//   链路 1：热点发现 + 窗口聚合开销 (< 200 us) + 关闭态零后台线程
//   链路 2：后台单线程提升 + 主线程安全点原子提交 + 守卫回退降级 + codeEpoch 失效
//   链路 3：白名单热切 + 必须重启/安全边界拒绝 + 退化帧触发自动 RevertAction
//   链路 4：PGO 二进制落盘 + 重载预热 + 损坏字节 CRC32 拒绝回退
#include "runtime/recomp_feedback.h"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <string>
#include <thread>

namespace ps2x::feedback
{

bool RunRecompFeedbackSelfcheck(std::string *outReport = nullptr)
{
    auto fail = [outReport](const char *msg) {
        if (outReport) *outReport = msg;
        std::fprintf(stderr, "[FAIL] recomp_feedback_selfcheck: %s\n", msg);
        return false;
    };

    // 0) 验证默认关闭态：后台线程绝不启动
    {
        RecompFeedbackConfig offCfg{}; // 默认 enable=false
        GSDx11Config gsCfg{};
        RecompFeedbackEngine offEngine;
        offEngine.Initialize(offCfg, gsCfg, 0x1111ull, nullptr);
        if (offEngine.IsEnabled() || offEngine.IsWorkerRunning())
        {
            return fail("disabled config must not enable engine or start worker thread");
        }
    }

    // 1) 构造确定性合成 trace 配置
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.windowFrames = 30u;
    cfg.hotMinHits = 64u;
    cfg.hotMinCycles = 10000ull;
    cfg.maxPromotedFallbacks = 2u;
    cfg.verifyWindowFrames = 30u;
    cfg.switchCooldownFrames = 30u;
    cfg.maxOverheadUs = 200u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.enableBatching = true;
    gsCfg.useBatcherV2 = false;

    static int kDummyFastEntry = 42;
    auto dummyBuilder = [](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact> {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = &kDummyFastEntry;
        art->estimatedByteSize = 256u;
        return art;
    };

    RecompFeedbackEngine engine;
    const uint64_t kImageHash = 0x123456789ABCDEF0ull;
    engine.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);
    if (!engine.IsWorkerRunning()) return fail("worker thread failed to start");

    // 链路 1 & 2：合成热点命中序列与平稳 16.0 ms 帧序列
    const uint32_t kHotPc = 0x00104000u;
    const uint64_t kHotHash = 0xCAFEBABE00000001ull;
    for (uint64_t f = 1; f <= 35; ++f)
    {
        for (int i = 0; i < 4; ++i)
        {
            engine.RecordBlockHit(BlockDomain::EeBasicBlock, kHotPc, kHotHash, 1000ull, true, true);
        }
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 16667ull;
        s.frameTimeMs = 16.0f;
        s.gsPrims = 120u;
        s.gsDraws = 12u;
        engine.RecordFrameAndTick(s);
    }

    for (int retry = 0; retry < 30; ++retry)
    {
        if (engine.CommitReadyPromotionsOnMainThread() > 0u) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    const PromotedArtifact *art = engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash);
    if (art == nullptr || art->fastEntryPtr != &kDummyFastEntry)
    {
        return fail("hot block was not promoted and committed at safe point");
    }
    if (engine.TotalPromotedBytes() != 256u)
    {
        return fail("promoted artifact byte accounting mismatch");
    }
#ifdef NDEBUG
    // Release 构建下严格验收 < 200us 窗口聚合开销上限
    if (engine.LastWindowAggregate().overheadUs >= cfg.maxOverheadUs)
    {
        return fail("window aggregation overhead exceeded 200us budget");
    }
#endif

    // 守卫拒绝超限 -> 立即原子置空并降级回基线
    engine.RecordBlockFallback(BlockDomain::EeBasicBlock, kHotPc, FallbackReason::GuardReject);
    engine.RecordBlockFallback(BlockDomain::EeBasicBlock, kHotPc, FallbackReason::GuardReject);
    if (engine.LookupPromoted(BlockDomain::EeBasicBlock, kHotPc, kHotHash) != nullptr)
    {
        return fail("promoted block did not demote after exceeding fallback limit");
    }

    // codeEpoch 失效检查
    const uint32_t prevEpoch = engine.CurrentCodeEpoch();
    engine.NotifyCodeInvalidated();
    if (engine.CurrentCodeEpoch() != prevEpoch + 1u)
    {
        return fail("codeEpoch did not advance on invalidation");
    }

    // 链路 3：必须重启项拒绝 + 像素安全边界拒绝 + 退化自动回退
    HotSwitchableState proposed = engine.CurrentHotState();
    if (engine.ApplyAction(AdaptiveActionId::BackendSwitch, proposed, 40u) !=
        SwitchDecisionStatus::RejectedRequiresRestart)
    {
        return fail("must-restart action was not rejected");
    }
    proposed.perfLadderActive = true;
    if (engine.ApplyAction(AdaptiveActionId::PerfLadderScale, proposed, 40u) !=
        SwitchDecisionStatus::RejectedSafetyBoundary)
    {
        return fail("non-pixel-invariant action violated safety boundary");
    }

    proposed = engine.CurrentHotState();
    proposed.sameStateBatching = true;
    if (engine.ApplyAction(AdaptiveActionId::SameStateBatching, proposed, 40u) !=
        SwitchDecisionStatus::Applied)
    {
        return fail("whitelisted hot switch failed to apply");
    }

    // 注入退化帧序列（22.0 ms > 16.0 ms * 1.08）验证自动回退
    for (uint64_t f = 41; f <= 95; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.timestampUs = f * 22000ull;
        s.frameTimeMs = 22.0f;
        engine.RecordFrameAndTick(s);
    }
    if (engine.CurrentHotState().sameStateBatching != false || engine.RollbackCount() != 1u)
    {
        return fail("degradation did not trigger automatic rollback");
    }

    // 链路 4：PGO 二进制落盘 + 重载预热 + 损坏字节 CRC 拒绝回退
    const std::string pgoFile = "recomp_feedback_selfcheck.ps2pgo";
    const std::string orderFile = "recomp_feedback_selfcheck_order.txt";
    if (!engine.SavePgoProfile(pgoFile) || !engine.ExportSymbolOrderFile(orderFile))
    {
        return fail("PGO save or symbol order export failed");
    }

    RecompFeedbackEngine reloaded;
    reloaded.Initialize(cfg, gsCfg, kImageHash, dummyBuilder);
    if (!reloaded.LoadPgoProfileAndSeed(pgoFile))
    {
        return fail("valid PGO profile failed to load");
    }

    // 篡改文件尾字节，验证 CRC32 拒绝并回退
    {
        std::fstream fs(pgoFile, std::ios::binary | std::ios::in | std::ios::out);
        fs.seekp(0, std::ios::end);
        const auto sz = fs.tellp();
        if (sz > 8)
        {
            fs.seekp(sz - 1);
            char bad = '\x5A';
            fs.write(&bad, 1);
        }
    }
    if (reloaded.LoadPgoProfileAndSeed(pgoFile))
    {
        return fail("corrupted PGO file was not rejected by CRC32");
    }

    engine.Shutdown();
    reloaded.Shutdown();
    std::remove(pgoFile.c_str());
    std::remove(orderFile.c_str());

    if (outReport) *outReport = "PASS";
    std::printf("[PASS] recomp_feedback_selfcheck: all 4 chains verified.\n");
    return true;
}

} // namespace ps2x::feedback

int main()
{
    return ps2x::feedback::RunRecompFeedbackSelfcheck() ? 0 : 1;
}
```
=== END FILE ===

---

### 6. 完整开关 / Env 清单（默认全关，保留基线回退）

| Env 名称 | 字段名 | 默认值 | 读取落点 | 异常 / 关闭回退动作 |
|---|---|---|---|---|
| `PS2X_FEEDBACK_ENABLE` | `enable` | `0` (`false`) | `LoadRecompFeedbackConfigFromEnv()` | 关闭时热路径零 QPC、零计数、不启后台线程，全走旧路径 |
| `PS2X_FEEDBACK_PROMOTION` | `enableHotPromotion` | `0` (`false`) | 同上 | 不启动后台提升线程，全部块留在 `Tier0Baseline` |
| `PS2X_FEEDBACK_ADAPTIVE` | `enableAdaptiveSwitches` | `0` (`false`) | 同上 | 禁用白名单热切，严格保持 `GSDx11Config` 启动快照 |
| `PS2X_FEEDBACK_ALLOW_VISUAL_SCALE` | `allowVisualScaling` | `0` (`false`) | 同上 | 拒绝 `PerfLadderScale` 热切，守住像素不变边界 |
| `PS2X_FEEDBACK_DIAG` | `diagLogging` | `0` (`false`) | 同上 | 不打印反馈诊断日志 |
| `PS2X_FEEDBACK_WINDOW_FRAMES` | `windowFrames` | `60` (`[15,3600]`) | 同上 | 非法值回退 `60` |
| `PS2X_FEEDBACK_DECAY_FRAMES` | `decayWindowFrames` | `300` (`[60,18000]`) | 同上 | 非法值回退 `300` |
| `PS2X_FEEDBACK_MAX_OVERHEAD_US` | `maxOverheadUs` | `200` (`[50,2000]`) | 同上 | 非法值回退 `200` |
| `PS2X_FEEDBACK_HOT_MIN_HITS` | `hotMinHits` | `256` (`[16,1e6]`) | 同上 | 非法值回退 `256` |
| `PS2X_FEEDBACK_HOT_MIN_CYCLES` | `hotMinCycles` | `500000` (`[1000,1e12]`) | 同上 | 非法值回退 `500000` |
| `PS2X_FEEDBACK_HOT_SHARE_PM` | `hotCycleSharePermille` | `15` (`[1,500]`) | 同上 | 非法值回退 `15` (1.5%) |
| `PS2X_FEEDBACK_MAX_FB_PM` | `maxFallbackPermille` | `50` (`[1,500]`) | 同上 | 超过则拒绝提升，留在基线 |
| `PS2X_FEEDBACK_MAX_PROMOTED_FB` | `maxPromotedFallbacks` | `2` (`[1,64]`) | 同上 | 达阈值立即原子置空指针并降级回基线 |
| `PS2X_FEEDBACK_DEMOTE_COOLDOWN` | `demoteCooldownFrames` | `600` (`[60,36000]`) | 同上 | 冷却期内禁止重复提升 |
| `PS2X_FEEDBACK_MAX_DEMOTIONS` | `maxDemotionsBeforeBlacklist` | `3` (`[1,16]`) | 同上 | 达阈值置 `Blacklisted`，本 epoch 永不提升 |
| `PS2X_FEEDBACK_CACHE_MAX` | `maxPromotedCacheEntries` | `512` (`[32,4096]`) | 同上 | 超容或超 2 MiB 时按 LRU 淘汰最冷已提升项 |
| `PS2X_FEEDBACK_WORKER_BATCH` | `maxWorkerBatchPerTick` | `4` (`[1,16]`) | 同上 | 限制单次唤醒后台工作量，防抢占 2C4T 主核 |
| `PS2X_FEEDBACK_SWITCH_COOLDOWN` | `switchCooldownFrames` | `180` (`[60,3600]`) | 同上 | 冷却期内拒绝新热切 |
| `PS2X_FEEDBACK_VERIFY_FRAMES` | `verifyWindowFrames` | `120` (`[30,1800]`) | 同上 | 观察窗内恶化立即触发 `RevertAction` |
| `PS2X_FEEDBACK_MAX_SWITCHES_MIN` | `maxSwitchesPer3600Frames` | `6` (`[1,30]`) | 同上 | 超频拒绝热切 |
| `PS2X_FEEDBACK_MAX_ROLLBACKS` | `maxRollbacksBeforeFreeze` | `3` (`[1,16]`) | 同上 | 达阈值锁死 `baselineState_` 停止调优 |
| `PS2X_FEEDBACK_P95_DEGRADE` | `p95DegradeRatio` | `1.08` (`[1.02,2.0]`) | 同上 | 越界立即回退前态 |
| `PS2X_FEEDBACK_MAX_DEGRADE` | `maxFrameDegradeRatio` | `1.25` (`[1.05,3.0]`) | 同上 | 越界立即回退前态 |
| `PS2X_FEEDBACK_EE_SLICE` | `eeSliceBudgetDefault` | `1024` (`[256,4096]`) | 同上 | 非法值回退 `1024` |
| `PS2X_FEEDBACK_PGO_PATH` | `pgoProfilePath` | `""` | 同上 | 为空时不读不写 PGO 文件 |
| `PS2X_FEEDBACK_PGO_ORDER_OUT` | `pgoOrderOutputPath` | `""` | 同上 | 为空时不导出 AOT 符号排序文件 |
| `PS2X_FEEDBACK_PGO_LOAD` | `pgoLoadOnStart` | `0` (`false`) | 同上 | 缺失/版本不符/CRC 失败时静默回退基线 |
| `PS2X_FEEDBACK_PGO_SAVE` | `pgoSaveOnShutdown` | `0` (`false`) | 同上 | 关闭时不落盘，写失败静默忽略 |
WebChannel 会话已建立并关闭 (SID=88_0PE...Ftlw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_00eb6640c677d8e6 requestId=r_6e497018b575a40d responseId=rc_94342191fedf383e
生成遥测: 出 10.4K tok · 解码 152.6 t/s (峰值 227) · 端到端 95.5 t/s · 首字 35.2s · 总 108.7s
