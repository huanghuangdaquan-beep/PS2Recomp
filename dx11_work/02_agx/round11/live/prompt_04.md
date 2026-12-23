# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Round11 Q4 · 反馈引擎 `RecordFrameAndTick` max 尖峰 21.6ms：扫描/增量化审查与隔离复测

## 实测现象（长 trace 36000 帧）

- top10 单帧耗时全部落在 **tick 开销**（`RecordFrameAndTick` 内时间），没有 committed 或退化注入帧。
- 聚合：avg **5.85µs**、p95 **4.70µs**（注意 avg 高于 p95，说明存在少量长尾）；max **21.6ms**。
- 目标机 i3-4170 2C4T，HD4400/UMA，需区分：**引擎自身算法开销**、锁竞争/线程抢占/调度抖动、Windows 计时与电源/热节流、GPU Present 阻塞被错误计入帧 tick。

## 必须回答（先结论，再补丁/复测方案）

1. 逐行审查 `recomp_feedback.cpp:269-358`（`RecordFrameAndTick`/tick 主路径）及 `evaluateHotCandidates`、`applyAgingDecay`、`evaluateAdaptivePolicy`（以实际函数/行为准）：
   - 是否存在每帧全表 O(n) 扫描、map/vector 排序/拷贝、`std::function`/堆分配、锁内执行 I/O 或 GPU 同步、日志格式化、定时器/睡眠、容器扩容与 rehash；
   - 老化/衰减/候选评估是否可改为增量（时间戳惰性衰减、最小堆/桶/有序统计、脏标记、批量/异步/双缓冲），给复杂度与最坏耗时对比，不预设加速倍数；
   - 若 21.6ms 更像 OS 抢占/中断/同步等待，给**可证伪的隔离测量**（线程亲和、独立高优先级测试线程、`QueryThreadCycleTime`/`QPC`、排除 GPU/音频/磁盘、CPU 频率与温度、多轮统计、perf/ETW 或最小内嵌探针），不要仅凭 avg/p95 就声称算法问题。
2. 给可直接落盘的**最小增量改造**（默认 0 或严格修复开关；env 名/字段/默认值/读取落点齐全）：
   - 热路径只做 O(1) 计数与时间戳更新；重评估/老化/提交移到低优先级或可跳过的批处理，并保留正确性（epoch、收敛、promotion/demotion/rollback、反馈开关默认关）；
   - 明确哪些状态必须在锁内、哪些可无锁/单写者；不得引入数据竞争或改变双跑哈希语义；
   - 若判断当前算法已经是增量、长尾来自外部，给“不改算法”的证据与必要的计时边界修复（例如把 GPU 等待/ Present 从 feedback tick 中分离）。
3. 隔离复测与验收口径：
   - 固定帧数（≥36000）、固定注入/不注入两套、多轮（建议 ≥5 轮）、同机器同电源策略；报告 min/avg/p50/p95/p99/max、max 出现帧号与当时状态、worker CPU、缓存字节、收敛帧、双跑哈希；
   - 建议阈值（需说明依据，非承诺）：默认关闭时零行为变化；开启后 p99 与 max 不出现异常长尾，例如 max 远低于 1 帧预算且无新增分配/锁等待；若无法在本机证明，标待真机/ETW 复核。
4. 自检/单元测试：对老化、epoch 失效、promotion 提交、退化回退、并发 tick 的确定性测试；给编译运行命令。

## 前情

round10 Q5 已给 ≥36000 帧长 trace smoke、真机只读 trace 接口与默认全关裁决；本轮新数据说明 avg 5.85µs/p95 4.70µs 与 21.6ms 长尾需要单独归因。可复用 `recomp_feedback_long_trace.cpp` 增加 per-frame 阶段埋点（只在开关开启时采集，默认零开销）。

## 子代理1 审计补充（最新）

- `tickUs` 计时窗口内还包含约 **16 次 `Lookup`/`RecordHit`**；因此排查时不要只看 `evaluateHotCandidates`/老化函数，应把这 16 次查询与命中记录的哈希/锁/容器访问一起分段计时。
- 21.6ms 尖峰**不对应 60/300 帧的收敛边界**，不能用“周期性重评估/提交”单一解释；需在同一帧内区分：反馈引擎 CPU、EE/VU 模拟、GPU/Present 等待、OS 调度与线程抢占。
- 当前真实 Runtime 很可能以 **`builder=nullptr` 初始化、后台 worker 不启动**；因此“worker 0%/异步提交”的结论不能直接外推到真机。复测需显式记录 worker 是否启动、实际线程数、线程亲和性、CPU 时间（线程级 `GetThreadTimes`/`QueryThreadCycleTime`）与墙钟 QPC，并增加绑核/关 worker 的对照。
- 若增量改造会改变 tick 内锁范围或触发后台构建，必须保证默认关时无额外线程/分配；开启时给出可关闭的异步/批处理边界。

## 嵌入源码


----- FILE: ps2xRuntime/src/lib/recomp_feedback.cpp -----
// File: ps2xRuntime/src/lib/recomp_feedback.cpp
// 说明：运行期反馈学习闭环完整实现（纯 CPU、零 LLM/NN、默认关闭、可确定性复现）。
#include "runtime/recomp_feedback.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
std::string GetEnvString(const char *name)
{
    if (name == nullptr) return {};
#ifdef _MSC_VER
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr)
    {
        return {};
    }
    std::string result(buf);
    std::free(buf);
    return result;
#else
    const char *val = std::getenv(name);
    return val ? std::string(val) : std::string();
#endif
}

bool ParseEnvBool(const char *name, bool defaultVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    return (s == "1" || s == "true" || s == "TRUE" || s == "on" || s == "ON");
}

uint32_t ParseEnvU32(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 10);
    if (end == s.c_str()) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint32_t>(v);
}

uint64_t ParseEnvU64(const char *name, uint64_t defaultVal, uint64_t minVal, uint64_t maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (end == s.c_str()) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint64_t>(v);
}

float ParseEnvFloat(const char *name, float defaultVal, float minVal, float maxVal)
{
    const std::string s = GetEnvString(name);
    if (s.empty()) return defaultVal;
    char *end = nullptr;
    const float v = std::strtof(s.c_str(), &end);
    if (end == s.c_str() || !std::isfinite(v)) return defaultVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return v;
}

// PGO 二进制文件头（固定小端布局）
struct PgoFileHeader
{
    char magic[8];
    uint32_t version;
    uint32_t flags;
    uint64_t codeImageHash64;
    uint64_t totalFrames;
    uint32_t windowCount;
    uint32_t entryCount;
    uint32_t payloadCrc32;
    uint32_t reserved;
};
static constexpr char kPgoMagic[8] = {'P', 'S', '2', 'P', 'G', 'O', '0', '1'};
static constexpr uint32_t kPgoVersion = 1u;

} // namespace

const RecompFeedbackConfig &LoadRecompFeedbackConfigFromEnv()
{
    static const RecompFeedbackConfig kCfg = []() {
        RecompFeedbackConfig c{};
        c.enable = ParseEnvBool("PS2X_FEEDBACK_ENABLE", false);
        c.enableHotPromotion = ParseEnvBool("PS2X_FEEDBACK_PROMOTION", false);
        c.enableAdaptiveSwitches = ParseEnvBool("PS2X_FEEDBACK_ADAPTIVE", false);
        c.allowVisualScaling = ParseEnvBool("PS2X_FEEDBACK_ALLOW_VISUAL_SCALE", false);
        c.diagLogging = ParseEnvBool("PS2X_FEEDBACK_DIAG", false);

        c.windowFrames = ParseEnvU32("PS2X_FEEDBACK_WINDOW_FRAMES", 60u, 15u, 3600u);
        c.decayWindowFrames = ParseEnvU32("PS2X_FEEDBACK_DECAY_FRAMES", 300u, 60u, 18000u);
        c.maxOverheadUs = ParseEnvU32("PS2X_FEEDBACK_MAX_OVERHEAD_US", 200u, 50u, 2000u);

        c.hotMinHits = ParseEnvU32("PS2X_FEEDBACK_HOT_MIN_HITS", 256u, 16u, 1000000u);
        c.hotMinCycles = ParseEnvU64("PS2X_FEEDBACK_HOT_MIN_CYCLES", 500000ull, 1000ull, 1000000000000ull);
        c.hotCycleSharePermille = ParseEnvU32("PS2X_FEEDBACK_HOT_SHARE_PM", 15u, 1u, 500u);
        c.maxFallbackPermille = ParseEnvU32("PS2X_FEEDBACK_MAX_FB_PM", 50u, 1u, 500u);
        c.maxPromotedFallbacks = ParseEnvU32("PS2X_FEEDBACK_MAX_PROMOTED_FB", 2u, 1u, 64u);
        c.demoteCooldownFrames = ParseEnvU32("PS2X_FEEDBACK_DEMOTE_COOLDOWN", 600u, 60u, 36000u);
        c.maxDemotionsBeforeBlacklist = ParseEnvU32("PS2X_FEEDBACK_MAX_DEMOTIONS", 3u, 1u, 16u);

        c.maxPromotedCacheEntries = ParseEnvU32("PS2X_FEEDBACK_CACHE_MAX", 512u, 32u, 4096u);
        c.maxWorkerBatchPerTick = ParseEnvU32("PS2X_FEEDBACK_WORKER_BATCH", 4u, 1u, 16u);

        c.switchCooldownFrames = ParseEnvU32("PS2X_FEEDBACK_SWITCH_COOLDOWN", 180u, 60u, 3600u);
        c.verifyWindowFrames = ParseEnvU32("PS2X_FEEDBACK_VERIFY_FRAMES", 120u, 30u, 1800u);
        c.maxSwitchesPer3600Frames = ParseEnvU32("PS2X_FEEDBACK_MAX_SWITCHES_MIN", 6u, 1u, 30u);
        c.maxRollbacksBeforeFreeze = ParseEnvU32("PS2X_FEEDBACK_MAX_ROLLBACKS", 3u, 1u, 16u);
        c.p95DegradeRatio = ParseEnvFloat("PS2X_FEEDBACK_P95_DEGRADE", 1.08f, 1.02f, 2.0f);
        c.maxFrameDegradeRatio = ParseEnvFloat("PS2X_FEEDBACK_MAX_DEGRADE", 1.25f, 1.05f, 3.0f);
        c.eeSliceBudgetDefault = ParseEnvU32("PS2X_FEEDBACK_EE_SLICE", 1024u, 256u, 4096u);

        c.pgoProfilePath = GetEnvString("PS2X_FEEDBACK_PGO_PATH");
        c.pgoOrderOutputPath = GetEnvString("PS2X_FEEDBACK_PGO_ORDER_OUT");
        c.pgoLoadOnStart = ParseEnvBool("PS2X_FEEDBACK_PGO_LOAD", false);
        c.pgoSaveOnShutdown = ParseEnvBool("PS2X_FEEDBACK_PGO_SAVE", false);
        return c;
    }();
    return kCfg;
}

namespace ps2x::feedback
{

RecompFeedbackEngine::RecompFeedbackEngine() = default;

RecompFeedbackEngine::~RecompFeedbackEngine()
{
    Shutdown();
}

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

