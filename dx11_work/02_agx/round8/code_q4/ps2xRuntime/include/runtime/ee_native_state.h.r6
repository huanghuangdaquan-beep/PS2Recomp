#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

struct R5900Context;

namespace ps2x::ee
{

// 安全点中断/回退原因位掩码（允许同拍合并多个事件）
enum EeSafepointReason : uint32_t
{
    kSafepointNone           = 0u,
    kSafepointSliceExpired   = 1u << 0, // 周期预算耗尽，需交还 EeScheduler
    kSafepointIrqPending     = 1u << 1, // INT0/INT1/Timer 中断挂起
    kSafepointException      = 1u << 2, // 异常地址/陷阱/SYSCALL/BREAK
    kSafepointCopUnusable    = 1u << 3, // COP0/COP1/COP2 未实现或被禁用
    kSafepointCop0StateWrite = 1u << 4, // MTC0/EI/DI/ERET 改变特权或中断屏蔽状态
    kSafepointSmcDirty       = 1u << 5, // 自修改代码或 I-Cache 失效，需重查分派表
    kSafepointMissingFunc    = 1u << 6, // 目标 PC 未静态重编译，回退解释器（瞬态，调度边界消费后清除）
    kSafepointForceFallback  = 1u << 7, // 自检熔断、设备丢失或 kill-switch 强制回退
};

// 原生热状态布局（64B cache line 对齐，适配 Haswell i3-4170 32KB 8-way L1D）
// 仅保留低 64 位标量 GPR 与高频 FPU/HI/LO/PC；128-bit MMI 高 64 位留在 R5900Context 节省 DDR3-1333 UMA 带宽
struct alignas(64) EeNativeHotState
{
    std::array<uint64_t, 32> gprLo{};
    std::array<float, 32> fpr{};

    float fpuAcc = 0.0f;
    uint32_t fcr31 = 0u;
    uint64_t lo = 0ull;
    uint64_t hi = 0ull;
    uint32_t pc = 0u;
    uint32_t cop0Status = 0u;
    uint32_t pendingCycles = 0u;
    uint32_t sliceLimit = 4096u;
    uint32_t dirtyMask = 0u; // bit0=gprLo脏, bit1=fpr脏, bit2=hilo脏
    uint32_t lastSafepoint = kSafepointNone;
};

// 安全点共享原子控制块（由 PS2Runtime 持有，供重编译回边无锁快检）
struct alignas(64) EeSafepointControl
{
    std::atomic<uint32_t> pendingFlags{kSafepointNone}; // 合并中断/SMC/强制回退标志
    std::atomic<uint64_t> smcEpoch{0ull};               // 代码页写入或 CACHE/SYNCI 递增代数
    std::atomic<uint64_t> safepointHits{0ull};          // 安全点命中次数（自检断言指标）
    std::atomic<uint64_t> fallbackCount{0ull};          // 退回旧分派/解释器次数
    std::atomic<uint64_t> missingFuncFallbacks{0ull};   // 缺函数回退计数（非粘性，不锁死后续快路径）

    inline bool hasUrgentEvent() const noexcept
    {
        return pendingFlags.load(std::memory_order_acquire) != kSafepointNone;
    }

    inline void raiseFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_or(static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void clearFlag(EeSafepointReason reason) noexcept
    {
        pendingFlags.fetch_and(~static_cast<uint32_t>(reason), std::memory_order_release);
    }

    inline void notifyCodeModified() noexcept
    {
        // 代码自修改或 I-Cache 刷新：先递增代数再抬标志，确保跨线程可见顺序
        smcEpoch.fetch_add(1ull, std::memory_order_acq_rel);
        raiseFlag(kSafepointSmcDirty);
    }

    inline void resetTransientCounters() noexcept
    {
        safepointHits.store(0ull, std::memory_order_relaxed);
        fallbackCount.store(0ull, std::memory_order_relaxed);
        missingFuncFallbacks.store(0ull, std::memory_order_relaxed);
    }
};

template <typename ContextT>
inline void SyncHotStateFromContext(EeNativeHotState &hot, const ContextT &ctx) noexcept
{
    hot.gprLo[0] = 0ull; // R5900 $zero 恒为 0
    for (size_t i = 1; i < 32; ++i)
    {
        std::memcpy(&hot.gprLo[i], &ctx.r[i], sizeof(uint64_t));
    }
    std::memcpy(hot.fpr.data(), &ctx.f[0], sizeof(float) * 32u);
    hot.fpuAcc = ctx.fpu_acc;
    hot.fcr31 = ctx.fcr31;
    hot.lo = ctx.lo;
    hot.hi = ctx.hi;
    hot.pc = ctx.pc;
    hot.dirtyMask = 0u;
}

template <typename ContextT>
inline void FlushHotStateToContext(const EeNativeHotState &hot, ContextT &ctx) noexcept
{
    if ((hot.dirtyMask & 1u) != 0u)
    {
        for (size_t i = 1; i < 32; ++i)
        {
            std::memcpy(&ctx.r[i], &hot.gprLo[i], sizeof(uint64_t));
        }
    }
    if ((hot.dirtyMask & 2u) != 0u)
    {
        std::memcpy(&ctx.f[0], hot.fpr.data(), sizeof(float) * 32u);
        ctx.fpu_acc = hot.fpuAcc;
        ctx.fcr31 = hot.fcr31;
    }
    if ((hot.dirtyMask & 4u) != 0u)
    {
        ctx.lo = hot.lo;
        ctx.hi = hot.hi;
    }
    ctx.pc = hot.pc;
}

template <typename ContextT>
class EeNativeStateScope
{
public:
    EeNativeStateScope(EeNativeHotState &hot, ContextT &ctx, bool enabled) noexcept
        : m_hot(hot), m_ctx(ctx), m_enabled(enabled)
    {
        if (m_enabled)
            SyncHotStateFromContext(m_hot, m_ctx);
    }

    ~EeNativeStateScope() noexcept
    {
        if (m_enabled)
            FlushHotStateToContext(m_hot, m_ctx);
    }

    EeNativeStateScope(const EeNativeStateScope &) = delete;
    EeNativeStateScope &operator=(const EeNativeStateScope &) = delete;

private:
    EeNativeHotState &m_hot;
    ContextT &m_ctx;
    bool m_enabled = false;
};

} // namespace ps2x::ee