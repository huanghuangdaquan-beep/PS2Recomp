生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Investigating performance spikes in your feedback engine tick.
[Agent 状态] Auditing feedback tick path for O(n) overhead
[思考] 阅读你的嵌入式代码以制定架构分析与单元测试计划
模型输出:
### 结论与根因裁决

**核心裁决：21.6 ms 尖峰不是 `RecordFrameAndTick` 或 16× `LookupPromoted`/`RecordBlockHit` 的算法复杂度导致，主因高度指向 OS 调度抢占（Windows 默认 15.625 ms 时间片、i3-4170 2C4T 核间争抢、DPC/ISR/后台进程）或外层计时窗口误混入 GPU Present/外部等待；但代码内确实存在 3 处可引发 20–150 µs 级抖动的 O(N) 全表扫描与隐性堆分配，需通过默认关闭的增量开关消除，同时补齐线程级 CPU 周期探针以证伪外部抢占。**

1. **排除算法导致 21.6 ms 的定量依据**：
   - 在非 60/300 帧边界、无 `committed`、无退化注入的普通帧中，`RecordFrameAndTick` + 约 16 个热块的 `LookupPromoted`/`RecordBlockHit` 全程**无互斥锁、无堆分配、无 I/O、无 GPU 同步、无日志、无睡眠、无 `std::function` 调用**，仅做固定上界（≤16 probe）的开放寻址读写与 64B 环形缓冲写入，约 1–2 万 CPU cycles（Haswell 3.70 GHz 下约 3–6 µs），与实测 **p95 = 4.70 µs** 吻合。
   - 21.6 ms 在 3.70 GHz 下相当于 **~8000 万 cycles**，纯有界数组算术物理上不可能耗时 21.6 ms；且 21.6 ms 恰好落在 Windows 15.625 ms 调度量子 1×–1.5× 区间内。
   - 数值上，36000 帧内仅 1 次 21.6 ms 尖峰就会将 `avg` 拉高 `21600 / 36000 = 0.60 µs`，top10 累计 40–60 ms 即可造成 `avg (5.85 µs) > p95 (4.70 µs)` 的长尾形态。
2. **代码内真实存在的次级瓶颈（20–150 µs 级，非 21.6 ms 根因但污染 i3-4170 256 KiB L2 / 3 MiB L3）**：
   - **每 300 帧全表 O(N) 写扫描**：`applyAgingDecay()`（`recomp_feedback.cpp:470-486`）固定遍历全部 4096 槽（256 KiB），即使 `builder=nullptr` 且仅活跃几十个块也全表扫描。
   - **每 60 帧全表 O(N) 读扫描**：`evaluateHotCandidates()`（`recomp_feedback.cpp:488-524`）在热点收敛后因 `dispatched == 0` 每次都跑满 4096 槽（256 KiB）。
   - **安全点隐性堆分配与跨线程堆锁争抢**：`ownedArtifacts_`/`retiredArtifacts_`/`auditLog_` 未在 `Initialize()` 中 `reserve()`；`evictLruPromotedIfNeeded()` 缓存满时对 4096 槽做 O(N) LRU 扫描；主线程 `retiredArtifacts_.clear()` 与 worker 线程 `builder_()` 可能争抢 Windows 默认进程堆锁（`RtlAllocateHeap`/`RtlFreeHeap`）。

---

### 1. 逐行审查、复杂度对比与隔离归因方案

#### 1.1 `RecordFrameAndTick` 及关联热路径逐行审查

| 代码落点 | 触发频率 | 实际行为与复杂度 | 锁 / 堆分配 / I/O / 同步 | Haswell i3-4170 估算耗时 |
| :--- | :--- | :--- | :--- | :--- |
| `LookupPromoted` / `RecordBlockHit` (`recomp_feedback.cpp:397-468`) | 每帧 ~16 块（约 100 次调用） | SplitMix64 + 最多 16 次线性探测，固定 `std::array<HotBlockEntry, 4096>`，O(1) | 无锁、无分配、无 I/O；仅 `codeEpoch_` relaxed 读与 `promoted` acquire 读 | ~3–5 µs（与 p95=4.70 µs 一致） |
| `RecordFrameAndTick` 环形写入 (`recomp_feedback.cpp:259-271`) | 每帧 | 64B 对齐结构体写入 `frameRing_[256]`，O(1) | 无锁、无分配 | < 0.05 µs |
| `CommitReadyPromotionsOnMainThread` (`recomp_feedback.cpp:604-656`) | 每帧 | 正常无产物时仅 `retiredArtifacts_.clear()`(空) + `readyQueue_.TryPop`(1 次 acquire 读)；有产物且满缓存时触发 `evictLruPromotedIfNeeded()` O(4096) + `detachOwnedArtifact()` O(512) + `ownedArtifacts_.push_back()` 可能扩容 | 无自定义锁；有提交/退役时触发进程堆锁 | 空队列 < 0.05 µs；满缓存淘汰 20–100 µs |
| `applyAgingDecay` (`recomp_feedback.cpp:470-486`) | 每 300 帧 | 全表扫描 `hotTable_` 4096 槽（256 KiB）做右移衰减与冷却解除，O(N) | 无锁、无分配 | L2/L3 命中 8–15 µs；UMA 冷未命中 20–50 µs |
| `RecordFrameAndTick` 窗口聚合 (`recomp_feedback.cpp:286-348`) | 每 60 帧 | 拷贝最近 `n<=60` 帧到栈上 `std::array<float, 256>` 并 `std::sort`，O(W log W) | 无锁、无分配（栈上 1 KiB） | 1–3 µs |
| `evaluateHotCandidates` (`recomp_feedback.cpp:488-524`) | 每 60 帧 | `workerStarted_` 为 false 时立即返回；开启后遍历 4096 槽直到派发 4 个，收敛后每次跑满 4096 槽，O(N) | 无互斥锁；入队时无锁调用 `workerWakeCv_.notify_one()` | `builder=nullptr` 时 < 0.05 µs；开启且已收敛时 8–35 µs |
| `evaluateAdaptivePolicy` (`recomp_feedback.cpp:855-873`) | 每 60 帧 | O(1) 浮点比较；仅触发回退时 `auditLog_.push_back` 可能扩容 | 无锁；仅回退时可能堆扩容 | < 0.1 µs |

#### 1.2 增量改造前后复杂度与最坏耗时对比（不预设加速倍数）