    // 仅当总开关打开时才激活采样与可选后台提升线程
    enabled_.store(cfg_.enable, std::memory_order_release);
    if (!cfg_.enable)
    {
        return;
    }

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

void RecompFeedbackEngine::Shutdown()
{
    if (enabled_.load(std::memory_order_relaxed))
    {
        if (cfg_.pgoSaveOnShutdown && !cfg_.pgoProfilePath.empty())
        {
            (void)SavePgoProfile(cfg_.pgoProfilePath);
        }
        if (!cfg_.pgoOrderOutputPath.empty())
        {
            (void)ExportSymbolOrderFile(cfg_.pgoOrderOutputPath);
        }
    }

    enabled_.store(false, std::memory_order_release);

    if (workerStarted_)
    {
        workerStop_.store(true, std::memory_order_release);
        workerWakeCv_.notify_all();
        if (worker_.joinable())
        {
            worker_.join();
        }
        workerStarted_ = false;
    }

    requestQueue_.ClearOnSingleThread();
    readyQueue_.ClearOnSingleThread();
    ownedArtifacts_.clear();
    retiredArtifacts_.clear();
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

void RecompFeedbackEngine::RecordFrameAndTick(const FrameTelemetrySample &sample)
{
    // 关闭时零 QPC、零写缓冲
    if (!IsEnabled()) return;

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
        (void)CommitReadyPromotionsOnMainThread();
    }

    // 指数衰减窗口：防止历史热点永久占槽
    if (framesSinceDecay_ >= cfg_.decayWindowFrames)
    {
        applyAgingDecay();
        framesSinceDecay_ = 0u;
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

        if (cfg_.enableHotPromotion)
        {
            evaluateHotCandidates();
        }
        if (cfg_.enableAdaptiveSwitches)
        {
            evaluateAdaptivePolicy(agg);
        }

        const auto t1 = std::chrono::steady_clock::now();
        agg.overheadUs = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        lastAggregate_ = agg;

        windowTotalCycles_ = 0ull;
        framesSinceWindow_ = 0u;
    }
}

size_t RecompFeedbackEngine::hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept
{
    uint64_t h = (static_cast<uint64_t>(domain) << 56) ^
                 (static_cast<uint64_t>(epoch) << 32) ^
                 static_cast<uint64_t>(pcOrKey);
    // SplitMix64 混合，保证开放寻址分布均匀
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<size_t>(h) & (kHotTableCapacity - 1u);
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

    ++e->hitCount;
    e->totalCycles += cycles;
    e->lastHitFrame = static_cast<uint32_t>(totalFrames_);
    windowTotalCycles_ += cycles;

    if (hasBranch)
    {
        if (branchTaken) ++e->branchTaken;
        else ++e->branchNotTaken;
    }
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
                detachOwnedArtifact(oldPtr);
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

void RecompFeedbackEngine::applyAgingDecay() noexcept
{
    for (auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Empty) continue;
        e.hitCount >>= 1u;
        e.totalCycles >>= 1u;
        e.branchTaken >>= 1u;
        e.branchNotTaken >>= 1u;
        if (e.state == HotBlockState::Cooldown &&
            static_cast<uint32_t>(totalFrames_) >= e.cooldownUntilFrame)
        {
            e.state = HotBlockState::Cold;
            e.fallbackCount = 0u;
        }
    }
}

void RecompFeedbackEngine::evaluateHotCandidates() noexcept
{
    if (!workerStarted_ || promotedCount_ >= cfg_.maxPromotedCacheEntries) return;

    const uint32_t epoch = codeEpoch_.load(std::memory_order_relaxed);
    uint32_t dispatched = 0u;

    for (auto &e : hotTable_)
    {
        if (dispatched >= cfg_.maxWorkerBatchPerTick) break;
        if (e.state != HotBlockState::Cold && e.state != HotBlockState::Candidate) continue;
        if (e.codeEpoch != epoch) continue;
        if (static_cast<uint32_t>(totalFrames_) < e.cooldownUntilFrame) continue;

        // 计算回退率（千分比），过高则拒绝提升
        const uint32_t fbPermille = (e.hitCount > 0u)
            ? static_cast<uint32_t>((static_cast<uint64_t>(e.fallbackCount) * 1000ull) / e.hitCount)
            : 0u;
        if (fbPermille >= cfg_.maxFallbackPermille) continue;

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
            enqueuePromotionRequest(e, targetTier);
            ++dispatched;
        }
    }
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
        detachOwnedArtifact(oldPtr);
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

void RecompFeedbackEngine::retireOldArtifact(std::unique_ptr<PromotedArtifact> artifact)
{
    if (artifact)
    {
        retiredArtifacts_.push_back(std::move(artifact));
    }
}

void RecompFeedbackEngine::detachOwnedArtifact(const PromotedArtifact *rawPtr) noexcept
{
    if (rawPtr == nullptr) return;
    for (size_t i = 0u; i < ownedArtifacts_.size(); ++i)
    {
        if (ownedArtifacts_[i].get() == rawPtr)
        {
            std::unique_ptr<PromotedArtifact> owned = std::move(ownedArtifacts_[i]);
            if (i + 1u < ownedArtifacts_.size())
            {
                ownedArtifacts_[i] = std::move(ownedArtifacts_.back());
            }
            ownedArtifacts_.pop_back();
            retireOldArtifact(std::move(owned));
            return;
        }
    }
}

void RecompFeedbackEngine::NotifyCodeInvalidated() noexcept
{
    codeEpoch_.fetch_add(1u, std::memory_order_acq_rel);
    for (auto &e : hotTable_)
    {
        if (e.state == HotBlockState::Promoted || e.state == HotBlockState::Promoting)
        {
            const PromotedArtifact *oldPtr = e.promoted.exchange(nullptr, std::memory_order_acq_rel);
            detachOwnedArtifact(oldPtr);
            e.tier = ExecutionTier::Tier0Baseline;
            e.state = HotBlockState::Cold;
        }
    }
    promotedCount_ = 0u;
    totalPromotedBytes_ = 0u;
}

void RecompFeedbackEngine::NotifyConfigChanged() noexcept
{
    configEpoch_.fetch_add(1u, std::memory_order_acq_rel);
}

uint32_t RecompFeedbackEngine::ComputeCrc32(const uint8_t *data, size_t len) noexcept
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i)
    {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b)
        {
            const uint32_t mask = (crc & 1u) ? 0xEDB88320u : 0u;
            crc = (crc >> 1u) ^ mask;
        }
    }
    return ~crc;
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

bool RecompFeedbackEngine::ExportSymbolOrderFile(const std::string &path) const
{
    std::vector<const HotBlockEntry *> sorted;
    sorted.reserve(256u);
    for (const auto &e : hotTable_)
    {
        if (e.state != HotBlockState::Empty && e.hitCount >= cfg_.hotMinHits)
        {
            sorted.push_back(&e);
        }
    }
    std::sort(sorted.begin(), sorted.end(), [](const HotBlockEntry *a, const HotBlockEntry *b) {
        if (a->totalCycles != b->totalCycles) return a->totalCycles > b->totalCycles;
        return a->hitCount > b->hitCount;
    });

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "# PS2X AOT PGO symbol order (use with -O2 / /O2; never -O1 PGO)\n";
    for (const HotBlockEntry *e : sorted)
    {
        const char *prefix = (e->domain == BlockDomain::EeFunction)     ? "ee_fn_"
                             : (e->domain == BlockDomain::EeBasicBlock) ? "ee_bb_"
                                                                            : "vu1_blk_";
        char line[128]{};
        std::snprintf(line, sizeof(line), "%s%08x\n", prefix, e->pcOrKey);
        ofs << line;
    }
    return ofs.good();
}

bool RecompFeedbackEngine::isActionRequiresRestart(AdaptiveActionId action) const noexcept
{
    return static_cast<uint8_t>(action) >= 100u;
}

bool RecompFeedbackEngine::checkMutexConstraints(AdaptiveActionId action,
                                                 const HotSwitchableState &proposed) const noexcept
{
    // compare 模式下强制同步，禁止热切 asyncPull 或跳过完整区域回拷
    if (gsStaticCfg_.enableCompare)
    {
        if (action == AdaptiveActionId::AsyncPull && proposed.asyncPull) return false;
        if (action == AdaptiveActionId::RegionPresentPull && proposed.regionPresentPull) return false;
        if (action == AdaptiveActionId::PerfLadderScale && proposed.perfLadderActive) return false;
    }

    // BatcherV2 与旧 sameStateBatching 互斥；BatcherV2 子参数依赖主开关已启用
    if (action == AdaptiveActionId::SameStateBatching && gsStaticCfg_.useBatcherV2 && proposed.sameStateBatching)
    {
        return false;
    }
    if (action == AdaptiveActionId::BatcherV2MaxPrims && !gsStaticCfg_.useBatcherV2)
    {
        return false;
    }
    if (action == AdaptiveActionId::BatchMaxPrims && !gsStaticCfg_.enableBatching)
    {
        return false;
    }
    return true;
}

SwitchDecisionStatus RecompFeedbackEngine::TryApplyHotSwitch(AdaptiveActionId action,
                                                             const HotSwitchableState &proposed,
                                                             uint64_t currentFrame)
{
    auto recordAudit = [this, currentFrame, action](SwitchDecisionStatus st) {
        auditLog_.push_back(SwitchAuditRecord{currentFrame, action, st, lastAggregate_.p95FrameMs});
        return st;
    };

    if (frozenAtBaseline_)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }

    // 1. 必须重启项直接拒绝
    if (isActionRequiresRestart(action))
    {
        return recordAudit(SwitchDecisionStatus::RejectedRequiresRestart);
    }

    // 2. 像素不变安全边界校验
    if (action == AdaptiveActionId::PerfLadderScale && !cfg_.allowVisualScaling)
    {
        return recordAudit(SwitchDecisionStatus::RejectedSafetyBoundary);
    }

    // 3. 互斥与依赖约束校验
    if (!checkMutexConstraints(action, proposed))
    {
        return recordAudit(SwitchDecisionStatus::RejectedMutexConstraint);
    }

    // 4. 频率与退避冷却限制
    const size_t actIdx = static_cast<size_t>(action);
    if (currentFrame < actionCooldownUntil_[actIdx])
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }
    if (lastSwitchFrame_ > 0ull && (currentFrame - lastSwitchFrame_) < cfg_.switchCooldownFrames)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }
    if (currentFrame - switchRateWindowStart_ >= 3600ull)
    {
        switchRateWindowStart_ = currentFrame;
        switchesInLast3600_ = 0u;
    }
    if (switchesInLast3600_ >= cfg_.maxSwitchesPer3600Frames)
    {
        return recordAudit(SwitchDecisionStatus::RejectedRateLimitOrCooldown);
    }

    // 5. 应用热切并启动观察验证窗
    previousState_ = activeState_;
    activeState_ = proposed;
    activeState_.batchMaxPrims = std::clamp(activeState_.batchMaxPrims, 1u, 256u);
    activeState_.batcherV2MaxPrims = std::clamp(activeState_.batcherV2MaxPrims, 1u, 1024u);
    activeState_.eeSliceBudget = std::clamp(activeState_.eeSliceBudget, 256u, 4096u);

    inVerifyWindow_ = true;
    pendingVerifyAction_ = action;
    verifyStartFrame_ = currentFrame;
    preSwitchP95Ms_ = lastAggregate_.p95FrameMs;
    preSwitchMaxMs_ = lastAggregate_.maxFrameMs;
    preSwitchFallbacks_ = lastAggregate_.totalFallbackCount;

    lastSwitchFrame_ = currentFrame;
    ++switchesInLast3600_;

    return recordAudit(SwitchDecisionStatus::Applied);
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

} // namespace ps2x::feedback
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/recomp_feedback.h -----
// File: ps2xRuntime/include/runtime/recomp_feedback.h
// 说明：统一遥测环形缓冲、热点开放寻址表、后台单线程增量提升与安全点提交、
//       PGO 二进制落盘与符号排序导出、白名单自适应热切与退化回退引擎。
#pragma once

