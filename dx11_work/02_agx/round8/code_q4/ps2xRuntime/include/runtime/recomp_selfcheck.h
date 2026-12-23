#pragma once

#include "runtime/ee_native_state.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps2x::selfcheck
{

enum class DiffSeverity : uint8_t
{
    ExactMatch = 0u,       // 逐比特完全一致
    AcceptableApprox = 1u, // 仅在显式允许 ULP 容差内的浮点尾数近似
    MustRollbackBug = 2u,  // 任何整型/标志/PC/内存/周期/超界浮点差异，必须回退并熔断
    WatchdogTimeout = 3u,  // 超过步数或墙钟超时，疑似死循环或安全点缺失
};

enum class TripReason : uint32_t
{
    None = 0u,
    EeSnapshotMismatch = 1u,
    Vu1SnapshotMismatch = 2u,
    WatchdogTimeout = 3u,
    UndoLogOverflowOrFail = 4u,
    DeviceLostOrExternal = 5u,
};

struct SelfCheckConfig
{
    bool enabled = false;                   // PS2X_RECOMP_SELFCHECK=1
    uint64_t seed = 0x9E3779B97F4A7C15ull;  // PS2X_RECOMP_SELFCHECK_SEED
    uint32_t maxFloatUlp = 0u;              // 默认 0：严格逐比特比对
    uint32_t maxSteps = 100000u;            // 单样本最大执行步数
    uint32_t maxWallMs = 2000u;             // 单样本墙钟超时（毫秒）
    uint32_t fallbackCooldownMs = 0u;       // PS2X_RECOMP_FALLBACK_COOLDOWN_MS：0 表示永久锁死不自动恢复
    uint32_t maxTripsBeforeLock = 1u;       // PS2X_RECOMP_MAX_TRIPS：达到此次数永久锁死（默认 1 即首次熔断锁死）
    bool autoTripKillSwitch = true;
};

inline const SelfCheckConfig &LoadSelfCheckConfigOnce() noexcept
{
    static const SelfCheckConfig kCfg = []() noexcept {
        SelfCheckConfig cfg{};
        if (const char *en = std::getenv("PS2X_RECOMP_SELFCHECK"))
        {
            cfg.enabled = (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0 ||
                           std::strcmp(en, "TRUE") == 0 || std::strcmp(en, "on") == 0);
        }
        if (const char *s = std::getenv("PS2X_RECOMP_SELFCHECK_SEED"))
        {
            char *end = nullptr;
            unsigned long long v = std::strtoull(s, &end, 0);
            if (end != s && v != 0ull)
                cfg.seed = static_cast<uint64_t>(v);
        }
        if (const char *cd = std::getenv("PS2X_RECOMP_FALLBACK_COOLDOWN_MS"))
        {
            char *end = nullptr;
            unsigned long v = std::strtoul(cd, &end, 10);
            if (end != cd && v <= 0xFFFFFFFFul)
                cfg.fallbackCooldownMs = static_cast<uint32_t>(v);
        }
        if (const char *mt = std::getenv("PS2X_RECOMP_MAX_TRIPS"))
        {
            char *end = nullptr;
            unsigned long v = std::strtoul(mt, &end, 10);
            if (end != mt && v >= 1ul && v <= 0xFFFFFFFFul)
                cfg.maxTripsBeforeLock = static_cast<uint32_t>(v);
        }
        return cfg;
    }();
    return kCfg;
}

// 确定性 PRNG（xorshift64*），保证跨平台、跨次运行的合成测试序列完全可复现
class DeterministicRng
{
public:
    explicit DeterministicRng(uint64_t seed) noexcept
        : m_state(seed != 0ull ? seed : 0x9E3779B97F4A7C15ull) {}

    uint64_t nextU64() noexcept
    {
        uint64_t x = m_state;
        x ^= x >> 12;
        x ^= x << 25;
        x ^= x >> 27;
        m_state = x;
        return x * 2685821657736338717ull;
    }

    uint32_t nextU32() noexcept { return static_cast<uint32_t>(nextU64() >> 32); }

private:
    uint64_t m_state;
};

// EE 可序列化精确快照（用于 A/B 块前、块后、回退点比对）
struct EeStateSnapshot
{
    std::array<std::array<uint64_t, 2>, 32> gpr{}; // 32 x 128-bit GPR
    std::array<uint32_t, 32> fprBits{};            // IEEE-754 位表示
    uint32_t fpuAccBits = 0u;
    uint32_t fcr31 = 0u;
    uint64_t hi = 0ull;
    uint64_t lo = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t cop0Cause = 0u;
    uint32_t cop0Epc = 0u;
    uint64_t cycles = 0ull;
};

// 调度与周期回归指标
struct ScheduleRegressionMetrics
{
    uint32_t sliceBudgetCycles = 0u;
    uint64_t safepointTriggers = 0ull;
    uint64_t interruptsInjected = 0ull;
    uint64_t missingFuncFallbacks = 0ull;
    uint64_t fallbackCount = 0ull;
    uint64_t undoRollbackCount = 0ull;
    uint64_t guardRejectCount = 0ull;
    uint64_t elapsedWallUs = 0ull;
};

struct DiffReport
{
    DiffSeverity severity = DiffSeverity::ExactMatch;
    std::string firstMismatchField{};
    uint64_t baselineBits = 0ull;
    uint64_t fastPathBits = 0ull;
    uint32_t mismatchCount = 0u;
    ScheduleRegressionMetrics metrics{};
};

// 按有序整数空间计算两个 IEEE-754 float 的 ULP 距离
inline uint32_t FloatUlpDistance(uint32_t aBits, uint32_t bBits) noexcept
{
    if (aBits == bBits)
        return 0u;
    auto toOrdered = [](uint32_t bits) noexcept -> uint32_t {
        return (bits & 0x80000000u) != 0u ? (~bits + 1u) : (bits | 0x80000000u);
    };
    const uint32_t oa = toOrdered(aBits);
    const uint32_t ob = toOrdered(bBits);
    return oa >= ob ? (oa - ob) : (ob - oa);
}

inline void RecordMismatch(DiffReport &rep,
                           DiffSeverity sev,
                           const char *field,
                           uint64_t baseVal,
                           uint64_t fastVal)
{
    ++rep.mismatchCount;
    if (static_cast<uint8_t>(sev) > static_cast<uint8_t>(rep.severity))
    {
        rep.severity = sev;
        rep.firstMismatchField = field;
        rep.baselineBits = baseVal;
        rep.fastPathBits = fastVal;
    }
}

// 逐比特比对 EE 快照（S1 原生提供，不依赖 VU1）
inline DiffReport CompareEeSnapshots(const EeStateSnapshot &base,
                                     const EeStateSnapshot &fast,
                                     uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    if (base.pc != fast.pc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.pc", base.pc, fast.pc);
    if (base.hi != fast.hi)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.hi", base.hi, fast.hi);
    if (base.lo != fast.lo)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.lo", base.lo, fast.lo);
    if (base.fcr31 != fast.fcr31)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.fcr31", base.fcr31, fast.fcr31);
    if (base.cop0Status != fast.cop0Status)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.status", base.cop0Status, fast.cop0Status);
    if (base.cop0Cause != fast.cop0Cause)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.cause", base.cop0Cause, fast.cop0Cause);
    if (base.cop0Epc != fast.cop0Epc)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.cop0.epc", base.cop0Epc, fast.cop0Epc);

    for (size_t i = 0; i < 32; ++i)
    {
        if (base.gpr[i][0] != fast.gpr[i][0] || base.gpr[i][1] != fast.gpr[i][1])
        {
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.gpr", base.gpr[i][0], fast.gpr[i][0]);
        }
        const uint32_t ulp = FloatUlpDistance(base.fprBits[i], fast.fprBits[i]);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, "ee.fpr", base.fprBits[i], fast.fprBits[i]);
        }
    }

    const uint32_t accUlp = FloatUlpDistance(base.fpuAccBits, fast.fpuAccBits);
    if (accUlp > 0u)
    {
        const DiffSeverity sev = (accUlp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                         : DiffSeverity::MustRollbackBug;
        RecordMismatch(rep, sev, "ee.fpu_acc", base.fpuAccBits, fast.fpuAccBits);
    }
    return rep;
}

// 运行期全局熔断器：支持瞬时传播到 EeSafepointControl、可选冷却窗口与永久锁死
class SelfCheckKillSwitch
{
public:
    static uint64_t steadyNowMs() noexcept
    {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }

    // 绑定活跃的 EE 安全点控制块（由 PS2Runtime::initialize 调用，析构时解绑）
    void bindEeSafepoint(ps2x::ee::EeSafepointControl *ctrl) noexcept
    {
        m_boundSafepoint.store(ctrl, std::memory_order_release);
        if (ctrl != nullptr && isTripped())
        {
            ctrl->raiseFlag(ps2x::ee::kSafepointForceFallback);
        }
    }

    bool isTripped() const noexcept
    {
        if (m_permanentlyLocked.load(std::memory_order_acquire))
            return true;
        if (!m_tripped.load(std::memory_order_acquire))
            return false;

        // 若配置了非 0 冷却期且尚未达到永久锁死次数，到期后允许尝试恢复
        const uint64_t untilMs = m_cooldownUntilMs.load(std::memory_order_acquire);
        if (untilMs != 0ull && steadyNowMs() >= untilMs)
        {
            return false;
        }
        return true;
    }

    bool isPermanentlyLocked() const noexcept
    {
        return m_permanentlyLocked.load(std::memory_order_acquire);
    }

    TripReason lastReason() const noexcept
    {
        return static_cast<TripReason>(m_lastReason.load(std::memory_order_acquire));
    }

    uint32_t tripCount() const noexcept
    {
        return m_tripCount.load(std::memory_order_acquire);
    }

    void trip(TripReason reason = TripReason::EeSnapshotMismatch, bool forcePermanent = false) noexcept
    {
        const auto &cfg = LoadSelfCheckConfigOnce();
        m_lastReason.store(static_cast<uint32_t>(reason), std::memory_order_release);
        const uint32_t count = m_tripCount.fetch_add(1u, std::memory_order_acq_rel) + 1u;
        m_tripped.store(true, std::memory_order_release);

        // 默认 cooldownMs==0 或达到 maxTripsBeforeLock 或显式 forcePermanent，均永久锁死至进程退出
        if (forcePermanent || cfg.fallbackCooldownMs == 0u || count >= cfg.maxTripsBeforeLock)
        {
            m_permanentlyLocked.store(true, std::memory_order_release);
            m_cooldownUntilMs.store(0ull, std::memory_order_release);
        }
        else
        {
            m_cooldownUntilMs.store(steadyNowMs() + cfg.fallbackCooldownMs, std::memory_order_release);
        }

        // 同步抬升 EE 安全点强制回退位，保证正在运行的重编译循环立即退出到精确基线
        if (auto *ctrl = m_boundSafepoint.load(std::memory_order_acquire))
        {
            ctrl->raiseFlag(ps2x::ee::kSafepointForceFallback);
        }
    }

    // 仅限离线单元测试或显式重置调用
    void resetForTests() noexcept
    {
        m_permanentlyLocked.store(false, std::memory_order_release);
        m_tripped.store(false, std::memory_order_release);
        m_cooldownUntilMs.store(0ull, std::memory_order_release);
        m_tripCount.store(0u, std::memory_order_release);
        m_lastReason.store(static_cast<uint32_t>(TripReason::None), std::memory_order_release);
        if (auto *ctrl = m_boundSafepoint.load(std::memory_order_acquire))
        {
            ctrl->clearFlag(ps2x::ee::kSafepointForceFallback);
        }
    }

private:
    std::atomic<bool> m_tripped{false};
    std::atomic<bool> m_permanentlyLocked{false};
    std::atomic<uint64_t> m_cooldownUntilMs{0ull};
    std::atomic<uint32_t> m_tripCount{0u};
    std::atomic<uint32_t> m_lastReason{static_cast<uint32_t>(TripReason::None)};
    std::atomic<ps2x::ee::EeSafepointControl *> m_boundSafepoint{nullptr};
};

// 进程唯一全局熔断器（EE、VU1、自检脚手架共享）
inline SelfCheckKillSwitch &GlobalSelfCheckKillSwitch() noexcept
{
    static SelfCheckKillSwitch kInstance{};
    return kInstance;
}

// 通用 A/B 双跑驱动器（带墙钟看门狗与自动熔断）
template <typename SnapshotT, typename RunBaselineFn, typename RunFastFn, typename CompareFn>
inline DiffReport RunAbSelfCheck(const SelfCheckConfig &cfg,
                                 SelfCheckKillSwitch &killSwitch,
                                 TripReason mismatchReason,
                                 RunBaselineFn &&runBaseline,
                                 RunFastFn &&runFast,
                                 CompareFn &&compareFn)
{
    const auto t0 = std::chrono::steady_clock::now();
    const SnapshotT baseSnap = runBaseline();
    const SnapshotT fastSnap = runFast();
    const auto t1 = std::chrono::steady_clock::now();

    const uint64_t elapsedUs =
        static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());

    if (elapsedUs > static_cast<uint64_t>(cfg.maxWallMs) * 1000ull)
    {
        DiffReport timeoutRep{};
        timeoutRep.severity = DiffSeverity::WatchdogTimeout;
        timeoutRep.firstMismatchField = "watchdog.wall_ms";
        timeoutRep.metrics.elapsedWallUs = elapsedUs;
        if (cfg.autoTripKillSwitch)
            killSwitch.trip(TripReason::WatchdogTimeout, /*forcePermanent=*/true);
        return timeoutRep;
    }

    DiffReport rep = compareFn(baseSnap, fastSnap, cfg.maxFloatUlp);
    rep.metrics.elapsedWallUs = elapsedUs;

    if (rep.severity == DiffSeverity::MustRollbackBug && cfg.autoTripKillSwitch)
    {
        killSwitch.trip(mismatchReason, /*forcePermanent=*/false);
    }
    return rep;
}

} // namespace ps2x::selfcheck