| 路径 | 现有实现 | 增量改造后（`PS2X_FEEDBACK_INCREMENTAL_TICK=1`） | 内存与语义影响 |
| :--- | :--- | :--- | :--- |
| 热点命中 `RecordBlockHit` | O(1)，≤16 probe | O(1)，≤16 probe + O(1) 惰性代差右移 + O(1) 脏候选入队 | 复用 `HotBlockEntry` 尾部 `pad[5]`，仍精确 64B，零扩容 |
| 老化衰减（每 300 帧） | O(4096) 全表扫描（256 KiB） | **O(1)**：仅 `++decayGeneration_`，读写时按代差 `delta` 惰性右移 | 活跃块衰减语义一致；冷块不再刷穿 L2/L3 |
| 候选评估（每 60 帧） | O(4096) 全表扫描（256 KiB） | **O(min(K_dirty, B))**（`K_dirty` 为达到 `hotMinHits` 的未提升块数，`B=incrementalScanBudget`）；收敛后 `K_dirty=0` 为 O(1) | 新增 8 KiB 固定 `std::array<uint16_t, 4096>` 索引表，零堆分配 |
| 容器生命周期 | 首次增长隐性 `push_back` 扩容 | `Initialize()`（仅 `enable=1` 时）预 `reserve` `ownedArtifacts_`/`retiredArtifacts_`/`auditLog_` | 默认关闭时零分配 |

#### 1.3 可证伪的外部抢占/同步等待隔离测量方案

严禁仅凭 `avg/p95` 下结论，按以下 4 项在目标机（i3-4170 / HD4400 / Windows）执行可证伪归因：

1. **同帧双轨计时（墙钟 QPC vs 线程 CPU 周期）**：
   - 在每帧 `t0..t1` 同时采 `QueryPerformanceCounter`（墙钟 `wallUs`）、`QueryThreadCycleTime(GetCurrentThread(), &cycles)`（纯线程执行周期 `threadCycles`，线程被抢占或等待内核对象时**暂停计数**）及 `GetThreadTimes`（用户态+内核态 CPU 时间）。
   - **证伪判据**：若某帧 `wallUs >= 500 µs`（如 21.6 ms），但 `threadCycles / 3700.0`（i3-4170 基准 3.70 GHz 折算 µs）仍 `< 50 µs`，则**100% 证伪算法慢**，证实为 OS 抢占/中断/同步阻塞；反之若 `threadCycles` 同步飙升至数千万周期，则为真实 CPU 热点或严重的缓存/页表抖动。
2. **分段剥离 16× `Lookup`/`RecordBlockHit` 与 `RecordFrameAndTick`**：
   - 分别记录 `lookupHitWallUs`、`tickCommitUs`、`tickDecayUs`、`tickWindowAggUs`、`tickEvalHotUs`、`tickAdaptiveUs`，确认尖峰究竟落在 16 次热路径调用、还是 `RecordFrameAndTick` 子阶段、还是外层 `Present`/EE/VU 代码。
3. **环境变量与硬件干扰对照（4 组矩阵）**：
   - 独立无 GPU/无音频/无磁盘控制台进程运行隔离测试，关闭浏览器与 Defender 实时扫描，电源计划锁定“高性能”（防止 C-state / P-state 降频，另用 `powercfg` 或 HWiNFO 记录核心频率与封装温度）。
   - 对照矩阵：`{默认调度 vs 绑核单逻辑核(SetThreadAffinityMask=1<<2) + THREAD_PRIORITY_HIGHEST}` × `{worker=ON vs worker=OFF(builder=nullptr)}` × `{incremental=0 vs incremental=1}`。
4. **Windows ETW / WPR 复核（若绑核后仍出现 >1 ms 尖峰）**：
   - 在真机执行 `wpr -start CPU -start DiskIO` 覆盖 36000 帧运行，结束后 `wpr -stop feedback_spike.etl`，在 WPA（Windows Performance Analyzer）中定位 `wallUs` 最大帧对应时间戳的 **CPU Usage (Precise) -> Ready Thread / Context Switch / DPC/ISR**，直接看到抢占主线程的具体进程或驱动。

---

### 2. 最小增量改造与分段探针补丁（可直接落盘）

#### 2.1 新增配置项与锁边界说明

| 字段名（`RecompFeedbackConfig`） | 环境变量名 | 默认值 | 作用 |
| :--- | :--- | :--- | :--- |
| `enableIncrementalTick` | `PS2X_FEEDBACK_INCREMENTAL_TICK` | `false` (0) | 开启惰性代差衰减 + 脏候选有界扫描；默认 0 时 100% 走原路径 |
| `incrementalScanBudget` | `PS2X_FEEDBACK_INC_SCAN_BUDGET` | `64` (`[8, 4096]`) | 增量模式下单次窗口评估最多扫描的脏候选槽位数 |
| `enableStageProbe` | `PS2X_FEEDBACK_STAGE_PROBE` | `false` (0) | 开启每帧分段墙钟与 `QueryThreadCycleTime` 探针；默认 0 零计时开销 |

**并发与锁边界约束（不引入数据竞争，不改双跑哈希语义）**：
- **纯主线程无锁单写者**：`frameRing_`、`hotTable_` 非原子字段、`decayGeneration_`、`dirtyCandidateSlots_`、`dirtyCandidateCount_`、`ownedArtifacts_`、`retiredArtifacts_`、`activeState_`、`auditLog_`、`lastTickStage_` 均只允许主线程读写，后台 worker 绝不触碰。
- **跨线程无锁原子**：`enabled_`、`codeEpoch_`、`configEpoch_`、`hotTable_[i].promoted`、`requestQueue_`（SPSC）、`readyQueue_`（SPSC）、`workerStop_`、`workerHasPending_`。
- **唯一互斥锁**：`workerWakeMutex_` 仅在 worker 线程空闲休眠（`wait_for(50ms)`）时持有；主线程入队后无锁调用 `workerWakeCv_.notify_one()`，热路径零锁等待。默认 `enable=false` 时不启动 worker、不调用 `reserve()`、零额外内存分配。

#### 2.2 完整文件：`ps2xRuntime/include/runtime/recomp_feedback_config.h`