#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/recomp_feedback_config.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ps2x::feedback
{

enum class BlockDomain : uint8_t
{
    EeFunction = 0,
    EeBasicBlock = 1,
    Vu1MicroBlock = 2,
};

enum class HotBlockState : uint8_t
{
    Empty = 0,
    Cold = 1,
    Candidate = 2,
    Promoting = 3,
    Promoted = 4,
    Cooldown = 5,
    Blacklisted = 6,
};

enum class ExecutionTier : uint8_t
{
    Tier0Baseline = 0, // 解释器/慢路径
    Tier1FastPath = 1, // 轻量特化/直调缓存/VU1 O1-O2
    Tier2Fused = 2,    // 高阶特化/VU1 O4 + UndoLog
};

enum class FallbackReason : uint8_t
{
    None = 0,
    GuardReject = 1,
    ReservedOp = 2,
    ConflictOrHazard = 3,
    GuestException = 4,
    UnsupportedBlendOrClut = 5,
    CompareForcedSync = 6,
};

// 单帧遥测样本（64 字节，严格对齐单条缓存行，避免伪共享与 L3 膨胀）
struct alignas(64) FrameTelemetrySample
{
    uint64_t frameIndex = 0ull;
    uint64_t timestampUs = 0ull;
    float frameTimeMs = 0.0f;
    uint32_t gsPrims = 0u;
    uint32_t gsDraws = 0u;
    uint32_t gsUploadBytes = 0u;
    uint32_t gsReadbackBytes = 0u;
    uint32_t eeDispatches = 0u;
    uint32_t vu1Kicks = 0u;
    uint32_t vu1Stalls = 0u;
    uint32_t fallbackCount = 0u;
    uint8_t backendChoice = 0u; // 0=Cpu, 1=Dx11
    uint8_t reserved[11]{};
};
static_assert(sizeof(FrameTelemetrySample) == 64, "FrameTelemetrySample must fit in 64 bytes");

// 周期窗口聚合统计（每 windowFrames 帧计算一次）
struct WindowAggregate
{
    uint64_t endFrameIndex = 0ull;
    uint32_t sampleCount = 0u;
    float avgFrameMs = 0.0f;
    float p50FrameMs = 0.0f;
    float p95FrameMs = 0.0f;
    float p99FrameMs = 0.0f;
    float maxFrameMs = 0.0f;
    uint64_t totalFallbackCount = 0ull;
    uint64_t totalGsDraws = 0ull;
    uint64_t totalGsPrims = 0ull;
    uint64_t totalVu1Stalls = 0ull;
    uint32_t overheadUs = 0u; // 本次聚合耗时（用于验收 < 200us 上限）
};

// 热点块键值（禁止使用游戏名或硬编码特定地址；完全基于运行时 PC/块标识与代码版本）
struct HotBlockKey
{
    BlockDomain domain = BlockDomain::EeBasicBlock;
    uint32_t pcOrKey = 0u;
    uint32_t codeEpoch = 0u;

    bool operator==(const HotBlockKey &rhs) const noexcept
    {
        return domain == rhs.domain && pcOrKey == rhs.pcOrKey && codeEpoch == rhs.codeEpoch;
    }
};

// 不可变提升产物（由后台线程构造，主线程安全点原子交接）
struct PromotedArtifact
{
    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t configEpoch = 0ull;
    ExecutionTier tier = ExecutionTier::Tier1FastPath;
    void *fastEntryPtr = nullptr; // 指向特化 C++ 快路径或分派描述符，仅只读共享
    uint32_t estimatedByteSize = 0u;
};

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

// 后台提升请求
struct PromotionRequest
{
    HotBlockKey key{};
    uint64_t codeHash64 = 0ull;
    uint64_t configEpoch = 0ull;
    ExecutionTier targetTier = ExecutionTier::Tier1FastPath;
};

// 固定容量无锁 SPSC 环形队列（主线程 <-> 单后台提升线程，零堆分配）
template <typename T, size_t CapacityPow2>
class SpscRingQueue
{
    static_assert((CapacityPow2 & (CapacityPow2 - 1u)) == 0u && CapacityPow2 >= 4u,
                  "CapacityPow2 must be power of two >= 4");

public:
    bool TryPush(T &&item) noexcept
    {
        const size_t tail = tail_.load(std::memory_order_relaxed);
        const size_t next = (tail + 1u) & (CapacityPow2 - 1u);
        if (next == head_.load(std::memory_order_acquire))
        {
            return false;
        }
        slots_[tail] = std::move(item);
        tail_.store(next, std::memory_order_release);
        return true;
    }

    bool TryPop(T &out) noexcept
    {
        const size_t head = head_.load(std::memory_order_relaxed);
        if (head == tail_.load(std::memory_order_acquire))
        {
            return false;
        }
        out = std::move(slots_[head]);
        head_.store((head + 1u) & (CapacityPow2 - 1u), std::memory_order_release);
        return true;
    }

    void ClearOnSingleThread() noexcept
    {
        head_.store(0u, std::memory_order_relaxed);
        tail_.store(0u, std::memory_order_relaxed);
    }

private:
    alignas(64) std::atomic<size_t> head_{0u};
    alignas(64) std::atomic<size_t> tail_{0u};
    std::array<T, CapacityPow2> slots_{};
};

// 白名单热切动作枚举（与不可热切项显式隔离）
enum class AdaptiveActionId : uint8_t
{
    SameStateBatching = 0,
    BatchMaxPrims = 1,
    RegionPresentPull = 2,
    AsyncPull = 3,
    BatcherV2MaxPrims = 4,
    EeSliceBudget = 5,
    PerfLadderScale = 6, // 非像素不变；仅 allowVisualScaling=1 && !enableCompare 允许

    // 以下为必须重启项（决策层显式拒绝热切）
    BackendSwitch = 100,
    EnableHwRt = 101,
    EnableCpuAsync = 102,
    RingBytesResize = 103,
    ShaderSemanticsSwitch = 104,
};

enum class SwitchDecisionStatus : uint8_t
{
    Applied = 0,
    NoChange = 1,
    RejectedRequiresRestart = 2,
    RejectedMutexConstraint = 3,
    RejectedSafetyBoundary = 4,
    RejectedRateLimitOrCooldown = 5,
    RolledBackDegraded = 6,
};

// 运行期可热切参数快照（仅存放允许在帧边界热切的像素不变参数）
struct HotSwitchableState
{
    bool sameStateBatching = false;
    uint32_t batchMaxPrims = 256u;
    bool regionPresentPull = true;
    bool asyncPull = false;
    uint32_t batcherV2MaxPrims = 256u;
    uint32_t eeSliceBudget = 1024u;
    bool perfLadderActive = false;
};

struct SwitchAuditRecord
{
    uint64_t frameIndex = 0ull;
    AdaptiveActionId action = AdaptiveActionId::SameStateBatching;
    SwitchDecisionStatus status = SwitchDecisionStatus::NoChange;
    float triggerP95Ms = 0.0f;
};

// PGO 二进制落盘记录（与版本/镜像哈希/CRC32 绑定）
struct PgoProfileRecord
{
    uint8_t domain = 0u;
    uint8_t recommendedTier = 0u;
    uint16_t reserved = 0u;
    uint32_t pcOrKey = 0u;
    uint64_t codeHash64 = 0ull;
    uint32_t hitCount = 0u;
    uint32_t branchTaken = 0u;
    uint32_t branchNotTaken = 0u;
    uint32_t fallbackCount = 0u;
    uint64_t totalCycles = 0ull;
};

// 后台提升构造器回调（由 EE/VU 特化模块注入；默认返回 nullptr 表示回退基线）
using PromotionBuilderFn = std::function<std::unique_ptr<PromotedArtifact>(const PromotionRequest &)>;

class RecompFeedbackEngine
{
public:
    static constexpr size_t kFrameRingCapacity = 256u;
    static constexpr size_t kHotTableCapacity = 4096u; // 必须为 2 的幂
    static constexpr size_t kMaxPromotedArtifactBytes = 2u * 1024u * 1024u; // 产物元数据/缓存上限 2 MiB
    static constexpr size_t kMaxTotalFeedbackBytes    = 4u * 1024u * 1024u; // 反馈子系统总预算上限 4 MiB

    RecompFeedbackEngine();
    ~RecompFeedbackEngine();

    RecompFeedbackEngine(const RecompFeedbackEngine &) = delete;
    RecompFeedbackEngine &operator=(const RecompFeedbackEngine &) = delete;

    // 初始化与复位：绑定当前镜像哈希与 GS 静态配置，启动可选单后台提升线程
    void Initialize(const RecompFeedbackConfig &cfg,
                    const GSDx11Config &gsStaticCfg,
                    uint64_t codeImageHash64,
                    PromotionBuilderFn builder = nullptr);
    void Shutdown();
    void Reset(uint64_t newCodeImageHash64);

    // 热路径零开销快速判定（关闭时单次分支直接返回）
    inline bool IsEnabled() const noexcept { return enabled_.load(std::memory_order_relaxed); }

    // ① 帧级遥测写入与周期聚合（在帧边界 Present 后调用）
    void RecordFrameAndTick(const FrameTelemetrySample &sample);

    // ①② 热点块采样（EE 函数/基本块、VU1 微程序块；关闭时直接短路）
    void RecordBlockHit(BlockDomain domain,
                        uint32_t pcOrKey,
                        uint64_t codeHash64,
                        uint64_t cycles,
                        bool hasBranch = false,
                        bool branchTaken = false) noexcept;

    // 命中守卫拒绝/reserved/冲突/异常时记录回退，必要时立即触发降级与冷却
    void RecordBlockFallback(BlockDomain domain,
                             uint32_t pcOrKey,
                             FallbackReason reason) noexcept;

    // 热路径查询已提交的快路径产物（未提升或已失效返回 nullptr，回退基线）
    const PromotedArtifact *LookupPromoted(BlockDomain domain,
                                           uint32_t pcOrKey,
                                           uint64_t codeHash64) const noexcept;

    // ② 主线程安全点提交：排空后台已完成的提升产物，校验 epoch 后原子发布
    uint32_t CommitReadyPromotionsOnMainThread() noexcept;

    // 代码自修改 / DMA 覆写代码区 / 设置变更时的失效接口
    void NotifyCodeInvalidated() noexcept;
    void NotifyConfigChanged() noexcept;

    // ③ PGO 二进制读写与 AOT 链接器符号排序文件导出
    bool SavePgoProfile(const std::string &path) const;
    bool LoadPgoProfileAndSeed(const std::string &path);
    bool ExportSymbolOrderFile(const std::string &path) const;

    // ④ 自适应开关热切接口（校验白名单、互斥约束、安全边界与退化回退）
    SwitchDecisionStatus TryApplyHotSwitch(AdaptiveActionId action,
                                           const HotSwitchableState &proposed,
                                           uint64_t currentFrame);
    SwitchDecisionStatus ApplyAction(AdaptiveActionId action,
                                     const HotSwitchableState &proposed,
                                     uint64_t currentFrame)
    {
        return TryApplyHotSwitch(action, proposed, currentFrame);
    }
    bool RevertAction(uint64_t currentFrame, bool freezeToBaseline = false) noexcept;
    size_t TotalPromotedBytes() const noexcept { return totalPromotedBytes_; }
    bool IsWorkerRunning() const noexcept { return workerStarted_; }
    const HotSwitchableState &CurrentHotState() const noexcept { return activeState_; }
    bool IsFrozenAtBaseline() const noexcept { return frozenAtBaseline_; }

    // 观测指标与自检访问器
    const WindowAggregate &LastWindowAggregate() const noexcept { return lastAggregate_; }
    uint32_t RollbackCount() const noexcept { return rollbackCount_; }
    uint32_t PromotedCount() const noexcept { return promotedCount_; }
    uint32_t CurrentCodeEpoch() const noexcept { return codeEpoch_.load(std::memory_order_relaxed); }
    const std::vector<SwitchAuditRecord> &AuditLog() const noexcept { return auditLog_; }

    // CRC32 工具（公开以便离线自检验证损坏回退）
    static uint32_t ComputeCrc32(const uint8_t *data, size_t len) noexcept;

private:
    size_t hashSlot(BlockDomain domain, uint32_t pcOrKey, uint32_t epoch) const noexcept;
    HotBlockEntry *findOrInsertEntry(BlockDomain domain,
                                     uint32_t pcOrKey,
                                     uint64_t codeHash64) noexcept;
    void applyAgingDecay() noexcept;
    void evaluateHotCandidates() noexcept;
    void evaluateAdaptivePolicy(const WindowAggregate &agg) noexcept;
    void workerThreadMain();
    bool isActionRequiresRestart(AdaptiveActionId action) const noexcept;
    bool checkMutexConstraints(AdaptiveActionId action,
                               const HotSwitchableState &proposed) const noexcept;
    void enqueuePromotionRequest(const HotBlockEntry &entry, ExecutionTier targetTier) noexcept;
    void retireOldArtifact(std::unique_ptr<PromotedArtifact> artifact);
    // 从 ownedArtifacts_ 中按原始指针摘出并移入退役队列，避免堆产物只增不减
    void detachOwnedArtifact(const PromotedArtifact *rawPtr) noexcept;
    bool evictLruPromotedIfNeeded(uint32_t incomingBytes) noexcept;

    std::atomic<bool> enabled_{false};
    RecompFeedbackConfig cfg_{};
    GSDx11Config gsStaticCfg_{};
    uint64_t codeImageHash64_ = 0ull;

    std::atomic<uint32_t> codeEpoch_{1u};
    std::atomic<uint64_t> configEpoch_{1ull};

    // 帧级环形缓冲与窗口聚合状态
    std::array<FrameTelemetrySample, kFrameRingCapacity> frameRing_{};
    size_t frameRingWrite_ = 0u;
    size_t frameRingCount_ = 0u;
    uint64_t totalFrames_ = 0ull;
    uint32_t framesSinceWindow_ = 0u;
    uint32_t framesSinceDecay_ = 0u;
    uint64_t windowTotalCycles_ = 0ull;
    WindowAggregate lastAggregate_{};

    // 热点开放寻址表
    std::array<HotBlockEntry, kHotTableCapacity> hotTable_{};
    uint32_t activeHotEntries_ = 0u;
    uint32_t promotedCount_ = 0u;
    size_t totalPromotedBytes_ = 0u;

    // 后台单线程增量提升队列与生命周期管理
    PromotionBuilderFn builder_;
    SpscRingQueue<PromotionRequest, 64u> requestQueue_;
    SpscRingQueue<std::unique_ptr<PromotedArtifact>, 64u> readyQueue_;
    std::vector<std::unique_ptr<PromotedArtifact>> ownedArtifacts_;
    std::vector<std::unique_ptr<PromotedArtifact>> retiredArtifacts_;
    std::thread worker_;
    std::mutex workerWakeMutex_;
    std::condition_variable workerWakeCv_;
    std::atomic<bool> workerStop_{false};
    std::atomic<bool> workerHasPending_{false};
    bool workerStarted_ = false;

    // 自适应开关状态、验证观察窗与退化回退
    HotSwitchableState baselineState_{};
    HotSwitchableState activeState_{};
    HotSwitchableState previousState_{};
    bool inVerifyWindow_ = false;
    AdaptiveActionId pendingVerifyAction_ = AdaptiveActionId::SameStateBatching;
    uint64_t verifyStartFrame_ = 0ull;
    float preSwitchP95Ms_ = 0.0f;
    float preSwitchMaxMs_ = 0.0f;
    uint64_t preSwitchFallbacks_ = 0ull;
    uint64_t lastSwitchFrame_ = 0ull;
    uint32_t switchesInLast3600_ = 0u;
    uint64_t switchRateWindowStart_ = 0ull;
    uint32_t rollbackCount_ = 0u;
    bool frozenAtBaseline_ = false;
    std::array<uint64_t, 16u> actionCooldownUntil_{};
    std::array<uint32_t, 16u> actionBackoffLevel_{};
    std::vector<SwitchAuditRecord> auditLog_;
};

} // namespace ps2x::feedback
----- END FILE -----


----- FILE: ps2xRuntime/include/runtime/recomp_feedback_config.h -----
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
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q5/ps2xRuntime/tests/recomp_feedback_long_trace.cpp -----
// File: ps2xRuntime/tests/recomp_feedback_long_trace.cpp
// 说明：>=36000 帧长时合成 trace profiling smoke。
// 覆盖：多窗口/多渲染目标阶段切换、Zipf 风格真实感冷热分布、热点块回退降级与冷却后再提升、
//       黑名单防震荡、代码失效（NotifyCodeInvalidated）后淘汰与重新收敛、
//       自适应热切成功与退化自动回退、多 per-game key（codeImageHash64）隔离与双跑哈希一致。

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
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace
{
using namespace ps2x::feedback;

// 36000 帧 = 10 分钟 @ 60fps
constexpr uint32_t kTotalFrames = 36000u;
constexpr uint32_t kWindowFrames = 60u;
constexpr uint32_t kDecayWindowFrames = 300u;

// 多 per-game 隔离用的两个独立匿名镜像哈希（禁止使用游戏名）
constexpr uint64_t kGameAImageHash = 0x505332584C4F4E47ull;
constexpr uint64_t kGameBImageHash = 0x5053325849534F4Cull;

// 阶段划分帧号
constexpr uint32_t kPhaseHealthySwitchFrame = 3000u;
constexpr uint32_t kPhaseFallbackInjectFrame = 9001u;
constexpr uint32_t kPhaseDegradeSwitchFrame = 9600u;
constexpr uint32_t kPhaseBlacklistCycle2Frame = 10501u;
constexpr uint32_t kPhaseBlacklistCycle3Frame = 12001u;
constexpr uint32_t kPhaseCodeInvalidateFrame = 15000u;

// 热点/温点/冷尾规模：少数热块占绝大多数周期，冷块低命中轮转
constexpr uint32_t kHotBlockCount = 16u;
constexpr uint32_t kWarmBlockCount = 24u;
constexpr uint32_t kColdBlockCount = 512u;

// 硬件口径阈值（i3-4170 2C4T / HD4400 / 12GB DDR3-1333 UMA）
constexpr uint32_t kMaxInitialConvergenceFrame = 600u;
constexpr uint32_t kMaxReconvergenceDeltaFrames = 900u;
constexpr double kMaxAvgFrameOverheadUs = 25.0;
constexpr double kMaxP95FrameOverheadUs = 200.0;
constexpr double kMaxPeakFrameOverheadUs = 2000.0;
constexpr double kMaxIdleCpuPercent = 1.0;

inline void FnvMixU64(uint64_t &h, uint64_t v) noexcept
{
    h ^= v;
    h *= 1099511628211ull;
}

inline uint64_t MakeBlockHash(uint64_t imageHash, uint32_t pc, BlockDomain domain) noexcept
{
    uint64_t h = 14695981039346656037ull ^ imageHash;
    FnvMixU64(h, static_cast<uint64_t>(domain));
    FnvMixU64(h, static_cast<uint64_t>(pc));
    return h;
}

void DummyFastPathEntry() noexcept {}

uint64_t GetProcessCpuTimeUs() noexcept
{
#if defined(_WIN32)
    FILETIME c{}, e{}, k{}, u{};
    if (!GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u))
        return 0ull;
    const auto toU64 = [](const FILETIME &ft) noexcept -> uint64_t
    {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32u) | static_cast<uint64_t>(ft.dwLowDateTime);
    };
    return (toU64(k) + toU64(u)) / 10ull;
#else
    return 0ull;
#endif
}

struct BlockSpec
{
    BlockDomain domain = BlockDomain::EeFunction;
    uint32_t pc = 0u;
    uint32_t hitsPerFrame = 1u;
    uint64_t cyclesPerHit = 100u;
};

// 构造场景 A / 场景 B 的 Zipf 风格热点分布（前 16 个热块覆盖 >85% 执行周期）
std::array<BlockSpec, kHotBlockCount> BuildHotSet(uint32_t baseEePc, uint32_t baseVuPc) noexcept
{
    std::array<BlockSpec, kHotBlockCount> set{};
    for (uint32_t i = 0u; i < kHotBlockCount; ++i)
    {
        const bool isEe = (i < 10u);
        set[i].domain = isEe ? BlockDomain::EeFunction : BlockDomain::Vu1MicroBlock;
        set[i].pc = isEe ? (baseEePc + i * 0x100u) : (baseVuPc + (i - 10u) * 0x40u);
        // 越靠前越热：rank 0..3 极热，rank 4..15 次热
        set[i].hitsPerFrame = (i < 4u) ? (12u - i * 2u) : (4u + (i % 3u));
        set[i].cyclesPerHit = (i < 4u) ? (3200ull - i * 400ull) : (1100ull + (i % 4u) * 200ull);
    }
    return set;
}

// 窗口边界确定性排空后台已构建产物，确保双跑哈希严格一致
void DrainPromotionsDeterministically(RecompFeedbackEngine &engine,
                                     const std::atomic<uint32_t> &builtCount,
                                     uint32_t &committedTotal)
{
    uint32_t idlePolls = 0u;
    for (int spin = 0; spin < 50; ++spin)
    {
        const uint32_t c = engine.CommitReadyPromotionsOnMainThread();
        if (c > 0u)
        {
            committedTotal += c;
            idlePolls = 0u;
        }
        else if (committedTotal >= builtCount.load(std::memory_order_acquire) && ++idlePolls >= 3u)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::microseconds(150));
    }
    committedTotal += engine.CommitReadyPromotionsOnMainThread();
}

struct LongTraceResult
{
    uint64_t snapshotHash = 0ull;
    uint32_t initialConvergenceFrame = 0u;
    uint32_t reconvergenceFrame = 0u;
    double avgFrameOverheadUs = 0.0;
    double p95FrameOverheadUs = 0.0;
    double maxFrameOverheadUs = 0.0;
    double idleCpuPercent = 0.0;
    size_t peakPromotedBytes = 0u;
    size_t finalPromotedBytes = 0u;
    uint32_t finalPromotedCount = 0u;
    uint32_t switchAppliedCount = 0u;
    uint32_t rollbackCount = 0u;
    uint32_t totalInjectedFallbacks = 0u;

    // 退化与失效专项断言结果
    bool restartGuardsPassed = false;
    bool healthySwitchKept = false;
    bool demoteOnFallbackPassed = false;
    bool repromoteAfterCooldownPassed = false;
    bool blacklistStickyPassed = false;
    bool degradeRollbackPassed = false;
    bool invalidateEvictionPassed = false;
    bool reconvergencePassed = false;
};