=== FILE: include/runtime/recomp_feedback_config.h ===
```h
// File: ps2xRuntime/include/runtime/recomp_feedback_config.h
// 说明：运行期反馈学习闭环（纯 CPU 轻量统计/状态机，非 LLM/非神经网络）配置定义。
// 硬约束：所有新路径默认关闭（0/false），关闭时旧路径零改动、零 QPC 开销。
#pragma once

#include <cstdint>
#include <string>

struct RecompFeedbackConfig
{
    // 总开关：默认 0（关闭）；关闭时热路径零 QPC/零计数
    bool enable = false;                          // PS2X_FEEDBACK_ENABLE: 0..1
    // 热点后台提升线程开关：默认 0；仅在 enable=1 时生效
    bool enableHotPromotion = false;              // PS2X_FEEDBACK_PROMOTION: 0..1
    // 自适应白名单热切开关：默认 0；仅在 enable=1 时生效
    bool enableAdaptiveSwitches = false;          // PS2X_FEEDBACK_ADAPTIVE: 0..1
    // 是否允许非像素不变开关（如分辨率梯子）：默认 0，严守像素不变安全边界
    bool allowVisualScaling = false;              // PS2X_FEEDBACK_ALLOW_VISUAL_SCALE: 0..1
    // 是否输出周期诊断日志：默认 0
    bool diagLogging = false;                     // PS2X_FEEDBACK_DIAG: 0..1

    // 增量 tick 开关：默认 0（保持原保守全表路径）；开启后启用惰性代差衰减与脏候选有界扫描
    bool enableIncrementalTick = false;           // PS2X_FEEDBACK_INCREMENTAL_TICK: 0..1
    // 增量候选评估单次窗口扫描预算（避免单帧扫描过多槽位）
    uint32_t incrementalScanBudget = 64u;         // PS2X_FEEDBACK_INC_SCAN_BUDGET: [8, 4096]
    // 每帧阶段探针开关：默认 0（零 QPC/Cycle 采样开销）；开启后记录各子阶段墙钟与线程周期
    bool enableStageProbe = false;                // PS2X_FEEDBACK_STAGE_PROBE: 0..1

    // 采集与聚合窗口参数
    uint32_t windowFrames = 60u;                  // PS2X_FEEDBACK_WINDOW_FRAMES: [15, 3600]
    uint32_t decayWindowFrames = 300u;            // PS2X_FEEDBACK_DECAY_FRAMES: [60, 18000]
    uint32_t maxOverheadUs = 200u;                // PS2X_FEEDBACK_MAX_OVERHEAD_US: [50, 2000]

    // 热点判定与滞回阈值
    uint32_t hotMinHits = 256u;                   // PS2X_FEEDBACK_HOT_MIN_HITS: [16, 1000000]
    uint64_t hotMinCycles = 500000ull;            // PS2X_FEEDBACK_HOT_MIN_CYCLES: [1000, 1e12]
    uint32_t hotCycleSharePermille = 15u;         // PS2X_FEEDBACK_HOT_SHARE_PM: [1, 500] (15 = 1.5%)
    uint32_t maxFallbackPermille = 50u;           // PS2X_FEEDBACK_MAX_FB_PM: [1, 500] (50 = 5.0%)
    uint32_t maxPromotedFallbacks = 2u;           // PS2X_FEEDBACK_MAX_PROMOTED_FB: [1, 64]
    uint32_t demoteCooldownFrames = 600u;         // PS2X_FEEDBACK_DEMOTE_COOLDOWN: [60, 36000]
    uint32_t maxDemotionsBeforeBlacklist = 3u;    // PS2X_FEEDBACK_MAX_DEMOTIONS: [1, 16]

    // 缓存容量上限（面向 3 MiB L3 / 12 GiB UMA 预算）
    uint32_t maxPromotedCacheEntries = 512u;      // PS2X_FEEDBACK_CACHE_MAX: [32, 4096]
    uint32_t maxWorkerBatchPerTick = 4u;          // PS2X_FEEDBACK_WORKER_BATCH: [1, 16]

    // 自适应热切与退化回退参数
    uint32_t switchCooldownFrames = 180u;         // PS2X_FEEDBACK_SWITCH_COOLDOWN: [60, 3600]
    uint32_t verifyWindowFrames = 120u;           // PS2X_FEEDBACK_VERIFY_FRAMES: [30, 1800]
    uint32_t maxSwitchesPer3600Frames = 6u;       // PS2X_FEEDBACK_MAX_SWITCHES_MIN: [1, 30]
    uint32_t maxRollbacksBeforeFreeze = 3u;       // PS2X_FEEDBACK_MAX_ROLLBACKS: [1, 16]
    float p95DegradeRatio = 1.08f;                // PS2X_FEEDBACK_P95_DEGRADE: [1.02, 2.0]
    float maxFrameDegradeRatio = 1.25f;           // PS2X_FEEDBACK_MAX_DEGRADE: [1.05, 3.0]

    // EE 调度切片预算初始值与合法区间（像素不变）
    uint32_t eeSliceBudgetDefault = 1024u;        // PS2X_FEEDBACK_EE_SLICE: [256, 4096]

    // PGO 落盘路径：默认空（不读不写）
    std::string pgoProfilePath;                   // PS2X_FEEDBACK_PGO_PATH
    std::string pgoOrderOutputPath;               // PS2X_FEEDBACK_PGO_ORDER_OUT
    bool pgoLoadOnStart = false;                  // PS2X_FEEDBACK_PGO_LOAD: 0..1
    bool pgoSaveOnShutdown = false;               // PS2X_FEEDBACK_PGO_SAVE: 0..1
};

// 从环境变量加载配置（进程内缓存一次，线程安全）
const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv();
```

#### 2.3 函数级补丁：`ps2xRuntime/include/runtime/recomp_feedback.h`

- **落点 1**：`struct alignas(64) HotBlockEntry`（替换原 `uint8_t pad[5]{};` 及 `Clear()`）

```h
    BlockDomain domain = BlockDomain::EeBasicBlock;            // offset 56
    HotBlockState state = HotBlockState::Empty;                // offset 57
    ExecutionTier tier = ExecutionTier::Tier0Baseline;         // offset 58
    uint8_t inDirtyCandidateList = 0u;                         // offset 59：是否已在脏候选槽位表中（防重复入队）
    uint16_t lastDecayGen = 0u;                                // offset 60..61：上次惰性衰减代数（与 decayGeneration_ 做无符号模差）
    uint8_t pad[2]{};                                          // offset 62..63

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
        inDirtyCandidateList = 0u;
        lastDecayGen = 0u;
    }
```

- **落点 2**：在 `struct WindowAggregate` 之后新增 `struct TickStageTiming`（仅在 `enableStageProbe=true` 时填充，默认零开销）

```h
// 单帧 RecordFrameAndTick 内部阶段探针快照（仅 enableStageProbe=true 时采集）
struct TickStageTiming
{
    uint64_t frameIndex = 0ull;
    double totalTickWallUs = 0.0;
    double commitWallUs = 0.0;
    double decayWallUs = 0.0;
    double windowAggWallUs = 0.0;
    double evalHotWallUs = 0.0;
    double adaptiveWallUs = 0.0;
    uint64_t tickThreadCycles = 0ull; // Windows QueryThreadCycleTime 差值（抢占期间不计入）
    uint32_t committedCount = 0u;
    uint32_t scannedDirtySlots = 0u;
    bool ranDecay = false;
    bool ranWindowAgg = false;
};
```

- **落点 3**：`class RecompFeedbackEngine` 的 `public` 访问器区与 `private` 方法/成员区新增声明（追加在对应区域末尾）

```h
    // 仅在 enableStageProbe=true 时有效，供隔离复测读取最近一帧的细分阶段耗时与线程周期
    const TickStageTiming &LastTickStageTiming() const noexcept { return lastTickStage_; }
    size_t DirtyCandidateCount() const noexcept { return dirtyCandidateCount_; }
```