LongTraceResult RunLongTraceOnce(uint64_t imageHash, uint32_t pcOffsetSalt)
{
    LongTraceResult out{};

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = true;
    cfg.enableAdaptiveSwitches = true;
    cfg.allowVisualScaling = false;
    cfg.windowFrames = kWindowFrames;
    cfg.decayWindowFrames = kDecayWindowFrames;
    cfg.hotMinHits = 128u;
    cfg.hotMinCycles = 50000ull;
    cfg.hotCycleSharePermille = 15u;
    cfg.maxFallbackPermille = 50u;
    cfg.maxPromotedFallbacks = 2u;
    cfg.demoteCooldownFrames = 600u;
    cfg.maxDemotionsBeforeBlacklist = 3u;
    cfg.maxPromotedCacheEntries = 256u;
    cfg.maxWorkerBatchPerTick = 4u;
    cfg.switchCooldownFrames = 180u;
    cfg.verifyWindowFrames = 120u;
    cfg.maxSwitchesPer3600Frames = 6u;
    cfg.maxRollbacksBeforeFreeze = 3u;
    cfg.p95DegradeRatio = 1.08f;
    cfg.maxFrameDegradeRatio = 1.25f;
    cfg.eeSliceBudgetDefault = 1024u;

    GSDx11Config gsCfg{};
    gsCfg.enableCompare = false;
    gsCfg.useBatcherV2 = false;
    gsCfg.enableBatching = true;
    gsCfg.batchMaxPrims = 256u;
    gsCfg.sameStateBatching = false;
    gsCfg.regionPresentPull = true;
    gsCfg.asyncPull = false;
    gsCfg.enablePerfLadder = false;

    std::atomic<uint32_t> builtCount{0u};
    PromotionBuilderFn builder = [&builtCount](const PromotionRequest &req) -> std::unique_ptr<PromotedArtifact>
    {
        auto art = std::make_unique<PromotedArtifact>();
        art->key = req.key;
        art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch;
        art->tier = req.targetTier;
        art->fastEntryPtr = reinterpret_cast<void *>(&DummyFastPathEntry);
        // 模拟真实特化元数据+小块分派表占用（4KiB~8KiB）
        art->estimatedByteSize = (req.targetTier == ExecutionTier::Tier2Fused) ? 8192u : 4096u;
        builtCount.fetch_add(1u, std::memory_order_release);
        return art;
    };

    RecompFeedbackEngine engine;
    engine.Initialize(cfg, gsCfg, imageHash, builder);

    // 校验必须重启项在决策层被直接拒绝
    {
        const HotSwitchableState cur = engine.CurrentHotState();
        const bool r1 = (engine.TryApplyHotSwitch(AdaptiveActionId::BackendSwitch, cur, 1u) ==
                         SwitchDecisionStatus::RejectedRequiresRestart);
        const bool r2 = (engine.TryApplyHotSwitch(AdaptiveActionId::EnableHwRt, cur, 1u) ==
                         SwitchDecisionStatus::RejectedRequiresRestart);
        const bool r3 = (engine.TryApplyHotSwitch(AdaptiveActionId::PerfLadderScale, cur, 1u) ==
                         SwitchDecisionStatus::RejectedSafetyBoundary);
        out.restartGuardsPassed = (r1 && r2 && r3);
    }

    const auto hotSetA = BuildHotSet(0x00100000u + pcOffsetSalt, 0x00000040u + (pcOffsetSalt & 0xFFu));
    const auto hotSetB = BuildHotSet(0x00140000u + pcOffsetSalt, 0x00000440u + (pcOffsetSalt & 0xFFu));

    std::vector<double> frameOverheadsUs;
    frameOverheadsUs.reserve(kTotalFrames);

    std::set<uint64_t> prevHotSet;
    uint32_t stableWindows = 0u;
    uint32_t committedTotal = 0u;
    bool inPostInvalidatePhase = false;

    for (uint32_t frame = 1u; frame <= kTotalFrames; ++frame)
    {
        // 在帧 15000 模拟代码自修改 / overlay DMA 覆盖导致的全局代码失效
        if (frame == kPhaseCodeInvalidateFrame)
        {
            const uint32_t epochBefore = engine.CurrentCodeEpoch();
            engine.NotifyCodeInvalidated();
            const uint32_t epochAfter = engine.CurrentCodeEpoch();

            bool allOldEvicted = (engine.PromotedCount() == 0u &&
                                  engine.TotalPromotedBytes() == 0u &&
                                  epochAfter == epochBefore + 1u);
            for (const auto &b : hotSetA)
            {
                if (engine.LookupPromoted(b.domain, b.pc, MakeBlockHash(imageHash, b.pc, b.domain)) != nullptr)
                {
                    allOldEvicted = false;
                }
            }
            out.invalidateEvictionPassed = allOldEvicted;
            inPostInvalidatePhase = true;
            prevHotSet.clear();
            stableWindows = 0u;
        }

        const auto t0 = std::chrono::steady_clock::now();

        const auto &activeHotSet = inPostInvalidatePhase ? hotSetB : hotSetA;

        // 1. 热点块执行（多窗口/多渲染目标场景下占主体执行周期）
        for (uint32_t i = 0u; i < kHotBlockCount; ++i)
        {
            const auto &b = activeHotSet[i];
            const uint64_t bHash = MakeBlockHash(imageHash, b.pc, b.domain);
            for (uint32_t h = 0u; h < b.hitsPerFrame; ++h)
            {
                (void)engine.LookupPromoted(b.domain, b.pc, bHash);
                engine.RecordBlockHit(b.domain, b.pc, bHash, b.cyclesPerHit, true, ((h + frame) & 3u) != 0u);
            }
        }

        // 2. 温点块（每帧命中 2 个，模拟多渲染目标辅助 pass：阴影/后处理/UI）
        const uint32_t rtPhase = (frame / 1800u) % 4u; // 4 类渲染目标负载周期切换
        for (uint32_t w = 0u; w < 2u; ++w)
        {
            const uint32_t warmIdx = (frame + w * 7u + rtPhase * 5u) % kWarmBlockCount;
            const uint32_t warmPc = (inPostInvalidatePhase ? 0x00180000u : 0x00160000u) +
                                    pcOffsetSalt + warmIdx * 0x80u;
            engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                                  warmPc,
                                  MakeBlockHash(imageHash, warmPc, BlockDomain::EeBasicBlock),
                                  360ull);
        }

        // 3. 冷尾块（512 个冷块稀疏轮转，低命中率，验证冷块不误提升）
        const uint32_t coldPc = 0x00200000u + pcOffsetSalt + (frame % kColdBlockCount) * 0x40u;
        engine.RecordBlockHit(BlockDomain::EeBasicBlock,
                              coldPc,
                              MakeBlockHash(imageHash, coldPc, BlockDomain::EeBasicBlock),
                              60ull);

        // 4. 退化注入：热点块回退降级 -> 冷却恢复 -> 再提升（hotSetA[0]）
        uint32_t frameFallbacks = 0u;
        if (frame == kPhaseFallbackInjectFrame)
        {
            const auto &recoverBlk = hotSetA[0];
            const auto &blacklistBlk = hotSetA[1];
            // 触发 maxPromotedFallbacks=2，立即降级
            engine.RecordBlockFallback(recoverBlk.domain, recoverBlk.pc, FallbackReason::GuardReject);
            engine.RecordBlockFallback(recoverBlk.domain, recoverBlk.pc, FallbackReason::GuardReject);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            frameFallbacks += 4u;
            out.totalInjectedFallbacks += 4u;

            const bool rDemoted = (engine.LookupPromoted(recoverBlk.domain, recoverBlk.pc,
                                                         MakeBlockHash(imageHash, recoverBlk.pc, recoverBlk.domain)) == nullptr);
            const bool bDemoted = (engine.LookupPromoted(blacklistBlk.domain, blacklistBlk.pc,
                                                         MakeBlockHash(imageHash, blacklistBlk.pc, blacklistBlk.domain)) == nullptr);
            out.demoteOnFallbackPassed = (rDemoted && bDemoted);
        }
        else if (frame == kPhaseBlacklistCycle2Frame || frame == kPhaseBlacklistCycle3Frame)
        {
            // 对 hotSetA[1] 继续注入第 2、第 3 次降级，触发永久 Blacklisted
            const auto &blacklistBlk = hotSetA[1];
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            engine.RecordBlockFallback(blacklistBlk.domain, blacklistBlk.pc, FallbackReason::ConflictOrHazard);
            frameFallbacks += 2u;
            out.totalInjectedFallbacks += 2u;
        }

        // 5. 构造多渲染目标帧遥测样本
        FrameTelemetrySample sample{};
        sample.frameIndex = frame;
        sample.timestampUs = static_cast<uint64_t>(frame) * 16667ull;
        sample.gsPrims = 1000u + rtPhase * 450u + (frame % 32u) * 12u;
        sample.gsDraws = 48u + rtPhase * 22u + (frame % 8u);
        sample.gsUploadBytes = 32768u * (rtPhase + 1u);
        sample.gsReadbackBytes = (rtPhase == 3u) ? 16384u : 0u; // 模拟局部帧缓冲回读
        sample.eeDispatches = 120u + rtPhase * 16u;
        sample.vu1Kicks = 14u + rtPhase * 4u;
        sample.vu1Stalls = 2u + rtPhase;
        sample.backendChoice = 1u;

        // 正常波动帧时；在退化热切观察窗内人为注入 p95 与回退尖峰
        const bool inDegradeWindow = (frame > kPhaseDegradeSwitchFrame &&
                                      frame <= kPhaseDegradeSwitchFrame + cfg.verifyWindowFrames + kWindowFrames);
        if (inDegradeWindow)
        {
            sample.frameTimeMs = 24.8f; // 明显高于 15.8 * 1.08，触发自动回退
            sample.fallbackCount = frameFallbacks + 12u;
        }
        else
        {
            sample.frameTimeMs = (frame <= 600u) ? 18.6f : (15.4f + static_cast<float>(rtPhase) * 0.35f);
            sample.fallbackCount = frameFallbacks;
        }

        engine.RecordFrameAndTick(sample);
        committedTotal += engine.CommitReadyPromotionsOnMainThread();

        // 6. 自适应热切验证（帧 3000 健康热切；帧 9600 退化热切）
        if (frame == kPhaseHealthySwitchFrame)
        {
            HotSwitchableState next = engine.CurrentHotState();
            next.eeSliceBudget = 1536u;
            (void)engine.TryApplyHotSwitch(AdaptiveActionId::EeSliceBudget, next, frame);
        }
        else if (frame == kPhaseDegradeSwitchFrame)
        {
            HotSwitchableState next = engine.CurrentHotState();
            next.batchMaxPrims = 128u;
            (void)engine.TryApplyHotSwitch(AdaptiveActionId::BatchMaxPrims, next, frame);
        }

        const auto t1 = std::chrono::steady_clock::now();
        frameOverheadsUs.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());

        out.peakPromotedBytes = std::max(out.peakPromotedBytes, engine.TotalPromotedBytes());

        // 窗口边界：同步排空队列并统计收敛性、退化恢复状态
        if ((frame % kWindowFrames) == 0u)
        {
            DrainPromotionsDeterministically(engine, builtCount, committedTotal);
            out.peakPromotedBytes = std::max(out.peakPromotedBytes, engine.TotalPromotedBytes());

            std::set<uint64_t> curHotSet;
            for (const auto &b : activeHotSet)
            {
                if (engine.LookupPromoted(b.domain, b.pc, MakeBlockHash(imageHash, b.pc, b.domain)) != nullptr)
                {
                    curHotSet.insert((static_cast<uint64_t>(b.domain) << 32u) | b.pc);
                }
            }

            size_t symDiff = 0u;
            for (uint64_t k : curHotSet)
                if (prevHotSet.find(k) == prevHotSet.end()) ++symDiff;
            for (uint64_t k : prevHotSet)
                if (curHotSet.find(k) == curHotSet.end()) ++symDiff;
            const size_t denom = std::max<size_t>(1u, std::max(curHotSet.size(), prevHotSet.size()));
            const double changeRate = static_cast<double>(symDiff) / static_cast<double>(denom);

            if (curHotSet.size() >= (kHotBlockCount - 2u) && changeRate < 0.05)
            {
                ++stableWindows;
                if (!inPostInvalidatePhase && out.initialConvergenceFrame == 0u && stableWindows >= 2u)
                {
                    out.initialConvergenceFrame = frame;
                }
                else if (inPostInvalidatePhase && out.reconvergenceFrame == 0u && stableWindows >= 2u)
                {
                    out.reconvergenceFrame = frame;
                }
            }
            else
            {
                stableWindows = 0u;
            }
            prevHotSet = std::move(curHotSet);
        }

        // 阶段性定点检查
        if (frame == kPhaseHealthySwitchFrame + 300u)
        {
            out.healthySwitchKept = (engine.CurrentHotState().eeSliceBudget == 1536u &&
                                     engine.RollbackCount() == 0u);
        }
        if (frame == kPhaseFallbackInjectFrame + 1499u) // 帧 10500：验证 hotSetA[0] 冷却后已重新提升
        {
            const auto &recoverBlk = hotSetA[0];
            out.repromoteAfterCooldownPassed =
                (engine.LookupPromoted(recoverBlk.domain, recoverBlk.pc,
                                       MakeBlockHash(imageHash, recoverBlk.pc, recoverBlk.domain)) != nullptr);
        }
        if (frame == kPhaseDegradeSwitchFrame + 300u) // 帧 9900：验证退化热切已被自动回退
        {
            out.degradeRollbackPassed = (engine.RollbackCount() >= 1u &&
                                         engine.CurrentHotState().batchMaxPrims == gsCfg.batchMaxPrims);
        }
        if (frame == kPhaseBlacklistCycle3Frame + 1499u) // 帧 13500：验证 hotSetA[1] 黑名单持久生效
        {
            const auto &blacklistBlk = hotSetA[1];
            out.blacklistStickyPassed =
                (engine.LookupPromoted(blacklistBlk.domain, blacklistBlk.pc,
                                       MakeBlockHash(imageHash, blacklistBlk.pc, blacklistBlk.domain)) == nullptr);
        }
    }

    // 空闲 200ms 测量后台线程 CPU 占用
    const uint64_t cpuBeforeUs = GetProcessCpuTimeUs();
    const auto wallBefore = std::chrono::steady_clock::now();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto wallAfter = std::chrono::steady_clock::now();
    const uint64_t cpuAfterUs = GetProcessCpuTimeUs();
    const double wallUs = std::chrono::duration<double, std::micro>(wallAfter - wallBefore).count();
    out.idleCpuPercent = (wallUs > 1.0 && cpuAfterUs >= cpuBeforeUs)
                             ? (static_cast<double>(cpuAfterUs - cpuBeforeUs) * 100.0 / wallUs)
                             : 0.0;

    // 计算单帧开销统计
    double sumUs = 0.0;
    for (double v : frameOverheadsUs) sumUs += v;
    out.avgFrameOverheadUs = sumUs / static_cast<double>(frameOverheadsUs.size());
    std::sort(frameOverheadsUs.begin(), frameOverheadsUs.end());
    out.p95FrameOverheadUs = frameOverheadsUs[static_cast<size_t>(frameOverheadsUs.size() * 95u / 100u)];
    out.maxFrameOverheadUs = frameOverheadsUs.back();

    out.finalPromotedBytes = engine.TotalPromotedBytes();
    out.finalPromotedCount = engine.PromotedCount();
    out.rollbackCount = engine.RollbackCount();
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        if (rec.status == SwitchDecisionStatus::Applied) ++out.switchAppliedCount;
    }
    out.reconvergencePassed = (out.reconvergenceFrame > kPhaseCodeInvalidateFrame &&
                               (out.reconvergenceFrame - kPhaseCodeInvalidateFrame) <= kMaxReconvergenceDeltaFrames);

    // 计算确定性快照哈希（覆盖状态、热表产出、epoch、热切审计与窗口聚合）
    uint64_t h = 14695981039346656037ull ^ imageHash;
    FnvMixU64(h, out.initialConvergenceFrame);
    FnvMixU64(h, out.reconvergenceFrame);
    FnvMixU64(h, out.finalPromotedCount);
    FnvMixU64(h, static_cast<uint64_t>(out.finalPromotedBytes));
    FnvMixU64(h, engine.CurrentCodeEpoch());
    FnvMixU64(h, out.rollbackCount);
    const HotSwitchableState &hs = engine.CurrentHotState();
    FnvMixU64(h, hs.sameStateBatching ? 1ull : 0ull);
    FnvMixU64(h, hs.batchMaxPrims);
    FnvMixU64(h, hs.regionPresentPull ? 1ull : 0ull);
    FnvMixU64(h, hs.asyncPull ? 1ull : 0ull);
    FnvMixU64(h, hs.batcherV2MaxPrims);
    FnvMixU64(h, hs.eeSliceBudget);
    const WindowAggregate &agg = engine.LastWindowAggregate();
    FnvMixU64(h, agg.endFrameIndex);
    FnvMixU64(h, agg.sampleCount);
    FnvMixU64(h, agg.totalGsPrims);
    FnvMixU64(h, agg.totalGsDraws);
    FnvMixU64(h, agg.totalFallbackCount);
    for (const SwitchAuditRecord &rec : engine.AuditLog())
    {
        FnvMixU64(h, rec.frameIndex);
        FnvMixU64(h, static_cast<uint64_t>(rec.action));
        FnvMixU64(h, static_cast<uint64_t>(rec.status));
    }
    out.snapshotHash = h;

    engine.Shutdown();
    return out;
}

// 验证多 per-game key（codeImageHash64）隔离及 CRC32 损坏拒绝
bool RunPerGameKeyIsolationCheck(std::string &diagOut)
{
    namespace fs = std::filesystem;
    const fs::path pgoPath = fs::temp_directory_path() / "ps2x_long_trace_gameA_test.pgo";
    std::error_code ec;
    fs::remove(pgoPath, ec);

    RecompFeedbackConfig cfg{};
    cfg.enable = true;
    cfg.enableHotPromotion = false;
    cfg.hotMinHits = 16u;
    GSDx11Config gsCfg{};

    // 1. Game A 采集并落盘 PGO
    {
        RecompFeedbackEngine gameA;
        gameA.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        for (uint32_t i = 0u; i < 64u; ++i)
        {
            gameA.RecordBlockHit(BlockDomain::EeFunction, 0x00101000u,
                                 MakeBlockHash(kGameAImageHash, 0x00101000u, BlockDomain::EeFunction),
                                 2000ull);
        }
        if (!gameA.SavePgoProfile(pgoPath.string()))
        {
            diagOut = "SavePgoProfile(GameA) failed";
            gameA.Shutdown();
            return false;
        }
        gameA.Shutdown();
    }

    // 2. Game B（不同 imageHash）必须拒绝加载 Game A 的 PGO
    {
        RecompFeedbackEngine gameB;
        gameB.Initialize(cfg, gsCfg, kGameBImageHash, nullptr);
        const bool wrongLoaded = gameB.LoadPgoProfileAndSeed(pgoPath.string());
        gameB.Shutdown();
        if (wrongLoaded)
        {
            diagOut = "GameB erroneously accepted GameA PGO profile";
            fs::remove(pgoPath, ec);
            return false;
        }
    }

    // 3. Game A 新实例必须成功加载同一 imageHash 的 PGO
    {
        RecompFeedbackEngine gameA2;
        gameA2.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        const bool rightLoaded = gameA2.LoadPgoProfileAndSeed(pgoPath.string());
        gameA2.Shutdown();
        if (!rightLoaded)
        {
            diagOut = "GameA failed to reload its own PGO profile";
            fs::remove(pgoPath, ec);
            return false;
        }
    }

    // 4. 篡改 PGO 末字节，CRC32 校验必须拒绝
    {
        std::fstream fio(pgoPath, std::ios::binary | std::ios::in | std::ios::out);
        if (fio.is_open())
        {
            fio.seekg(-1, std::ios::end);
            char last = 0;
            fio.get(last);
            last ^= 0x5A;
            fio.seekp(-1, std::ios::end);
            fio.put(last);
            fio.close();
        }
        RecompFeedbackEngine gameA3;
        gameA3.Initialize(cfg, gsCfg, kGameAImageHash, nullptr);
        const bool corruptLoaded = gameA3.LoadPgoProfileAndSeed(pgoPath.string());
        gameA3.Shutdown();
        fs::remove(pgoPath, ec);
        if (corruptLoaded)
        {
            diagOut = "GameA accepted CRC-corrupted PGO profile";
            return false;
        }
    }

    diagOut = "OK";
    return true;
}

bool RunStaticPolicyGuards()
{
    // 总闸关闭：不启动后台线程
    {
        RecompFeedbackConfig offCfg{};
        offCfg.enable = false;
        offCfg.enableHotPromotion = true;
        GSDx11Config gsCfg{};
        RecompFeedbackEngine offEngine;
        offEngine.Initialize(offCfg, gsCfg, kGameAImageHash, nullptr);
        const bool ok = !offEngine.IsEnabled() && !offEngine.IsWorkerRunning();
        offEngine.Shutdown();
        if (!ok) return false;
    }
    // compare 模式：禁止热切 asyncPull 与 regionPresentPull
    {
        RecompFeedbackConfig cmpCfg{};
        cmpCfg.enable = true;
        cmpCfg.enableAdaptiveSwitches = true;
        GSDx11Config gsCmp{};
        gsCmp.enableCompare = true;
        RecompFeedbackEngine cmpEngine;
        cmpEngine.Initialize(cmpCfg, gsCmp, kGameAImageHash, nullptr);
        HotSwitchableState proposed = cmpEngine.CurrentHotState();
        proposed.asyncPull = true;
        const bool okAsync = (cmpEngine.TryApplyHotSwitch(AdaptiveActionId::AsyncPull, proposed, 10u) ==
                              SwitchDecisionStatus::RejectedMutexConstraint);
        proposed.asyncPull = false;
        proposed.regionPresentPull = true;
        const bool okRegion = (cmpEngine.TryApplyHotSwitch(AdaptiveActionId::RegionPresentPull, proposed, 11u) ==
                               SwitchDecisionStatus::RejectedMutexConstraint);
        cmpEngine.Shutdown();
        if (!okAsync || !okRegion) return false;
    }
    return true;
}

} // namespace