```h
    // private 新增辅助方法（均仅由主线程单写者调用）
    void syncEntryDecay(HotBlockEntry &e) const noexcept; // 仅 const 只读场景计算使用见下
    void applyLazyDecayToEntry(HotBlockEntry &e) noexcept;
    void markDirtyCandidate(size_t slotIdx, HotBlockEntry &e) noexcept;
    void evaluateHotCandidatesIncremental(uint32_t *outScannedSlots = nullptr) noexcept;

    // private 新增成员（总计 8 KiB，零堆分配）
    uint16_t decayGeneration_ = 0u;
    std::array<uint16_t, kHotTableCapacity> dirtyCandidateSlots_{};
    size_t dirtyCandidateCount_ = 0u;
    size_t incrementalEvalCursor_ = 0u;
    TickStageTiming lastTickStage_{};
```
*(注：上文 `syncEntryDecay` 改为仅保留非 `const` 的 `applyLazyDecayToEntry(HotBlockEntry &e) noexcept;` 与内部 `const` 辅助 `computeDecayedValue` 避免冗余声明，下文 `.cpp` 补丁与其严格一致。)*

#### 2.4 函数级补丁：`ps2xRuntime/src/lib/recomp_feedback.cpp`

- **落点 1**：在文件顶部匿名 `namespace` 中新增线程周期读取辅助（插入在 `kPgoVersion` 之后）

```cpp
// 读取当前线程真实执行的 CPU 周期数（OS 抢占/休眠期间不递增，用于与墙钟 QPC 交叉证伪）
uint64_t ReadCurrentThreadCycles() noexcept
{
#ifdef _WIN32
    ULONG64 cycles = 0ull;
    if (::QueryThreadCycleTime(::GetCurrentThread(), &cycles))
    {
        return static_cast<uint64_t>(cycles);
    }
#endif
    return 0ull;
}

inline double ElapsedUs(std::chrono::steady_clock::time_point a,
                        std::chrono::steady_clock::time_point b) noexcept
{
    return std::chrono::duration<double, std::micro>(b - a).count();
}
```

- **落点 2**：`LoadRecompFeedbackConfigFromEnv()`（在 `c.diagLogging = ...` 之后插入 3 个新 env 读取）

```cpp
        c.enableIncrementalTick = ParseEnvBool("PS2X_FEEDBACK_INCREMENTAL_TICK", false);
        c.incrementalScanBudget = ParseEnvU32("PS2X_FEEDBACK_INC_SCAN_BUDGET", 64u, 8u, 4096u);
        c.enableStageProbe = ParseEnvBool("PS2X_FEEDBACK_STAGE_PROBE", false);
```

- **落点 3**：`Initialize()` 与 `Reset()`（替换原对应函数体，在 `cfg_.enable` 为 true 时预 `reserve`，默认关闭零分配）

```cpp
void RecompFeedbackEngine::Initialize(const RecompFeedbackConfig &cfg,
                                      const GSDx11Config &gsStaticCfg,
                                      uint64_t codeImageHash64,
                                      PromotionBuilderFn builder)
{
    Shutdown();

    cfg_ = cfg;
    gsStaticCfg_ = gsStaticCfg;
    codeImageHash64_ = codeImageHash64;
    builder_ = std::move(builder);

    // 从静态 GS 配置捕获基线可热切状态，确保回退目标与启动口径完全一致
    baselineState_.sameStateBatching = gsStaticCfg_.sameStateBatching;
    baselineState_.batchMaxPrims = gsStaticCfg_.batchMaxPrims;
    baselineState_.regionPresentPull = gsStaticCfg_.regionPresentPull;
    baselineState_.asyncPull = gsStaticCfg_.enableCompare ? false : gsStaticCfg_.asyncPull;
    baselineState_.batcherV2MaxPrims = gsStaticCfg_.useBatcherV2MaxPrims;
    baselineState_.eeSliceBudget = cfg_.eeSliceBudgetDefault;
    baselineState_.perfLadderActive = gsStaticCfg_.enablePerfLadder;
    activeState_ = baselineState_;
    previousState_ = baselineState_;

    Reset(codeImageHash64_);

    // 仅当总开关打开时才激活采样、预分配容器与可选后台提升线程（关闭时零分配、零线程）
    enabled_.store(cfg_.enable, std::memory_order_release);
    if (!cfg_.enable)
    {
        return;
    }

    // 预分配主线程容器，消除运行期 push_back 扩容导致的偶发堆锁与长尾抖动
    ownedArtifacts_.reserve(cfg_.maxPromotedCacheEntries);
    retiredArtifacts_.reserve(64u);
    auditLog_.reserve(256u);

    if (cfg_.pgoLoadOnStart && !cfg_.pgoProfilePath.empty())
    {
        (void)LoadPgoProfileAndSeed(cfg_.pgoProfilePath);
    }

    if (cfg_.enableHotPromotion && builder_)
    {
        workerStop_.store(false, std::memory_order_release);
        worker_ = std::thread(&RecompFeedbackEngine::workerThreadMain, this);
        workerStarted_ = true;
    }
}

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

    decayGeneration_ = 0u;
    dirtyCandidateCount_ = 0u;
    incrementalEvalCursor_ = 0u;
    lastTickStage_ = TickStageTiming{};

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
```

- **落点 4**：`RecordFrameAndTick()`（完整替换原函数体）

```cpp
void RecompFeedbackEngine::RecordFrameAndTick(const FrameTelemetrySample &sample)
{
    // 关闭时零 QPC、零写缓冲
    if (!IsEnabled()) return;

    const bool probe = cfg_.enableStageProbe;
    std::chrono::steady_clock::time_point tickT0{};
    uint64_t cyclesT0 = 0ull;
    TickStageTiming stage{};
    if (probe)
    {
        stage.frameIndex = sample.frameIndex;
        tickT0 = std::chrono::steady_clock::now();
        cyclesT0 = ReadCurrentThreadCycles();
    }

    frameRing_[frameRingWrite_] = sample;
    frameRingWrite_ = (frameRingWrite_ + 1u) & (kFrameRingCapacity - 1u);
    if (frameRingCount_ < kFrameRingCapacity)
    {
        ++frameRingCount_;
    }

    ++totalFrames_;
    ++framesSinceWindow_;
    ++framesSinceDecay_;

    // 帧边界安全点提交后台已准备好的提升产物
    if (cfg_.enableHotPromotion)
    {
        const auto c0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const uint32_t c = CommitReadyPromotionsOnMainThread();
        if (probe)
        {
            stage.committedCount = c;
            stage.commitWallUs = ElapsedUs(c0, std::chrono::steady_clock::now());
        }
    }

    // 指数衰减窗口：默认走原全表路径；开启增量开关后 O(1) 递增衰减代数，热路径惰性右移
    if (framesSinceDecay_ >= cfg_.decayWindowFrames)
    {
        const auto d0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (cfg_.enableIncrementalTick)
        {
            ++decayGeneration_; // O(1)，避免每 300 帧扫穿 256 KiB 热表
        }
        else
        {
            applyAgingDecay();
        }
        framesSinceDecay_ = 0u;
        if (probe)
        {
            stage.ranDecay = true;
            stage.decayWallUs = ElapsedUs(d0, std::chrono::steady_clock::now());
        }
    }

    // 周期窗口聚合：仅每 windowFrames 帧计算一次 p50/p95/p99
    if (framesSinceWindow_ >= cfg_.windowFrames)
    {
        const auto t0 = std::chrono::steady_clock::now();

        const size_t n = std::min(frameRingCount_, static_cast<size_t>(cfg_.windowFrames));
        std::array<float, kFrameRingCapacity> sortedMs{};
        double sumMs = 0.0;
        uint64_t fbSum = 0ull;
        uint64_t drawSum = 0ull;
        uint64_t primSum = 0ull;
        uint64_t stallSum = 0ull;

        for (size_t i = 0; i < n; ++i)
        {
            const size_t idx = (frameRingWrite_ + kFrameRingCapacity - 1u - i) & (kFrameRingCapacity - 1u);
            const auto &s = frameRing_[idx];
            sortedMs[i] = s.frameTimeMs;
            sumMs += static_cast<double>(s.frameTimeMs);
            fbSum += s.fallbackCount;
            drawSum += s.gsDraws;
            primSum += s.gsPrims;
            stallSum += s.vu1Stalls;
        }

        std::sort(sortedMs.begin(), sortedMs.begin() + static_cast<std::ptrdiff_t>(n));

        WindowAggregate agg{};
        agg.endFrameIndex = sample.frameIndex;
        agg.sampleCount = static_cast<uint32_t>(n);
        if (n > 0u)
        {
            agg.avgFrameMs = static_cast<float>(sumMs / static_cast<double>(n));
            agg.p50FrameMs = sortedMs[(n - 1u) * 50u / 100u];
            agg.p95FrameMs = sortedMs[(n - 1u) * 95u / 100u];
            agg.p99FrameMs = sortedMs[(n - 1u) * 99u / 100u];
            agg.maxFrameMs = sortedMs[n - 1u];
        }
        agg.totalFallbackCount = fbSum;
        agg.totalGsDraws = drawSum;
        agg.totalGsPrims = primSum;
        agg.totalVu1Stalls = stallSum;

        const auto aggEnd = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (probe)
        {
            stage.ranWindowAgg = true;
            stage.windowAggWallUs = ElapsedUs(t0, aggEnd);
        }

        if (cfg_.enableHotPromotion)
        {
            const auto e0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (cfg_.enableIncrementalTick)
            {
                evaluateHotCandidatesIncremental(probe ? &stage.scannedDirtySlots : nullptr);
            }
            else
            {
                evaluateHotCandidates();
            }
            if (probe)
            {
                stage.evalHotWallUs = ElapsedUs(e0, std::chrono::steady_clock::now());
            }
        }
        if (cfg_.enableAdaptiveSwitches)
        {
            const auto a0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            evaluateAdaptivePolicy(agg);
            if (probe)
            {
                stage.adaptiveWallUs = ElapsedUs(a0, std::chrono::steady_clock::now());
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        agg.overheadUs = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        lastAggregate_ = agg;

        windowTotalCycles_ = 0ull;
        framesSinceWindow_ = 0u;
    }

    if (probe)
    {
        stage.tickThreadCycles = ReadCurrentThreadCycles() - cyclesT0;
        stage.totalTickWallUs = ElapsedUs(tickT0, std::chrono::steady_clock::now());
        lastTickStage_ = stage;
    }
}
```

- **落点 5**：`findOrInsertEntry()`、`RecordBlockHit()` 及新增增量辅助方法（替换原 `findOrInsertEntry`/`RecordBlockHit`，并在 `evaluateHotCandidates()` 后追加 3 个辅助函数）

```cpp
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
```

- **落点 6**：`NotifyCodeInvalidated()` 与 `LoadPgoProfileAndSeed()` 同步清理/登记脏表（替换原 `NotifyCodeInvalidated`，并在 `LoadPgoProfileAndSeed` 设置 `Candidate` 后追加 4 行）

```cpp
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
```

```cpp
        // LoadPgoProfileAndSeed() 内：紧接 e->state = HotBlockState::Candidate; 之后追加
        if (cfg_.enableIncrementalTick)
        {
            const size_t slotIdx = static_cast<size_t>(e - hotTable_.data());
            markDirtyCandidate(slotIdx, *e);
        }
```

---

### 3. 隔离复测方案与验收口径

#### 3.1 固定复测矩阵（i3-4170 2C4T / HD4400 / Windows，电源计划固定“高性能”）

- **帧数与轮次**：固定 **36000 帧**，每组连续跑 **≥5 轮**（第 1 轮热身，取 5 轮全量汇总），同机器同电源策略、关闭无关后台与屏幕保护。
- **两套负载 × 四组对照**：
  1. **不注入（Pure Steady）**：36000 帧无退化注入、无代码失效，专门排查稳态长尾。
  2. **固定注入（Full Fault-Inject）**：复用 `recomp_feedback_long_trace.cpp` 的 3000/9001/9600/10501/12001/15000 帧注入序列。
  3. **四组配置对照**：
     - `G0`：默认关闭（`enable=0`），验证零行为变化、零线程启动、零内存增加。
     - `G1`：老路径 + `builder=nullptr`（`worker=OFF`，贴近当前真机 Runtime 实态）。
     - `G2`：老路径 + `builder!=nullptr`（`worker=ON`），对比绑核（`affinity=CPU2, priority=HIGHEST`）与默认调度。
     - `G3`：增量路径（`PS2X_FEEDBACK_INCREMENTAL_TICK=1`）+ `worker=ON`/`OFF` + 绑核对照。
- **必报指标**：`min / avg / p50 / p95 / p99 / max`（分别报 `lookupHitWallUs`、`tickWallUs`、`threadCycles` 折算 CPU µs）、`max` 出现帧号与当时状态（`ranDecay` / `ranWindowAgg` / `committedCount` / `preemptionSuspect`）、`workerStarted`、实际进程线程数、线程亲和掩码、worker CPU（`GetThreadTimes`）、峰值/末态缓存字节、初始收敛帧/重收敛帧、双跑确定性快照哈希。

#### 3.2 建议验收阈值（基于 60fps = 16.67 ms 帧预算与 Haswell 3.70 GHz 口径，非承诺；真机/ETW 复核后封板）

| 指标 | 建议阈值 | 依据说明 | 复核状态 |
| :--- | :--- | :--- | :--- |
| 默认关闭（`G0`） | `workerStarted=0`，零新增分配，双跑哈希完全一致 | 硬约束：默认行为与旧路径一致 | 本机单测可验证 |
| 线程 CPU 折算 `p99` / `max`（`threadCycles / 3700`） | `p99 < 15 µs`，`max < 250 µs`（增量模式 `max < 100 µs`） | 60fps 预算 1.5% 以内，且消除 256 KiB 全表扫描 | 需目标机实测复核 |
| 绑核高优先级墙钟 `p99` / `max` | `p99 < 30 µs`，`max < 1000 µs`（远低于 16.67 ms 帧预算） | 排除 OS 抢占后验证无隐藏锁等待或堆分配尖峰 | 需目标机 + ETW 复核 |
| 默认调度偶发墙钟 `max > 2 ms` | 必须满足 `preemptionSuspect == true`（即 `threadCycles` 折算 CPU < 100 µs） | 证明长尾来自 OS 抢占而非引擎算法 | 需目标机 + ETW 复核 |
| 双跑确定性哈希 | `hash_run1 == hash_run2` 且 `hash_A != hash_B` | 保证增量改造不破坏确定性与 per-game 隔离 | 本机单测可验证 |