int main()
{
    const bool policyOk = RunStaticPolicyGuards();
    std::string isolationDiag;
    const bool isolationOk = RunPerGameKeyIsolationCheck(isolationDiag);

    // Game A 双跑确定性复核 + Game B 独立隔离跑
    const LongTraceResult runA1 = RunLongTraceOnce(kGameAImageHash, 0x0000u);
    const LongTraceResult runA2 = RunLongTraceOnce(kGameAImageHash, 0x0000u);
    const LongTraceResult runB1 = RunLongTraceOnce(kGameBImageHash, 0x2000u);

    const bool hashMatchA = (runA1.snapshotHash == runA2.snapshotHash);
    const bool hashDistinctAB = (runA1.snapshotHash != runB1.snapshotHash);
    const bool initConvOk = (runA1.initialConvergenceFrame > 0u &&
                             runA1.initialConvergenceFrame <= kMaxInitialConvergenceFrame);
    const bool reconvOk = runA1.reconvergencePassed;
    const bool avgOk = (runA1.avgFrameOverheadUs < kMaxAvgFrameOverheadUs);
    const bool p95Ok = (runA1.p95FrameOverheadUs < kMaxP95FrameOverheadUs);
    const bool maxOk = (runA1.maxFrameOverheadUs < kMaxPeakFrameOverheadUs);
    const bool idleOk = (runA1.idleCpuPercent < kMaxIdleCpuPercent);
    const bool cacheOk = (runA1.peakPromotedBytes <= RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    const bool countOk = (runA1.finalPromotedCount >= (kHotBlockCount - 2u) &&
                          runA1.finalPromotedCount <= 256u &&
                          runA1.rollbackCount >= 1u &&
                          runA1.switchAppliedCount >= 2u);

    const bool functionalOk = policyOk && isolationOk &&
                              runA1.restartGuardsPassed && runA2.restartGuardsPassed &&
                              runA1.healthySwitchKept && runA1.demoteOnFallbackPassed &&
                              runA1.repromoteAfterCooldownPassed && runA1.blacklistStickyPassed &&
                              runA1.degradeRollbackPassed && runA1.invalidateEvictionPassed;

    const bool allPass = functionalOk && hashMatchA && hashDistinctAB &&
                         initConvOk && reconvOk && avgOk && p95Ok && maxOk &&
                         idleOk && cacheOk && countOk;

    std::printf("=== RecompFeedback Long Trace Profiling Smoke (%u frames) ===\n", kTotalFrames);
    std::printf("init_convergence_frame=%u (limit<=%u) reconv_frame=%u (delta=%u, limit<=%u)\n",
                runA1.initialConvergenceFrame, kMaxInitialConvergenceFrame,
                runA1.reconvergenceFrame,
                (runA1.reconvergenceFrame > kPhaseCodeInvalidateFrame)
                    ? (runA1.reconvergenceFrame - kPhaseCodeInvalidateFrame)
                    : 0u,
                kMaxReconvergenceDeltaFrames);
    std::printf("frame_overhead_us: avg=%.2f (<%.1f) p95=%.2f (<%.1f) max=%.2f (<%.1f)\n",
                runA1.avgFrameOverheadUs, kMaxAvgFrameOverheadUs,
                runA1.p95FrameOverheadUs, kMaxP95FrameOverheadUs,
                runA1.maxFrameOverheadUs, kMaxPeakFrameOverheadUs);
    std::printf("worker_idle_cpu_pct=%.2f%% (<%.1f%%) promoted=%u peak_cache_bytes=%zu final_cache_bytes=%zu (limit=%zu)\n",
                runA1.idleCpuPercent, kMaxIdleCpuPercent,
                runA1.finalPromotedCount, runA1.peakPromotedBytes, runA1.finalPromotedBytes,
                RecompFeedbackEngine::kMaxPromotedArtifactBytes);
    std::printf("switches_applied=%u rollbacks=%u injected_fallbacks=%u\n",
                runA1.switchAppliedCount, runA1.rollbackCount, runA1.totalInjectedFallbacks);
    std::printf("checks: policy=%s isolation=%s(%s) restart_guard=%s healthy_sw=%s demote=%s repromote=%s blacklist=%s rollback=%s invalidate=%s\n",
                policyOk ? "PASS" : "FAIL",
                isolationOk ? "PASS" : "FAIL", isolationDiag.c_str(),
                runA1.restartGuardsPassed ? "PASS" : "FAIL",
                runA1.healthySwitchKept ? "PASS" : "FAIL",
                runA1.demoteOnFallbackPassed ? "PASS" : "FAIL",
                runA1.repromoteAfterCooldownPassed ? "PASS" : "FAIL",
                runA1.blacklistStickyPassed ? "PASS" : "FAIL",
                runA1.degradeRollbackPassed ? "PASS" : "FAIL",
                runA1.invalidateEvictionPassed ? "PASS" : "FAIL");
    std::printf("hash_A1=0x%016llX hash_A2=0x%016llX match=%s hash_B1=0x%016llX distinct_AB=%s\n",
                static_cast<unsigned long long>(runA1.snapshotHash),
                static_cast<unsigned long long>(runA2.snapshotHash),
                hashMatchA ? "YES" : "NO",
                static_cast<unsigned long long>(runB1.snapshotHash),
                hashDistinctAB ? "YES" : "NO");
    std::printf("OVERALL_STATUS=%s\n", allPass ? "PASS" : "FAIL");

    if (!allPass)
    {
        std::fprintf(stderr,
                     "[DIAG] FAIL breakdown: functional=%d hashMatchA=%d hashDistinctAB=%d "
                     "initConv=%d reconv=%d avg=%d p95=%d max=%d idle=%d cache=%d count=%d\n",
                     functionalOk ? 1 : 0, hashMatchA ? 1 : 0, hashDistinctAB ? 1 : 0,
                     initConvOk ? 1 : 0, reconvOk ? 1 : 0, avgOk ? 1 : 0,
                     p95Ok ? 1 : 0, maxOk ? 1 : 0, idleOk ? 1 : 0,
                     cacheOk ? 1 : 0, countOk ? 1 : 0);
    }

    return allPass ? 0 : 1;
}
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q5/ps2xRuntime/include/runtime/recomp_feedback_trace.h -----
// File: ps2xRuntime/include/runtime/recomp_feedback_trace.h
// 说明：真实游戏只读 Trace 采集器（默认关、无敏感信息、硬开销熔断自动停采）。
#pragma once

#include "runtime/recomp_feedback.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps2x::feedback
{

enum class TraceStopReason : uint32_t
{
    ActiveOrNormalShutdown = 0u,
    DisabledByConfig = 1u,
    MaxFramesReached = 2u,
    MemoryBudgetExceeded = 3u,
    FrameOverheadExceeded = 4u,
    TotalCpuBudgetExceeded = 5u,
};

struct FeedbackTraceConfig
{
    bool enable = false;                         // env: PS2X_FEEDBACK_TRACE_ENABLE (默认 0)
    uint32_t sampleFrameStride = 1u;             // env: PS2X_FEEDBACK_TRACE_STRIDE (默认 1，每帧采)
    uint32_t maxFrames = 72000u;                 // env: PS2X_FEEDBACK_TRACE_MAX_FRAMES (默认 20min@60fps)
    uint32_t maxFrameOverheadUs = 50u;           // env: PS2X_FEEDBACK_TRACE_MAX_FRAME_US (单帧上限 50us)
    uint32_t maxConsecutiveOverruns = 8u;        // 连续超限帧数触发熔断
    uint64_t maxTotalCpuUs = 500000ull;          // env: PS2X_FEEDBACK_TRACE_MAX_CPU_US (累计上限 500ms)
    size_t maxMemoryBytes = 4u * 1024u * 1024u;  // env: PS2X_FEEDBACK_TRACE_MAX_MEM_BYTES (默认 4 MiB)
    std::string outputBinPath;                   // env: PS2X_FEEDBACK_TRACE_OUT (二进制 .ps2trace)
    std::string outputTsvSummaryPath;            // env: PS2X_FEEDBACK_TRACE_TSV_OUT (可选退出汇总 TSV)
};

// 从环境变量加载只读采集配置（默认全部关闭）
const FeedbackTraceConfig &LoadFeedbackTraceConfigFromEnv();

// 定长帧级只读记录（48 字节，无敏感字符串）
struct TraceFrameRecord
{
    uint64_t frameIndex = 0ull;
    float frameTimeMs = 0.0f;
    uint32_t gsPrims = 0u;
    uint32_t gsDraws = 0u;
    uint32_t gsUploadBytes = 0u;
    uint32_t gsReadbackBytes = 0u;
    uint32_t eeDispatches = 0u;
    uint32_t vu1Kicks = 0u;
    uint32_t vu1Stalls = 0u;
    uint32_t fallbackCount = 0u;
    uint32_t promotedCount = 0u;
    uint32_t promotedBytes = 0u;
};
static_assert(sizeof(TraceFrameRecord) == 48, "TraceFrameRecord must be 48 bytes");

// 定长块级聚合只读记录（40 字节，固定开放寻址表，零热路径分配）
struct TraceBlockRecord
{
    uint32_t pcOrKey = 0u;
    uint8_t domain = 0u;
    uint8_t occupied = 0u;
    uint16_t reserved = 0u;
    uint64_t hitCount = 0ull;
    uint64_t totalCycles = 0ull;
    uint32_t fallbackCount = 0u;
    uint32_t lastHitFrame = 0u;
    uint32_t promotedHits = 0u;
    uint32_t pad = 0u;
};
static_assert(sizeof(TraceBlockRecord) == 40, "TraceBlockRecord must be 40 bytes");

class ReadOnlyTraceCollector
{
public:
    static constexpr size_t kBlockTableCapacity = 4096u; // 2 的幂，占 160 KiB

    ReadOnlyTraceCollector() = default;
    ~ReadOnlyTraceCollector();

    ReadOnlyTraceCollector(const ReadOnlyTraceCollector &) = delete;
    ReadOnlyTraceCollector &operator=(const ReadOnlyTraceCollector &) = delete;

    // 初始化只读采集（绑定匿名 codeImageHash64，不存游戏名/路径等敏感信息）
    void Initialize(const FeedbackTraceConfig &cfg, uint64_t codeImageHash64);

    // 关闭并落盘（仅在退出阶段写盘，严禁热路径 I/O）
    void ShutdownAndFlush();

    // 热路径快速判定：关闭或熔断后单条 relaxed 读直接返回
    inline bool IsActive() const noexcept { return active_.load(std::memory_order_relaxed); }

    // 钩子 1：Present 帧边界只读记录（挂接在 Present 返回后、与 RecordFrameAndTick 同位点）
    void OnFramePresent(const FrameTelemetrySample &sample,
                        const RecompFeedbackEngine *engineReadOnly) noexcept;

    // 钩子 2/3：EE 函数/基本块与 VU1 微程序块只读记录
    void OnBlockHit(BlockDomain domain,
                    uint32_t pcOrKey,
                    uint64_t cycles,
                    bool hitPromoted) noexcept;
    void OnBlockFallback(BlockDomain domain, uint32_t pcOrKey) noexcept;

    // 只读观测状态
    TraceStopReason StopReason() const noexcept { return stopReason_.load(std::memory_order_acquire); }
    size_t RecordedFrameCount() const noexcept { return frames_.size(); }
    uint64_t TotalOverheadUs() const noexcept { return totalOverheadUs_; }
    size_t EstimatedMemoryBytes() const noexcept;

private:
    size_t hashSlot(BlockDomain domain, uint32_t pcOrKey) const noexcept;
    TraceBlockRecord *findOrInsertBlock(BlockDomain domain, uint32_t pcOrKey) noexcept;
    void tripCircuitBreaker(TraceStopReason reason) noexcept;
    bool writeBinaryTrace(const std::string &path) const;
    bool writeTsvSummary(const std::string &path) const;

    std::atomic<bool> active_{false};
    std::atomic<TraceStopReason> stopReason_{TraceStopReason::DisabledByConfig};

    FeedbackTraceConfig cfg_{};
    uint64_t codeImageHash64_ = 0ull;
    uint32_t currentFrame_ = 0u;
    uint32_t consecutiveOverruns_ = 0u;
    uint64_t totalOverheadUs_ = 0ull;
    size_t maxFrameCapacity_ = 0u;

    std::vector<TraceFrameRecord> frames_;
    std::array<TraceBlockRecord, kBlockTableCapacity> blockTable_{};
};

} // namespace ps2x::feedback
----- END FILE -----


----- FILE: dx11_work/02_agx/round10/code_q5/ps2xRuntime/src/lib/recomp_feedback_trace.cpp -----
// File: ps2xRuntime/src/lib/recomp_feedback_trace.cpp
// 说明：真实游戏只读 Trace 采集实现（默认关、CRC32 二进制导出、硬开销熔断）。
#include "runtime/recomp_feedback_trace.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

namespace
{
std::string GetEnvStr(const char *name)
{
    if (name == nullptr) return {};
#ifdef _MSC_VER
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *v = std::getenv(name);
    return v ? std::string(v) : std::string();
#endif
}

bool ParseBool(const char *name, bool defVal)
{
    const std::string s = GetEnvStr(name);
    if (s.empty()) return defVal;
    return (s == "1" || s == "true" || s == "TRUE" || s == "on" || s == "ON");
}

uint64_t ParseU64(const char *name, uint64_t defVal, uint64_t minVal, uint64_t maxVal)
{
    const std::string s = GetEnvStr(name);
    if (s.empty()) return defVal;
    char *end = nullptr;
    const unsigned long long v = std::strtoull(s.c_str(), &end, 10);
    if (end == s.c_str()) return defVal;
    if (v < minVal) return minVal;
    if (v > maxVal) return maxVal;
    return static_cast<uint64_t>(v);
}

struct TraceFileHeader
{
    char magic[8];
    uint32_t version;
    uint32_t stopReason;
    uint64_t codeImageHash64;
    uint64_t totalOverheadUs;
    uint32_t frameCount;
    uint32_t blockCount;
    uint32_t payloadCrc32;
    uint32_t reserved;
};
static constexpr char kTraceMagic[8] = {'P', 'S', '2', 'T', 'R', 'C', '0', '1'};
static constexpr uint32_t kTraceVersion = 1u;
} // namespace

namespace ps2x::feedback
{

const FeedbackTraceConfig &LoadFeedbackTraceConfigFromEnv()
{
    static const FeedbackTraceConfig kCfg = []() {
        FeedbackTraceConfig c{};
        c.enable = ParseBool("PS2X_FEEDBACK_TRACE_ENABLE", false);
        c.sampleFrameStride = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_STRIDE", 1ull, 1ull, 60ull));
        c.maxFrames = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_MAX_FRAMES", 72000ull, 600ull, 360000ull));
        c.maxFrameOverheadUs = static_cast<uint32_t>(ParseU64("PS2X_FEEDBACK_TRACE_MAX_FRAME_US", 50ull, 10ull, 500ull));
        c.maxTotalCpuUs = ParseU64("PS2X_FEEDBACK_TRACE_MAX_CPU_US", 500000ull, 10000ull, 5000000ull);
        c.maxMemoryBytes = static_cast<size_t>(
            ParseU64("PS2X_FEEDBACK_TRACE_MAX_MEM_BYTES", 4ull * 1024ull * 1024ull, 512ull * 1024ull, 16ull * 1024ull * 1024ull));
        c.outputBinPath = GetEnvStr("PS2X_FEEDBACK_TRACE_OUT");
        c.outputTsvSummaryPath = GetEnvStr("PS2X_FEEDBACK_TRACE_TSV_OUT");
        return c;
    }();
    return kCfg;
}

ReadOnlyTraceCollector::~ReadOnlyTraceCollector()
{
    ShutdownAndFlush();
}

void ReadOnlyTraceCollector::Initialize(const FeedbackTraceConfig &cfg, uint64_t codeImageHash64)
{
    active_.store(false, std::memory_order_release);
    cfg_ = cfg;
    codeImageHash64_ = codeImageHash64;
    currentFrame_ = 0u;
    consecutiveOverruns_ = 0u;
    totalOverheadUs_ = 0ull;
    frames_.clear();
    blockTable_.fill(TraceBlockRecord{});

    if (!cfg_.enable)
    {
        stopReason_.store(TraceStopReason::DisabledByConfig, std::memory_order_release);
        return;
    }

    // 根据内存硬上限反算帧缓冲区最大容量，初始化时一次性 reserve，杜绝热路径堆扩容抖动
    const size_t blockTableBytes = sizeof(blockTable_);
    if (cfg_.maxMemoryBytes <= blockTableBytes + sizeof(TraceFrameRecord))
    {
        stopReason_.store(TraceStopReason::MemoryBudgetExceeded, std::memory_order_release);
        return;
    }
    const size_t availForFrames = cfg_.maxMemoryBytes - blockTableBytes;
    maxFrameCapacity_ = std::min<size_t>(cfg_.maxFrames, availForFrames / sizeof(TraceFrameRecord));
    frames_.reserve(maxFrameCapacity_);

    stopReason_.store(TraceStopReason::ActiveOrNormalShutdown, std::memory_order_release);
    active_.store(true, std::memory_order_release);
}

void ReadOnlyTraceCollector::ShutdownAndFlush()
{
    const bool hadData = !frames_.empty();
    active_.store(false, std::memory_order_release);
    if (!cfg_.enable || !hadData) return;

    if (!cfg_.outputBinPath.empty())
    {
        (void)writeBinaryTrace(cfg_.outputBinPath);
    }
    if (!cfg_.outputTsvSummaryPath.empty())
    {
        (void)writeTsvSummary(cfg_.outputTsvSummaryPath);
    }
    frames_.clear();
    frames_.shrink_to_fit();
}

size_t ReadOnlyTraceCollector::EstimatedMemoryBytes() const noexcept
{
    return sizeof(blockTable_) + frames_.capacity() * sizeof(TraceFrameRecord);
}

void ReadOnlyTraceCollector::tripCircuitBreaker(TraceStopReason reason) noexcept
{
    stopReason_.store(reason, std::memory_order_release);
    active_.store(false, std::memory_order_release);
}

size_t ReadOnlyTraceCollector::hashSlot(BlockDomain domain, uint32_t pcOrKey) const noexcept
{
    uint64_t h = (static_cast<uint64_t>(domain) << 48) ^ static_cast<uint64_t>(pcOrKey);
    h ^= h >> 30;
    h *= 0xbf58476d1ce4e5b9ull;
    h ^= h >> 27;
    h *= 0x94d049bb133111ebull;
    h ^= h >> 31;
    return static_cast<size_t>(h) & (kBlockTableCapacity - 1u);
}

TraceBlockRecord *ReadOnlyTraceCollector::findOrInsertBlock(BlockDomain domain, uint32_t pcOrKey) noexcept
{
    const size_t start = hashSlot(domain, pcOrKey);
    const uint8_t domU8 = static_cast<uint8_t>(domain);
    for (size_t probe = 0; probe < 8u; ++probe) // 上限 8 次探测，严格限制单次命中耗时
    {
        TraceBlockRecord &e = blockTable_[(start + probe) & (kBlockTableCapacity - 1u)];
        if (!e.occupied)
        {
            e.pcOrKey = pcOrKey;
            e.domain = domU8;
            e.occupied = 1u;
            return &e;
        }
        if (e.domain == domU8 && e.pcOrKey == pcOrKey)
        {
            return &e;
        }
    }
    // 满链静默丢弃冷尾块，绝不分配堆内存或阻塞游戏线程
    return nullptr;
}

void ReadOnlyTraceCollector::OnBlockHit(BlockDomain domain,
                                        uint32_t pcOrKey,
                                        uint64_t cycles,
                                        bool hitPromoted) noexcept
{
    if (!IsActive()) return;
    if (TraceBlockRecord *e = findOrInsertBlock(domain, pcOrKey))
    {
        ++e->hitCount;
        e->totalCycles += cycles;
        e->lastHitFrame = currentFrame_;
        if (hitPromoted) ++e->promotedHits;
    }
}

void ReadOnlyTraceCollector::OnBlockFallback(BlockDomain domain, uint32_t pcOrKey) noexcept
{
    if (!IsActive()) return;
    if (TraceBlockRecord *e = findOrInsertBlock(domain, pcOrKey))
    {
        ++e->fallbackCount;
    }
}

void ReadOnlyTraceCollector::OnFramePresent(const FrameTelemetrySample &sample,
                                            const RecompFeedbackEngine *engineReadOnly) noexcept
{
    if (!IsActive()) return;

    const auto t0 = std::chrono::steady_clock::now();
    currentFrame_ = static_cast<uint32_t>(sample.frameIndex);

    if (frames_.size() >= maxFrameCapacity_)
    {
        tripCircuitBreaker(TraceStopReason::MaxFramesReached);
        return;
    }

    if ((sample.frameIndex % cfg_.sampleFrameStride) == 0ull)
    {
        TraceFrameRecord rec{};
        rec.frameIndex = sample.frameIndex;
        rec.frameTimeMs = sample.frameTimeMs;
        rec.gsPrims = sample.gsPrims;
        rec.gsDraws = sample.gsDraws;
        rec.gsUploadBytes = sample.gsUploadBytes;
        rec.gsReadbackBytes = sample.gsReadbackBytes;
        rec.eeDispatches = sample.eeDispatches;
        rec.vu1Kicks = sample.vu1Kicks;
        rec.vu1Stalls = sample.vu1Stalls;
        rec.fallbackCount = sample.fallbackCount;
        if (engineReadOnly != nullptr)
        {
            rec.promotedCount = engineReadOnly->PromotedCount();
            rec.promotedBytes = static_cast<uint32_t>(engineReadOnly->TotalPromotedBytes());
        }
        frames_.push_back(rec);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const uint64_t elapsedUs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
    totalOverheadUs_ += elapsedUs;

    // 硬开销熔断：累计 CPU 超限或连续单帧超限立即降级停采
    if (totalOverheadUs_ > cfg_.maxTotalCpuUs)
    {
        tripCircuitBreaker(TraceStopReason::TotalCpuBudgetExceeded);
        return;
    }
    if (elapsedUs > cfg_.maxFrameOverheadUs)
    {
        if (++consecutiveOverruns_ >= cfg_.maxConsecutiveOverruns)
        {
            tripCircuitBreaker(TraceStopReason::FrameOverheadExceeded);
        }
    }
    else
    {
        consecutiveOverruns_ = 0u;
    }
}

bool ReadOnlyTraceCollector::writeBinaryTrace(const std::string &path) const
{
    std::vector<TraceBlockRecord> activeBlocks;
    activeBlocks.reserve(512u);
    for (const auto &b : blockTable_)
    {
        if (b.occupied && b.hitCount > 0ull)
        {
            activeBlocks.push_back(b);
        }
    }

    TraceFileHeader hdr{};
    std::memcpy(hdr.magic, kTraceMagic, sizeof(kTraceMagic));
    hdr.version = kTraceVersion;
    hdr.stopReason = static_cast<uint32_t>(stopReason_.load(std::memory_order_acquire));
    hdr.codeImageHash64 = codeImageHash64_;
    hdr.totalOverheadUs = totalOverheadUs_;
    hdr.frameCount = static_cast<uint32_t>(frames_.size());
    hdr.blockCount = static_cast<uint32_t>(activeBlocks.size());
    hdr.payloadCrc32 = 0u;

    const size_t framesBytes = frames_.size() * sizeof(TraceFrameRecord);
    const size_t blocksBytes = activeBlocks.size() * sizeof(TraceBlockRecord);
    std::vector<uint8_t> crcBuf(sizeof(hdr) + framesBytes + blocksBytes);
    std::memcpy(crcBuf.data(), &hdr, sizeof(hdr));
    if (framesBytes > 0u)
    {
        std::memcpy(crcBuf.data() + sizeof(hdr), frames_.data(), framesBytes);
    }
    if (blocksBytes > 0u)
    {
        std::memcpy(crcBuf.data() + sizeof(hdr) + framesBytes, activeBlocks.data(), blocksBytes);
    }
    hdr.payloadCrc32 = RecompFeedbackEngine::ComputeCrc32(crcBuf.data(), crcBuf.size());

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char *>(&hdr), sizeof(hdr));
    if (framesBytes > 0u)
    {
        ofs.write(reinterpret_cast<const char *>(frames_.data()), static_cast<std::streamsize>(framesBytes));
    }
    if (blocksBytes > 0u)
    {
        ofs.write(reinterpret_cast<const char *>(activeBlocks.data()), static_cast<std::streamsize>(blocksBytes));
    }
    return ofs.good();
}

bool ReadOnlyTraceCollector::writeTsvSummary(const std::string &path) const
{
    std::vector<const TraceBlockRecord *> topBlocks;
    topBlocks.reserve(256u);
    for (const auto &b : blockTable_)
    {
        if (b.occupied && b.hitCount > 0ull) topBlocks.push_back(&b);
    }
    std::sort(topBlocks.begin(), topBlocks.end(), [](const TraceBlockRecord *a, const TraceBlockRecord *b) {
        return a->totalCycles > b->totalCycles;
    });

    std::ofstream ofs(path, std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs << "# ps2x_readonly_trace_summary image_hash=0x" << std::hex << codeImageHash64_
        << std::dec << " frames=" << frames_.size()
        << " stop_reason=" << static_cast<uint32_t>(stopReason_.load(std::memory_order_acquire))
        << " collector_cpu_us=" << totalOverheadUs_ << "\n";
    ofs << "domain\tpc_hex\thits\tpromoted_hits\tfallbacks\ttotal_cycles\tlast_frame\n";
    const size_t limit = std::min<size_t>(topBlocks.size(), 128u);
    for (size_t i = 0; i < limit; ++i)
    {
        const TraceBlockRecord *b = topBlocks[i];
        char line[160]{};
        std::snprintf(line, sizeof(line), "%u\t0x%08X\t%llu\t%u\t%u\t%llu\t%u\n",
                      static_cast<unsigned>(b->domain),
                      b->pcOrKey,
                      static_cast<unsigned long long>(b->hitCount),
                      b->promotedHits,
                      b->fallbackCount,
                      static_cast<unsigned long long>(b->totalCycles),
                      b->lastHitFrame);
        ofs << line;
    }
    return ofs.good();
}

} // namespace ps2x::feedback
----- END FILE -----