---

### 4. 自检 / 单元测试与隔离压测程序

下方完整独立测试文件同时覆盖：**① 确定性单元测试**（默认关闭零开销、惰性衰减与冷却恢复、epoch 失效清理、promotion 安全点提交、退化自动回退、并发 worker+主线程 tick 压力测试）与 **② 36000 帧多轮隔离压测**（支持分段 QPC + `QueryThreadCycleTime` + `GetThreadTimes` + 绑核/高优先级 + `worker=ON/OFF` + `inject=ON/OFF` + `incremental=0/1`）。

=== FILE: tests/recomp_feedback_isolation_test.cpp ===
```cpp
// File: ps2xRuntime/tests/recomp_feedback_isolation_test.cpp
// 说明：Round11 Q4 自检单元测试 + 36000 帧多轮隔离压测（含 QPC 墙钟 vs QueryThreadCycleTime 交叉证伪）。
#include "runtime/recomp_feedback.h"
#include "runtime/recomp_feedback_config.h"
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
using namespace ps2x::feedback;

constexpr uint64_t kTestImageHash = 0x5053325852313151ull;
constexpr double kNominalCpuGhz = 3.70; // i3-4170 基准主频 3.70 GHz，仅用于周期折算参考

void DummyFastEntry() noexcept {}

inline uint64_t ReadThreadCycles() noexcept
{
#ifdef _WIN32
    ULONG64 c = 0ull;
    if (::QueryThreadCycleTime(::GetCurrentThread(), &c)) return static_cast<uint64_t>(c);
#endif
    return 0ull;
}

inline uint64_t ReadThreadCpuUs() noexcept
{
#ifdef _WIN32
    FILETIME c{}, e{}, k{}, u{};
    if (::GetThreadTimes(::GetCurrentThread(), &c, &e, &k, &u))
    {
        auto toU64 = [](const FILETIME &ft) noexcept -> uint64_t {
            return (static_cast<uint64_t>(ft.dwHighDateTime) << 32u) | ft.dwLowDateTime;
        };
        return (toU64(k) + toU64(u)) / 10ull;
    }
#endif
    return 0ull;
}

inline void FnvMix(uint64_t &h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
}

PromotionBuilderFn MakeFastBuilder(std::atomic<uint32_t> &builtCounter)
{
    return [&builtCounter](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact> {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = reinterpret_cast<void *>(&DummyFastEntry);
        art->estimatedByteSize = 4096u;
        builtCounter.fetch_add(1u, std::memory_order_release);
        return art;
    };
}

void DrainDeterministically(RecompFeedbackEngine &engine,
                            const std::atomic<uint32_t> &built,
                            uint32_t &committed)
{
    uint32_t idle = 0u;
    for (int i = 0; i < 60; ++i)
    {
        const uint32_t c = engine.CommitReadyPromotionsOnMainThread();
        if (c > 0u)
        {
            committed += c;
            idle = 0u;
        }
        else if (committed >= built.load(std::memory_order_acquire) && ++idle >= 3u)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(150));
    }
    committed += engine.CommitReadyPromotionsOnMainThread();
}

// 单元测试 1：默认关闭时零线程、零提升、零行为变化
bool TestDefaultDisabled()
{
    RecompFeedbackConfig cfg{}; // 默认 enable=false, enableIncrementalTick=false
    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    FrameTelemetrySample s{};
    s.frameIndex = 1u;
    s.frameTimeMs = 16.6f;
    engine.RecordBlockHit(BlockDomain::EeFunction, 0x00100000u, 0x1111ull, 1000000ull);
    engine.RecordFrameAndTick(s);

    const bool ok = !engine.IsEnabled() &&
                    !engine.IsWorkerRunning() &&
                    engine.PromotedCount() == 0u &&
                    engine.DirtyCandidateCount() == 0u &&
                    built.load() == 0u;
    engine.Shutdown();
    return ok;
}

// 单元测试 2：增量惰性老化与冷却解除（验证 300 帧老化后不误保热 + 冷却后可再提升）
bool TestIncrementalAgingAndCooldown()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.decayWindowFrames = 60u;
    cfg.hotMinHits = 32u;
    cfg.hotMinCycles = 32000ull;
    cfg.maxPromotedFallbacks = 2u;
    cfg.demoteCooldownFrames = 90u;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    constexpr uint32_t kPc = 0x00102000u;
    constexpr uint64_t kHash = 0xAAAABBBBCCCCDDDDull;
    uint32_t committed = 0u;

    // 1. 预热触发提升
    for (uint32_t f = 1u; f <= 60u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
        if ((f % 30u) == 0u) DrainDeterministically(engine, built, committed);
    }
    const bool promotedFirst = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) != nullptr);

    // 2. 注入 2 次回退触发降级进入 Cooldown
    engine.RecordBlockFallback(BlockDomain::EeFunction, kPc, FallbackReason::GuardReject);
    engine.RecordBlockFallback(BlockDomain::EeFunction, kPc, FallbackReason::GuardReject);
    const bool demoted = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) == nullptr);

    // 3. 推进超过冷却窗口（90 帧）并继续命中，验证惰性冷却解除与再提升
    for (uint32_t f = 61u; f <= 240u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
        if ((f % 30u) == 0u) DrainDeterministically(engine, built, committed);
    }
    const bool repromoted = (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) != nullptr);

    engine.Shutdown();
    return promotedFirst && demoted && repromoted;
}

// 单元测试 3：代码 epoch 失效清空旧提升产物与脏候选表
bool TestEpochInvalidation()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.hotMinHits = 16u;
    cfg.hotMinCycles = 16000ull;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    constexpr uint32_t kPc = 0x00103000u;
    constexpr uint64_t kHash = 0x123456789ABCDEF0ull;
    uint32_t committed = 0u;
    for (uint32_t f = 1u; f <= 30u; ++f)
    {
        engine.RecordBlockHit(BlockDomain::EeFunction, kPc, kHash, 2000ull);
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
    }
    DrainDeterministically(engine, built, committed);
    const bool beforeInv = (engine.PromotedCount() == 1u);

    const uint32_t ep0 = engine.CurrentCodeEpoch();
    engine.NotifyCodeInvalidated();
    const bool afterInv = (engine.CurrentCodeEpoch() == ep0 + 1u) &&
                          (engine.PromotedCount() == 0u) &&
                          (engine.TotalPromotedBytes() == 0u) &&
                          (engine.DirtyCandidateCount() == 0u) &&
                          (engine.LookupPromoted(BlockDomain::EeFunction, kPc, kHash) == nullptr);
    engine.Shutdown();
    return beforeInv && afterInv;
}

// 单元测试 4：自适应热切退化自动回退
bool TestDegradeRollback()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 30u;
    cfg.verifyWindowFrames = 60u;
    cfg.p95DegradeRatio = 1.08f;

    GSDx11Config gsCfg{};
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, nullptr);

    // 基线窗口 15ms
    for (uint32_t f = 1u; f <= 60u; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 15.0f;
        engine.RecordFrameAndTick(s);
    }

    HotSwitchableState next = engine.CurrentHotState();
    next.batchMaxPrims = 128u;
    const bool applied = (engine.TryApplyHotSwitch(AdaptiveActionId::BatchMaxPrims, next, 60u) ==
                          SwitchDecisionStatus::Applied);

    // 验证窗口内注入 22ms 退化
    for (uint32_t f = 61u; f <= 150u; ++f)
    {
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 22.0f;
        engine.RecordFrameAndTick(s);
    }

    const bool rolledBack = (engine.RollbackCount() >= 1u &&
                             engine.CurrentHotState().batchMaxPrims == 256u);
    engine.Shutdown();
    return applied && rolledBack;
}

// 单元测试 5：高频并发 worker 提升 + 主线程连续 tick/invalidate 压力（验证无死锁/无崩溃）
bool TestConcurrentWorkerAndTickStress()
{
    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableIncrementalTick = true;
    cfg.windowFrames = 15u;
    cfg.hotMinHits = 16u;
    cfg.hotMinCycles = 16000ull;
    cfg.maxPromotedCacheEntries = 32u;

    GSDx11Config gsCfg{};
    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash, MakeFastBuilder(built));

    for (uint32_t f = 1u; f <= 1200u; ++f)
    {
        for (uint32_t k = 0u; k < 24u; ++k)
        {
            const uint32_t pc = 0x00110000u + k * 0x80u;
            const uint64_t h = 0x900000ull + k;
            (void)engine.LookupPromoted(BlockDomain::EeFunction, pc, h);
            engine.RecordBlockHit(BlockDomain::EeFunction, pc, h, 2000ull);
        }
        if (f == 400u || f == 800u)
        {
            engine.NotifyCodeInvalidated();
        }
        FrameTelemetrySample s{};
        s.frameIndex = f;
        s.frameTimeMs = 16.0f;
        engine.RecordFrameAndTick(s);
    }
    const bool ok = engine.IsWorkerRunning() &&
                    (engine.TotalPromotedBytes() <= RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    engine.Shutdown();
    return ok;
}

struct BenchOptions
{
    uint32_t frames = 36000u;
    uint32_t rounds = 5u;
    bool incremental = false;
    bool withWorker = true;
    bool injectFaults = false;
    bool pinThread = false;
};

struct RoundSummary
{
    double minWallUs = 0.0;
    double avgWallUs = 0.0;
    double p50WallUs = 0.0;
    double p95WallUs = 0.0;
    double p99WallUs = 0.0;
    double maxWallUs = 0.0;
    double maxLookupWallUs = 0.0;
    double maxTickWallUs = 0.0;
    double p99CpuEstUs = 0.0;
    double maxCpuEstUs = 0.0;
    uint32_t maxWallFrame = 0u;
    bool maxWasDecay = false;
    bool maxWasWindow = false;
    uint32_t maxCommitted = 0u;
    bool maxPreemptionSuspect = false;
    uint64_t totalThreadCpuUs = 0ull;
    uint64_t snapshotHash = 0ull;
    size_t peakBytes = 0u;
    uint32_t finalPromoted = 0u;
    bool workerStarted = false;
};

RoundSummary RunIsolatedRound(const BenchOptions &opt)
{
    RoundSummary out{};

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.enableIncrementalTick = opt.incremental;
    cfg.enableStageProbe = true;
    cfg.windowFrames = 60u;
    cfg.decayWindowFrames = 300u;
    cfg.hotMinHits = 128u;
    cfg.hotMinCycles = 50000ull;

    GSDx11Config gsCfg{};
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;

    std::atomic<uint32_t> built{0u};
    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, kTestImageHash,
                      opt.withWorker ? MakeFastBuilder(built) : PromotionBuilderFn{});
    out.workerStarted = engine.IsWorkerRunning();

    std::vector<double> wallUsList;
    std::vector<double> cpuEstUsList;
    wallUsList.reserve(opt.frames);
    cpuEstUsList.reserve(opt.frames);

    const uint64_t cpuBeforeUs = ReadThreadCpuUs();

    for (uint32_t frame = 1u; frame <= opt.frames; ++frame)
    {
        if (opt.injectFaults && frame == 15000u)
        {
            engine.NotifyCodeInvalidated();
        }

        const auto t0 = std::chrono::steady_clock::now();
        const uint64_t c0 = ReadThreadCycles();

        // 模拟 16 个热块的 Lookup + RecordBlockHit（与审计补充口径一致）
        for (uint32_t i = 0u; i < 16u; ++i)
        {
            const uint32_t pc = 0x00100000u + i * 0x100u;
            const uint64_t h = 0x700000ull + i;
            (void)engine.LookupPromoted(BlockDomain::EeFunction, pc, h);
            engine.RecordBlockHit(BlockDomain::EeFunction, pc, h, 2400ull, true, (frame & 3u) != 0u);
        }
        const auto tAfterLookup = std::chrono::steady_clock::now();

        FrameTelemetrySample sample{};
        sample.frameIndex = frame;
        sample.timestampUs = static_cast<uint64_t>(frame) * 16667ull;
        sample.frameTimeMs = 15.8f;
        sample.gsPrims = 1200u;
        sample.gsDraws = 64u;
        engine.RecordFrameAndTick(sample);

        const uint64_t c1 = ReadThreadCycles();
        const auto t1 = std::chrono::steady_clock::now();

        const double wallUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
        const double lookupUs = std::chrono::duration<double, std::micro>(tAfterLookup - t0).count();
        const double tickUs = std::chrono::duration<double, std::micro>(t1 - tAfterLookup).count();
        const double cpuEstUs = static_cast<double>(c1 - c0) / (kNominalCpuGhz * 1000.0);

        wallUsList.push_back(wallUs);
        cpuEstUsList.push_back(cpuEstUs);
        if (lookupUs > out.maxLookupWallUs) out.maxLookupWallUs = lookupUs;
        if (tickUs > out.maxTickWallUs) out.maxTickWallUs = tickUs;

        if (wallUs > out.maxWallUs)
        {
            const TickStageTiming &st = engine.LastTickStageTiming();
            out.maxWallUs = wallUs;
            out.maxWallFrame = frame;
            out.maxWasDecay = st.ranDecay;
            out.maxWasWindow = st.ranWindowAgg;
            out.maxCommitted = st.committedCount;
            // 墙钟显著大于线程真实执行周期（>4x 且差值 >500us），判定为 OS 抢占嫌疑
            out.maxPreemptionSuspect = (wallUs > 500.0 && wallUs > cpuEstUs * 4.0 && (wallUs - cpuEstUs) > 500.0);
        }

        if (engine.TotalPromotedBytes() > out.peakBytes)
        {
            out.peakBytes = engine.TotalPromotedBytes();
        }
    }

    out.totalThreadCpuUs = ReadThreadCpuUs() - cpuBeforeUs;
    out.finalPromoted = engine.PromotedCount();

    double sum = 0.0;
    for (double v : wallUsList) sum += v;
    out.avgWallUs = sum / static_cast<double>(wallUsList.size());
    std::sort(wallUsList.begin(), wallUsList.end());
    std::sort(cpuEstUsList.begin(), cpuEstUsList.end());

    const size_t n = wallUsList.size();
    out.minWallUs = wallUsList.front();
    out.p50WallUs = wallUsList[(n - 1u) * 50u / 100u];
    out.p95WallUs = wallUsList[(n - 1u) * 95u / 100u];
    out.p99WallUs = wallUsList[(n - 1u) * 99u / 100u];
    out.p99CpuEstUs = cpuEstUsList[(n - 1u) * 99u / 100u];
    out.maxCpuEstUs = cpuEstUsList.back();

    uint64_t h = 14695981039346656037ull ^ kTestImageHash;
    FnvMix(h, out.finalPromoted);
    FnvMix(h, static_cast<uint64_t>(out.peakBytes));
    FnvMix(h, engine.CurrentCodeEpoch());
    FnvMix(h, engine.LastWindowAggregate().endFrameIndex);
    out.snapshotHash = h;

    engine.Shutdown();
    return out;
}

} // namespace

int main(int argc, char **argv)
{
    BenchOptions opt{};
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--incremental") == 0) opt.incremental = true;
        else if (std::strcmp(argv[i], "--no-worker") == 0) opt.withWorker = false;
        else if (std::strcmp(argv[i], "--inject") == 0) opt.injectFaults = true;
        else if (std::strcmp(argv[i], "--pin") == 0) opt.pinThread = true;
        else if (std::strcmp(argv[i], "--rounds") == 0 && i + 1 < argc)
        {
            opt.rounds = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
        else if (std::strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
        {
            opt.frames = static_cast<uint32_t>(std::strtoul(argv[++i], nullptr, 10));
        }
    }

    // 1. 先跑确定性单元测试
    const bool t1 = TestDefaultDisabled();
    const bool t2 = TestIncrementalAgingAndCooldown();
    const bool t3 = TestEpochInvalidation();
    const bool t4 = TestDegradeRollback();
    const bool t5 = TestConcurrentWorkerAndTickStress();
    std::printf("[UNIT] default_off=%s aging_cooldown=%s epoch_inv=%s rollback=%s concurrent=%s\n",
                t1 ? "PASS" : "FAIL", t2 ? "PASS" : "FAIL", t3 ? "PASS" : "FAIL",
                t4 ? "PASS" : "FAIL", t5 ? "PASS" : "FAIL");
    if (!(t1 && t2 && t3 && t4 && t5)) return 1;

    // 2. 可选绑核与高优先级隔离（用于证伪 Windows 调度抢占）
    uintptr_t affinityMask = 0u;
#ifdef _WIN32
    if (opt.pinThread)
    {
        affinityMask = static_cast<uintptr_t>(1u << 2u); // 绑定至逻辑核 2，避开 CPU0 默认中断
        (void)::SetThreadAffinityMask(::GetCurrentThread(), static_cast<DWORD_PTR>(affinityMask));
        (void)::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    }
#endif

    std::printf("[BENCH] frames=%u rounds=%u incremental=%d worker=%d inject=%d pin=%d affinity=0x%zx\n",
                opt.frames, opt.rounds, opt.incremental ? 1 : 0, opt.withWorker ? 1 : 0,
                opt.injectFaults ? 1 : 0, opt.pinThread ? 1 : 0, affinityMask);

    for (uint32_t r = 1u; r <= opt.rounds; ++r)
    {
        const RoundSummary s = RunIsolatedRound(opt);
        std::printf("round=%u worker_started=%d wall_us[min=%.2f avg=%.2f p50=%.2f p95=%.2f p99=%.2f max=%.2f] "
                    "sub_max[lookup=%.2f tick=%.2f] cpu_est_us[p99=%.2f max=%.2f] "
                    "max_ctx[frame=%u decay=%d win=%d commit=%u preempt_suspect=%d] "
                    "thread_cpu_us=%llu promoted=%u peak_bytes=%zu hash=0x%016llX\n",
                    r, s.workerStarted ? 1 : 0,
                    s.minWallUs, s.avgWallUs, s.p50WallUs, s.p95WallUs, s.p99WallUs, s.maxWallUs,
                    s.maxLookupWallUs, s.maxTickWallUs, s.p99CpuEstUs, s.maxCpuEstUs,
                    s.maxWallFrame, s.maxWasDecay ? 1 : 0, s.maxWasWindow ? 1 : 0,
                    s.maxCommitted, s.maxPreemptionSuspect ? 1 : 0,
                    static_cast<unsigned long long>(s.totalThreadCpuUs),
                    s.finalPromoted, s.peakBytes,
                    static_cast<unsigned long long>(s.snapshotHash));
    }
    return 0;
}
```

#### 编译与运行命令（Windows MSVC / Developer PowerShell）

```powershell
# 1. 编译（在仓库根目录执行，使用 /O2 与 C++20）
cl /nologo /std:c++20 /O2 /EHsc /W3 /I ps2xRuntime/include `
  ps2xRuntime/src/lib/recomp_feedback.cpp `
  ps2xRuntime/tests/recomp_feedback_isolation_test.cpp `
  /Fe:recomp_feedback_isolation_test.exe

# 2. 对照复测矩阵（建议每组 5 轮 × 36000 帧）
# G1：老路径 + builder=nullptr（贴近真机 Runtime 当前实态）
.\recomp_feedback_isolation_test.exe --no-worker --rounds 5 --frames 36000

# G2：老路径 + worker=ON（默认调度 vs 绑核高优先级）
.\recomp_feedback_isolation_test.exe --rounds 5 --frames 36000
.\recomp_feedback_isolation_test.exe --pin --rounds 5 --frames 36000

# G3：增量路径 + worker=ON + 绑核高优先级（不注入 / 注入两套）
.\recomp_feedback_isolation_test.exe --incremental --pin --rounds 5 --frames 36000
.\recomp_feedback_isolation_test.exe --incremental --inject --pin --rounds 5 --frames 36000
```

若在 G2/G3 出现墙钟 `max > 2 ms` 且输出 `preempt_suspect=1`（同时 `cpu_est_us[max] < 100 µs`），即可直接确认为外部 OS 调度抢占而非引擎算法问题；若 `preempt_suspect=0` 且 `cpu_est_us[max]` 同步飙高，则用 WPR/ETW 对该帧号时间戳做精确采样定位。
WebChannel 会话已建立并关闭 (SID=CvI2PG...imEA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d845ccd7665838e0 requestId=r_5983184318592e1f responseId=rc_8297189d3196cc60
生成遥测: 出 16.0K tok · 解码 142.3 t/s (峰值 380) · 端到端 80.9 t/s · 首字 75.4s · 总 197.9s
