生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 落实EE指令快路径与VU1 native块编译方案
[Agent 状态] 部署EE安全点结构与分派骨架
[Agent 状态] 配置EE快速分派与闭合循环逻辑
[Agent 状态] 集成VU1块级编译与管线状态快照
[Agent 状态] 接入自检熔断与回退保护机制
[思考] 规划你的补丁合入方案
模型输出:
### 核心结论与 round7 留档补丁缺陷裁决

**分阶段合入裁决**：将 `round7/code_q2` 拆为 **3 个严格单向依赖、可独立编译与独立回退的阶段**：
- **S1（地基）**：配置解析、安全点控制、全局自检与熔断器骨架（**零执行路径改动**，仅增头文件与 `PS2Runtime` 惰性成员）。
- **S2（EE 快分派）**：`FunctionEmitter` 去直线 `ctx->pc` 回写 + 安全点插桩 + `EeScheduler` 闭合循环 burst（**仅依赖 S1**，不依赖 S3）。
- **S3（VU1 块级 native）**：VU1 `O1 → O2/O4` 预编译块缓存 + 入口守卫 + 精确 `UndoLog` 回滚闭环（**仅依赖 S1** 与仓库现有 `ps2_vu1_safety_guards.h`，不依赖 S2）。

**合入前必须修正的 5 处 round7 留档代码缺陷**（本方案补丁已全部修复，不得照抄原稿）：
1. **S1↔S3 头文件倒挂**：原 `recomp_selfcheck.h` 直接 `#include "runtime/ps2_vu1.h"`，导致 S1 强耦合 VU1 内部定义。**修复**：将 VU1 快照比对拆入 S3 独立头文件 `ps2_vu1_selfcheck.h`，S1 仅保留核心自检/熔断框架与 EE 快照结构。
2. **`q_08` 熔断器不可见且仅启动时检查**：原 `g_recompSelfCheckKillSwitch` 位于 `ps2_runtime.cpp` 匿名命名空间，外部模块无法触发，且仅在 `initialize()` 末读一次，运行期熔断无法传播。**修复**：升级为进程级 `GlobalSelfCheckKillSwitch()`，支持冷却/永久锁死状态机，并在熔断瞬间同步抬升 `EeSafepointControl` 的 `kSafepointForceFallback` 与阻断 VU1 native 入口。
3. **`q_04` 粘性 `kSafepointMissingFunc` 永久封锁快路径**：原 `EeScheduler.cpp` 缺函数时 `raiseFlag(kSafepointMissingFunc)` 后从未清位，导致后续所有安全点与 burst 永久失效；且未检查线程在 `fastFn` 返回后是否仍处于可运行态。**修复**：缺函数改记非粘性统计计数 `missingFuncFallbacks`（不再污染持久 `pendingFlags`），并在 burst 每步前校验 `hasPendingRecompSafepoint()` 与全局熔断状态。
4. **`q_07` `UndoLog` 记录了错误的写地址（高危数据损坏 bug）**：原 `tryExecuteNativeBlock` 统一用 `vi[VIS(lower)] + IMM11(lower)` 推算写地址；但 R5900/VU1 下校编码中，`SQ`/`ISW` 基址寄存器在 `IT` 字段（`bits[20:16]`）而非 `IS`，`SQI` 地址为 `vi[it]`（无 `imm11`），`SQD` 地址为 `vi[it] - 1`（预递减）。原逻辑回滚时会恢复错误 qword 导致 16KB VU1 数据区静默损坏。**修复**：新增 `ComputeLowerDataStoreQwordIndex()` 按操作码精确解码 `SQ`/`ISW`/`SQI`/`SQD` 目标 qword 索引，且校验 `RecordBeforeWrite` 容量上限。
5. **`q_06` 回滚未清理 `markPairWrites` 残留管线且未接全局熔断**：块执行中途失败回滚时，原代码仅恢复 `m_state`/`m_cycle`/`m_workingClip`/`vuData`，未清理中途写入的挂起管线状态与 `m_pendingHaltD`/`m_pendingHaltT`。**修复**：利用入口守卫“块前管线必空”的不变式，回滚时同步恢复 `m_pendingHaltD`/`m_pendingHaltT` 并调用 `clearPendingPipelines()`，且入口前置校验 `GlobalSelfCheckKillSwitch().isTripped()`。

---

### ① 分阶段合入矩阵与跨阶段依赖边界

| 阶段 | 独立开关（env / 字段 / 默认值 / 读取落点） | 跨阶段依赖 | 去掉其他阶段能否编译 | 关时与现状逐项一致保证 |
| :--- | :--- | :--- | :--- | :--- |
| **S1 地基** | `PS2X_RECOMP_SELFCHECK` (`enabled=false`)<br>`PS2X_RECOMP_SELFCHECK_SEED` (`0x9E3779B97F4A7C15`)<br>`PS2X_RECOMP_FALLBACK_COOLDOWN_MS` (`0`=永久锁死)<br>`PS2X_RECOMP_MAX_TRIPS` (`1`)<br>落点：`LoadSelfCheckConfigOnce()` / `PS2Runtime::initialize()` | 无（仅依赖标准库与 `PS2Runtime`） | 去掉 S2、S3 均可独立编译 | 不修改任何解释器、重编译发射或调度热路径；`m_eeSafepoint` 保持零值 |
| **S2 EE 快分派** | `PS2X_RECOMP_FAST_DISPATCH` (`fastDispatch=false`，发射期+运行期)<br>`PS2X_RECOMP_SAFEPOINTS` (`safepoints=false`，发射期+运行期)<br>`PS2X_RECOMP_CLOSED_LOOP` (`closedLoop=false`，运行期+发射期)<br>`PS2X_RECOMP_NATIVE_STATE` (`nativeState=false`，预留)<br>`PS2X_RECOMP_SLICE_CYCLES` (`sliceCycles=0`→4096)<br>落点：`GetEeRecompConfigOnce()`、`getEmitterFastPathFlags()`、`PS2Runtime::handleRecompSafepoint()`、`EeScheduler.cpp` | 仅依赖 S1 的 `EeRecompConfig`、`EeSafepointReason`、`EeSafepointControl`、`GlobalSelfCheckKillSwitch` 与 `PS2Runtime` 三个接口 | 去掉 S3 可独立编译；**不可**去掉 S1 | 全部默认 0 时，`FunctionEmitter::emit` 产出与 HEAD **逐字节一致**的 C++ 代码；`EeScheduler` 不进入 burst 分支 |
| **S3 VU1 块级 native** | `PS2X_VU1_NATIVE` (`enabled=false`)<br>`PS2X_VU1_NATIVE_TIER` (`tier=O1`，支持 `O1\|O2\|O4`，`NATIVE=0` 时不生效)<br>`PS2X_VU1_FORCE_FALLBACK_REPLAY` (`false`)<br>`PS2X_VU1_UNDO_CHECK` (`false`)<br>落点：`GetVu1NativeConfigOnce()`、`VU1Interpreter::run()` | 仅依赖 S1 的 `GlobalSelfCheckKillSwitch` 与 `recomp_selfcheck.h`（核心定义）+ 现有 `ps2_vu1_safety_guards.h` | 去掉 S2 可独立编译；**不可**去掉 S1 | `PS2X_VU1_NATIVE=0` 时 `VU1Interpreter::run()` 跳过全部 native 块逻辑，零分支进入原 1701 行精确解释器循环 |

---

### Stage S1：地基（配置 / 安全点控制 / 全局自检与熔断骨架）

#### S1 完整文件交付

=== FILE: ps2xRuntime/include/runtime/ee_recomp_config.h ===
```h
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::ee
{

// EE 重编译快路径运行期/发射期统一配置（全部默认关闭，进程级单次解析，热路径零 getenv）
struct EeRecompConfig
{
    bool fastDispatch = false;   // PS2X_RECOMP_FAST_DISPATCH=1：直线指令去逐条 ctx->pc 回写
    bool nativeState = false;    // PS2X_RECOMP_NATIVE_STATE=1：启用原生热状态缓存（预留）
    bool closedLoop = false;     // PS2X_RECOMP_CLOSED_LOOP=1：启用 EeScheduler 闭合循环 burst
    bool safepoints = false;     // PS2X_RECOMP_SAFEPOINTS=1：启用内部跳转目标与特权指令后安全点
    uint32_t sliceCycles = 0u;   // PS2X_RECOMP_SLICE_CYCLES=<N>：0 表示使用默认切片周期 4096

    static constexpr uint32_t kDefaultSliceCycles = 4096u;

    uint32_t effectiveSliceCycles() const noexcept
    {
        return sliceCycles != 0u ? sliceCycles : kDefaultSliceCycles;
    }

    bool anyFastPathEnabled() const noexcept
    {
        return fastDispatch || nativeState || closedLoop || safepoints;
    }
};

namespace detail
{
inline bool parseEnvBool(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr)
        return false;
    return std::strcmp(raw, "1") == 0 ||
           std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 ||
           std::strcmp(raw, "on") == 0;
}

inline uint32_t parseEnvUint32(const char *name) noexcept
{
    const char *raw = std::getenv(name);
    if (raw == nullptr || raw[0] == '\0')
        return 0u;
    char *endPtr = nullptr;
    unsigned long val = std::strtoul(raw, &endPtr, 10);
    if (endPtr == raw || val > 0xFFFFFFFFul)
        return 0u;
    return static_cast<uint32_t>(val);
}
} // namespace detail

// 进程级单次解析，热路径直接读取常引用，避免重复 getenv 与锁开销
inline const EeRecompConfig &GetEeRecompConfigOnce() noexcept
{
    static const EeRecompConfig kConfig = []() noexcept {
        EeRecompConfig cfg{};
        cfg.fastDispatch = detail::parseEnvBool("PS2X_RECOMP_FAST_DISPATCH");
        cfg.nativeState = detail::parseEnvBool("PS2X_RECOMP_NATIVE_STATE");
        cfg.closedLoop = detail::parseEnvBool("PS2X_RECOMP_CLOSED_LOOP");
        cfg.safepoints = detail::parseEnvBool("PS2X_RECOMP_SAFEPOINTS");
        cfg.sliceCycles = detail::parseEnvUint32("PS2X_RECOMP_SLICE_CYCLES");
        return cfg;
    }();
    return kConfig;
}

} // namespace ps2x::ee
```

=== FILE: ps2xRuntime/include/runtime/ee_native_state.h ===
```h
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
```

=== FILE: ps2xRuntime/include/runtime/recomp_fastpath_proto.h ===
```h
#pragma once

#include <cstdint>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#endif

namespace ps2x::fastpath
{

enum class FastPathDomain : uint8_t
{
    Ee = 0u,
    Vu1 = 1u,
};

enum class FastPathStatus : uint8_t
{
    Committed = 0u,          // 快路径完整提交
    DeclinedByGuard = 1u,    // 入口守卫拒绝，未修改任何状态
    YieldSafepoint = 2u,     // 命中安全点/切片预算，正常交还调度器
    RolledBackFallback = 3u, // 执行期发现违例，已无损回滚并要求回退精确路径
};

// 通用块描述符（EE 基本块/函数 与 VU1 微码块统一抽象；禁止任何游戏或地址特化）
struct FastPathBlockDesc
{
    FastPathDomain domain = FastPathDomain::Ee;
    uint32_t entryPc = 0u;
    uint32_t endPc = 0u;
    uint32_t estimatedCycles = 0u;
    uint64_t codeEpoch = 0ull; // 与 SMC/微码代数对齐，变化即自动失效
    uint8_t tier = 0u;         // 0=基线, 1=O1/去PC回写, 2=O2/直线批发射, 4=O4/静态延迟块
};

struct FastPathExecResult
{
    FastPathStatus status = FastPathStatus::DeclinedByGuard;
    uint32_t nextPc = 0u;
    uint32_t cyclesConsumed = 0u;
    uint32_t rejectCode = 0u;
};

using FallbackExecutorFn = void (*)(void *opaqueContext, uint32_t startPc, uint32_t maxCycles);

// 能力探测（x86-64-v2 基线 + AVX2 opt-in 探针，严禁假定 AVX-512）与统一回退分发骨架
class FastPathDispatcherProto
{
public:
    struct CpuCapabilities
    {
        bool hasSse42 = false; // x86-64-v2 基线
        bool hasAvx2 = false;  // CPUID.7 EBX bit5（Haswell i3-4170 仅作 opt-in）
    };

    static CpuCapabilities probeCpuOnce() noexcept
    {
        static const CpuCapabilities kCaps = []() noexcept {
            CpuCapabilities c{};
            c.hasSse42 = true;
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
            int regs[4] = {0, 0, 0, 0};
            __cpuid(regs, 0);
            if (regs[0] >= 7)
            {
                __cpuidex(regs, 7, 0);
                c.hasAvx2 = (regs[1] & (1 << 5)) != 0; // EBX bit 5
            }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
            unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
            __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u));
            if (eax >= 7u)
            {
                __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(7u), "c"(0u));
                c.hasAvx2 = (ebx & (1u << 5)) != 0u;
            }
#endif
            return c;
        }();
        return kCaps;
    }

    template <typename FastFn>
    static FastPathExecResult runWithFallback(const FastPathBlockDesc &desc,
                                              void *opaqueContext,
                                              FastFn &&tryFast,
                                              FallbackExecutorFn fallbackFn,
                                              uint32_t budgetCycles)
    {
        FastPathExecResult res = tryFast(desc, opaqueContext, budgetCycles);
        if (res.status == FastPathStatus::Committed || res.status == FastPathStatus::YieldSafepoint)
        {
            return res;
        }
        if (fallbackFn != nullptr)
        {
            fallbackFn(opaqueContext, desc.entryPc, budgetCycles);
        }
        return res;
    }
};

} // namespace ps2x::fastpath
```

=== FILE: ps2xRuntime/include/runtime/recomp_selfcheck.h ===
```h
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
```

#### S1 函数级补丁

**补丁 S1-A**：`ps2xRuntime/include/ps2_runtime.h`（文件顶部新增 include；`class PS2Runtime` 的 `public:` 与 `private:` 尾部增补）
```cpp
// === 插入位置 1：ps2xRuntime/include/ps2_runtime.h 头文件 include 区 ===
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"

// === 插入位置 2：class PS2Runtime public: 区域尾部 ===
    inline bool hasPendingRecompSafepoint() const noexcept
    {
        return m_eeSafepoint.hasUrgentEvent();
    }

    // 返回 true 表示当前重编译函数必须立即 return 交还 EeScheduler/中央调度器
    bool handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles);

    inline ps2x::ee::EeSafepointControl &eeSafepointControl() noexcept
    {
        return m_eeSafepoint;
    }

// === 插入位置 3：class PS2Runtime private: 区域尾部 ===
    ps2x::ee::EeSafepointControl m_eeSafepoint{};
```

**补丁 S1-B**：`ps2xRuntime/src/lib/ps2_runtime.cpp`（S1 阶段绑定全局熔断器并提供默认透传的 `handleRecompSafepoint`；S2 阶段再替换为完整判定）
```cpp
// === 插入位置 1：ps2xRuntime/src/lib/ps2_runtime.cpp 顶部 include 区 ===
#include "runtime/recomp_selfcheck.h"

// === 插入位置 2：PS2Runtime::initialize(...) 末尾 ===
    // 绑定全局自检熔断器：若离线或运行期已熔断，立刻抬升 kSafepointForceFallback
    ps2x::selfcheck::GlobalSelfCheckKillSwitch().bindEeSafepoint(&m_eeSafepoint);

// === 插入位置 3：PS2Runtime::~PS2Runtime() 开头 ===
    // 析构前解绑，防止进程退出期静态对象访问悬空指针
    ps2x::selfcheck::GlobalSelfCheckKillSwitch().bindEeSafepoint(nullptr);

// === 插入位置 4：ps2xRuntime/src/lib/ps2_runtime.cpp 中央调度函数之后（S1 骨架版） ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    (void)ctx;
    (void)accumulatedCycles;
    // S1 仅提供地基：若全局熔断器已触发则返回 true 强制交还，否则返回 false 零介入
    return ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped();
}
```

**S1 必过自检断言与回退**：
- 断言：`GetEeRecompConfigOnce().anyFastPathEnabled() == false`（默认环境）；`GlobalSelfCheckKillSwitch().trip(...)` 后 `m_eeSafepoint.pendingFlags` 含 `kSafepointForceFallback`；`FloatUlpDistance` 对 `+0.0f`/`-0.0f`/`NaN`/相邻尾数正确计算；`CompareEeSnapshots` 对任一 GPR/FPR/CP0/PC 单比特差异均判 `MustRollbackBug`。
- 失败回退：S1 无执行路径变更，回退仅需撤回上述新增文件与 4 处声明。

---

### Stage S2：EE 快分派（去直线 PC 回写 + 安全点 + 闭合循环）

#### S2 函数级补丁

**补丁 S2-A**：`ps2xRecomp/src/lib/function_emitter.cpp`（替换 lines 14–235；当 4 个开关均为 0 时，发射文本与 HEAD 逐字节一致）
```cpp
// === 替换位置：ps2xRecomp/src/lib/function_emitter.cpp (lines 14-235 完整替换) ===
#include <cstdlib>
#include <cstring>

namespace ps2recomp
{
    namespace
    {
        struct EmitterFastPathFlags
        {
            bool omitLinearPcWrite = false; // PS2X_RECOMP_FAST_DISPATCH=1
            bool emitSafepoints = false;    // PS2X_RECOMP_SAFEPOINTS=1
            bool closedLoop = false;        // PS2X_RECOMP_CLOSED_LOOP=1
            uint32_t sliceCycles = 4096u;   // PS2X_RECOMP_SLICE_CYCLES（0 走默认 4096）
        };

        bool parseEmitterEnvBool(const char *name) noexcept
        {
            const char *raw = std::getenv(name);
            return raw != nullptr &&
                   (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
                    std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0);
        }

        const EmitterFastPathFlags &getEmitterFastPathFlags() noexcept
        {
            static const EmitterFastPathFlags kFlags = []() noexcept {
                EmitterFastPathFlags f{};
                f.omitLinearPcWrite = parseEmitterEnvBool("PS2X_RECOMP_FAST_DISPATCH");
                f.emitSafepoints = parseEmitterEnvBool("PS2X_RECOMP_SAFEPOINTS");
                f.closedLoop = parseEmitterEnvBool("PS2X_RECOMP_CLOSED_LOOP");
                if (const char *raw = std::getenv("PS2X_RECOMP_SLICE_CYCLES"))
                {
                    char *end = nullptr;
                    unsigned long v = std::strtoul(raw, &end, 10);
                    if (end != raw && v > 0ul && v <= 0xFFFFFFFFul)
                        f.sliceCycles = static_cast<uint32_t>(v);
                }
                return f;
            }();
            return kFlags;
        }

        // 判定某条 R5900 指令是否必须在执行前物化精确 ctx->pc
        // 直接解析原始 32-bit MIPS R5900 指令位段，避免依赖易变枚举
        bool requiresExactPc(const Instruction &inst) noexcept
        {
            if (inst.isMmio || inst.hasDelaySlot)
                return true;

            const uint32_t op = (inst.raw >> 26) & 0x3Fu;
            const uint32_t func = inst.raw & 0x3Fu;
            const uint32_t rs = (inst.raw >> 21) & 0x1Fu;
            const uint32_t rt = (inst.raw >> 16) & 0x1Fu;

            // SPECIAL: SYSCALL(0x0C), BREAK(0x0D), SYNC(0x0F), 陷阱 TGE..TNE(0x30..0x36)
            if (op == 0x00u)
            {
                if (func == 0x0Cu || func == 0x0Du || func == 0x0Fu ||
                    (func >= 0x30u && func <= 0x36u))
                {
                    return true;
                }
            }
            // REGIMM: 立即数陷阱 TGEI..TNEI (rt 0x08..0x0E)
            if (op == 0x01u && rt >= 0x08u && rt <= 0x0Eu)
                return true;

            // COP0: MTC0/ERET/EI/DI/TLB 等全部特权操作，必须精确 PC
            if (op == 0x10u)
                return true;

            // CACHE 指令（I-Cache 刷新涉及 SMC，必须精确 PC）
            if (op == 0x2Fu)
                return true;

            // COP2 (VU0 宏模式交互指令) 保留精确 PC 以便与 VU0/VIF 同步
            if (op == 0x12u && rs >= 0x04u)
                return true;

            return false;
        }

        // COP0 特权状态写、CACHE、SYSCALL/BREAK/SYNC 后需要立即检查安全点
        bool requiresPostSafepoint(const Instruction &inst) noexcept
        {
            const uint32_t op = (inst.raw >> 26) & 0x3Fu;
            const uint32_t func = inst.raw & 0x3Fu;
            if (op == 0x10u || op == 0x2Fu)
                return true;
            if (op == 0x00u && (func == 0x0Cu || func == 0x0Du || func == 0x0Fu))
                return true;
            return false;
        }

        Instruction makeSyntheticDelaySlot(uint32_t address)
        {
            Instruction inst{};
            inst.address = address;
            inst.raw = 0;
            inst.opcode = OPCODE_SPECIAL;
            inst.function = SPECIAL_SLL;
            return inst;
        }
    } // namespace

    FunctionEmitter::FunctionEmitter(CodeGenerator &codeGenerator)
        : m_codeGenerator(codeGenerator)
    {
    }

    std::string FunctionEmitter::emit(
        const Function &function,
        const std::vector<Instruction> &instructions,
        bool useHeaders)
    {
        CodeGenerator &cg = m_codeGenerator;
        const EmitterFastPathFlags &fp = getEmitterFastPathFlags();
        std::stringstream ss;
        cg.m_currentFunctionName = function.name;

        if (useHeaders)
        {
            ss << "#include <stdexcept>\n";
            ss << "#include \"ps2_runtime_macros.h\"\n";
            ss << "#include \"ps2_runtime.h\"\n";
            ss << "#include <ps2_recompiled_functions.h>\n";
            ss << "#include <ps2_recompiled_stubs.h>\n\n";
            ss << "#include \"ps2_syscalls.h\"\n";
            ss << "#include \"ps2_stubs.h\"\n\n";
            ss << "#ifdef PS2_FUNCTION_LOG_TRACKER\n";
            ss << "#include \"ps2_log.h\"\n";
            ss << "#endif\n\n";
        }

        CodeGenerator::AnalysisResult analysisResult = cg.collectInternalBranchTargets(function, instructions);
        std::vector<uint32_t> resumeTargets(analysisResult.resumeEntryPoints.begin(),
                                            analysisResult.resumeEntryPoints.end());
        auto resumeIt = cg.m_resumeEntryTargetsByOwner.find(function.start);
        if (resumeIt != cg.m_resumeEntryTargetsByOwner.end())
        {
            resumeTargets.insert(resumeTargets.end(), resumeIt->second.begin(), resumeIt->second.end());
        }
        std::sort(resumeTargets.begin(), resumeTargets.end());
        resumeTargets.erase(std::unique(resumeTargets.begin(), resumeTargets.end()), resumeTargets.end());
        for (uint32_t target : resumeTargets)
        {
            analysisResult.entryPoints.insert(target);
        }

        const std::unordered_set<uint32_t> &internalTargets = analysisResult.entryPoints;
        ConstantRegisterState constantRegisters;
        GifDmaKickPlan gifDmaKickPlan{};
        ss << "// Function: " << function.name << "\n";
        ss << "// Address: 0x" << std::hex << function.start << " - 0x" << function.end << std::dec << "\n";

        std::string sanitizedName = cg.getFunctionName(function.start);
        if (sanitizedName.empty())
        {
            std::stringstream nameBuilder;
            nameBuilder << "Errorfunc_" << std::hex << function.start;
            sanitizedName = nameBuilder.str();
        }

        ss << "void " << sanitizedName << "(uint8_t* rdram, R5900Context* ctx, PS2Runtime *runtime) {\n";
        ss << "#ifdef PS2_FUNCTION_LOG_TRACKER\n";
        ss << "    PS_LOG_ENTRY(\"" << sanitizedName << "\");\n";
        ss << "#endif\n";
        ss << "\n";

        // 仅在启用安全点或闭合循环时发射局部周期账本；全关时与 HEAD 零差异
        if (fp.emitSafepoints || fp.closedLoop)
        {
            ss << "    uint32_t ps2x_local_cycles = 0u;\n";
            ss << "    constexpr uint32_t ps2x_slice_limit = " << fp.sliceCycles << "u;\n\n";
        }

        if (!resumeTargets.empty())
        {
            ss << "    switch (ctx->pc) {\n";
            for (uint32_t target : resumeTargets)
            {
                ss << "        case 0x" << std::hex << target << "u: goto label_" << target << ";\n"
                   << std::dec;
            }
            ss << "        default: break;\n";
            ss << "    }\n\n";
        }
        ss << "    ctx->pc = 0x" << std::hex << function.start << "u;\n"
           << std::dec;
        ss << "\n";

        bool lastInstructionWasControlFlow = false;
        uint32_t blockInstructionCount = 0u;

        for (size_t i = 0; i < instructions.size(); ++i)
        {
            const Instruction &inst = instructions[i];
            lastInstructionWasControlFlow = inst.hasDelaySlot;

            if (internalTargets.contains(inst.address))
            {
                constantRegisters.clear();
                ss << "label_" << std::hex << inst.address << std::dec << ":\n";
                // 在潜在循环头（内部跳转目标）插入轻量级安全点检查
                if (fp.emitSafepoints || fp.closedLoop)
                {
                    const uint32_t credit = blockInstructionCount > 0u ? blockInstructionCount : 1u;
                    ss << "    ps2x_local_cycles += " << credit << "u;\n";
                    ss << "    if (ps2x_local_cycles >= ps2x_slice_limit || "
                          "runtime->hasPendingRecompSafepoint()) {\n";
                    ss << "        ctx->pc = 0x" << std::hex << inst.address << "u;\n" << std::dec;
                    ss << "        if (runtime->handleRecompSafepoint(rdram, ctx, ps2x_local_cycles)) {\n";
                    ss << "            return;\n";
                    ss << "        }\n";
                    ss << "        ps2x_local_cycles = 0u;\n";
                    ss << "    }\n";
                    blockInstructionCount = 0u;
                }
            }

            if (cg.m_emitInstructionComments)
            {
                ss << "    // 0x" << std::hex << inst.address << ": 0x" << inst.raw << std::dec;
                std::string disassembly = R5900Decoder::disassembleInstruction(inst);
                if (!disassembly.empty())
                {
                    ss << "  " << disassembly;
                }
                ss << "\n";
            }

            try
            {
                if (inst.hasDelaySlot)
                {
                    const bool hasDecodedDelaySlot =
                        i + 1 < instructions.size() &&
                        instructions[i + 1].address == inst.address + 4u;

                    Instruction syntheticDelaySlot{};
                    const Instruction *delaySlot = nullptr;
                    if (hasDecodedDelaySlot)
                    {
                        delaySlot = &instructions[i + 1];
                    }
                    else
                    {
                        syntheticDelaySlot = makeSyntheticDelaySlot(inst.address + 4u);
                        delaySlot = &syntheticDelaySlot;
                    }

                    if (hasDecodedDelaySlot && internalTargets.contains(delaySlot->address))
                    {
                        ss << "label_" << std::hex << delaySlot->address << std::dec << ":\n";
                    }

                    // 省略直线 PC 回写模式下，分支前必须物化精确 PC，保障延迟槽与跨函数调用语义
                    if (fp.omitLinearPcWrite)
                    {
                        ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n" << std::dec;
                    }

                    if (gifDmaKickPlan.valid &&
                        gifDmaKickPlan.completesInDelaySlot &&
                        gifDmaKickPlan.branchIndex == i &&
                        hasDecodedDelaySlot)
                    {
                        ss << cg.handleBranchDelaySlots(
                            inst,
                            *delaySlot,
                            function,
                            analysisResult,
                            gifDmaDelaySlotOverride(*delaySlot, gifDmaKickPlan, cg.m_emitInstructionComments));
                        gifDmaKickPlan = {};
                    }
                    else
                    {
                        ss << cg.handleBranchDelaySlots(inst, *delaySlot, function, analysisResult);
                    }

                    if (hasDecodedDelaySlot)
                    {
                        ++i;
                        blockInstructionCount += 2u;
                    }
                    else
                    {
                        blockInstructionCount += 1u;
                    }
                    constantRegisters.clear();
                }
                else
                {
                    if (!gifDmaKickPlan.valid)
                    {
                        gifDmaKickPlan = tryBuildGifDmaKickPlan(instructions, i, constantRegisters, internalTargets);
                    }

                    if (gifDmaKickPlan.suppresses(i))
                    {
                        const size_t slot = gifDmaKickPlan.slotFor(i);
                        emitGifDmaCapture(ss, gifDmaKickPlan, slot, "    ");

                        if (gifDmaKickPlan.completesAt(i))
                        {
                            ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                               << std::dec;
                            ss << "    " << gifDmaKickCall(gifDmaKickPlan) << "\n";
                            gifDmaKickPlan = {};
                        }

                        updateConstantRegisters(inst, constantRegisters);
                        ++blockInstructionCount;
                        continue;
                    }

                    // 开启 PS2X_RECOMP_FAST_DISPATCH=1 时，直线指令省略逐条 ctx->pc 回写；
                    // 仅对 MMIO/异常/COP0/CACHE/COP2 同步点提前物化精确 PC
                    if (!fp.omitLinearPcWrite || requiresExactPc(inst))
                    {
                        ss << "    ctx->pc = 0x" << std::hex << inst.address << "u;\n"
                           << std::dec;
                    }

                    const MemoryAccessHint memoryHint = resolveMemoryAccessHint(inst, constantRegisters);
                    ss << "    " << cg.translateInstruction(inst, memoryHint);
                    if (inst.isMmio)
                    {
                        ss << " // MMIO: 0x" << std::hex << inst.mmioAddress << std::dec;
                    }
                    ss << "\n";

                    // 特权写/CACHE/SYNC 后立即轮询安全点，防止中断使能或 SMC 失效延迟生效
                    if ((fp.emitSafepoints || fp.closedLoop) && requiresPostSafepoint(inst))
                    {
                        ss << "    if (runtime->hasPendingRecompSafepoint()) {\n";
                        ss << "        ctx->pc = 0x" << std::hex << (inst.address + 4u) << "u;\n" << std::dec;
                        ss << "        if (runtime->handleRecompSafepoint(rdram, ctx, ps2x_local_cycles)) {\n";
                        ss << "            return;\n";
                        ss << "        }\n";
                        ss << "        ps2x_local_cycles = 0u;\n";
                        ss << "    }\n";
                    }

                    updateConstantRegisters(inst, constantRegisters);
                    ++blockInstructionCount;
                }
            }
            catch (const std::exception &e)
            {
                if (cg.m_reporter)
                {
                    std::ostringstream msg;
                    msg << "translation failed: " << e.what() << " raw=0x" << std::hex << inst.raw;
                    cg.m_reporter->errorAt("codegen", function.name, inst.address, msg.str());
                }

                throw;
            }
        }

        if (!instructions.empty() && !lastInstructionWasControlFlow)
        {
            ss << "    ctx->pc = 0x" << std::hex << function.end << "u;\n"
               << std::dec;
        }

        ss << "}\n";
        return ss.str();
    }
} // namespace ps2recomp
```

**补丁 S2-B**：`ps2xRuntime/src/lib/ps2_runtime.cpp`（替换 S1 的 `handleRecompSafepoint` 骨架）
```cpp
// === 替换位置：ps2xRuntime/src/lib/ps2_runtime.cpp (替换 S1 的 PS2Runtime::handleRecompSafepoint) ===
bool PS2Runtime::handleRecompSafepoint(uint8_t *rdram, R5900Context *ctx, uint32_t accumulatedCycles)
{
    (void)rdram;
    (void)ctx;

    // 0) 全局熔断器处于触发态：无论配置开关状态，立刻抬升强制回退位并退出当前重编译函数
    if (ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
    {
        m_eeSafepoint.raiseFlag(ps2x::ee::kSafepointForceFallback);
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        return true;
    }

    const auto &cfg = ps2x::ee::GetEeRecompConfigOnce();
    if (!cfg.safepoints && !cfg.closedLoop)
    {
        return false; // 开关关闭时永不介入旧路径
    }

    m_eeSafepoint.safepointHits.fetch_add(1ull, std::memory_order_relaxed);
    const uint32_t flags = m_eeSafepoint.pendingFlags.load(std::memory_order_acquire);

    // 1) 中断/异常/COP 不可用/COP0 写/SMC 脏/缺函数/强制回退均必须立即交还调度器
    constexpr uint32_t kExitMask =
        ps2x::ee::kSafepointIrqPending |
        ps2x::ee::kSafepointException |
        ps2x::ee::kSafepointCopUnusable |
        ps2x::ee::kSafepointCop0StateWrite |
        ps2x::ee::kSafepointSmcDirty |
        ps2x::ee::kSafepointMissingFunc |
        ps2x::ee::kSafepointForceFallback;

    if ((flags & kExitMask) != 0u)
    {
        m_eeSafepoint.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
        // 消费瞬态标志（kSafepointForceFallback 保留直至冷却期过或显式重置）
        constexpr uint32_t kTransientClearMask =
            ps2x::ee::kSafepointCop0StateWrite |
            ps2x::ee::kSafepointMissingFunc;
        if ((flags & kTransientClearMask) != 0u)
        {
            m_eeSafepoint.pendingFlags.fetch_and(~kTransientClearMask, std::memory_order_release);
        }
        return true;
    }

    // 2) 周期切片预算耗尽，交还 EeScheduler 执行标准 checkpointDue
    if (accumulatedCycles >= cfg.effectiveSliceCycles())
    {
        return true;
    }

    return false;
}
```

**补丁 S2-C**：`ps2xRuntime/src/lib/Kernel/EeScheduler.cpp`（插入在原 295–306 查表分派之前；不修改原分派逻辑）
```cpp
// === 插入位置：ps2xRuntime/src/lib/Kernel/EeScheduler.cpp (原 lines 295-306 查表分派正上方) ===
// 需在文件顶部包含：
// #include "runtime/ee_recomp_config.h"
// #include "runtime/recomp_selfcheck.h"
{
    const auto &eeCfg = ps2x::ee::GetEeRecompConfigOnce();
    if (eeCfg.closedLoop &&
        !ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped() &&
        !m_runtime.hasPendingRecompSafepoint())
    {
        // 连续执行最多 8 次相邻/尾调用重编译函数；任一边界条件触发即无缝落回原 295-306 分派
        const uint32_t burstBudget = eeCfg.effectiveSliceCycles();
        uint32_t burstSteps = 0u;
        while (burstSteps < 8u && !checkpointDue(kGuestDispatchCycles))
        {
            auto fastFn = m_runtime.lookupFunction(context.pc);
            if (!fastFn)
            {
                // 仅记非粘性缺函数计数，不置永久标志，交由下方原有 missing-function/解释器处理
                m_runtime.eeSafepointControl().missingFuncFallbacks.fetch_add(1ull, std::memory_order_relaxed);
                m_runtime.eeSafepointControl().fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
                break;
            }
            const uint32_t prevPc = context.pc;
            fastFn(m_rdram, &context, &m_runtime);
            ++burstSteps;

            // 若 PC 未前进（疑似自旋/停机）、触发安全点、熔断或切片预算到期，立刻退出 burst
            if (context.pc == prevPc ||
                ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped() ||
                m_runtime.hasPendingRecompSafepoint() ||
                burstSteps * kGuestDispatchCycles >= burstBudget)
            {
                break;
            }
        }
    }
    // 原 295-306 精确查表与 missing-function 分派逻辑保持零改动，无缝承接上述所有退出路径
}
```

**S2 必过自检断言与回退**：
- 断言：关闭 4 开关重新发射同一 ELF，diff 必须为 0；开启 `SAFEPOINTS=1` 在死循环测试函数上必须于 `sliceCycles` 周期内返回且 `safepointHits >= 1`；注入 `kSafepointIrqPending`/`kSafepointSmcDirty` 后下一循环头必退回调度器；`CLOSED_LOOP=1` 遇缺函数后 `missingFuncFallbacks` 递增且后续已编译函数仍可恢复 burst；A/B 双跑 EE 快照 `CompareEeSnapshots` 为 `ExactMatch`。
- 失败回退：任意运行期异常或 A/B 差异触发 `GlobalSelfCheckKillSwitch().trip(EeSnapshotMismatch)` → `kSafepointForceFallback` 置位 → burst 与安全点立即交回原查表分派；env 置 0 后彻底零介入。

---

### Stage S3：VU1 块级 native（O1 → O2/O4 + 精确 UndoLog 闭环）

#### S3 完整文件交付

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.h ===
```h
#pragma once

#include "ps2_vu1_safety_guards.h"
#include "runtime/ps2_vu1.h"

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace ps2x::vu1
{

enum class Vu1NativeTier : uint8_t
{
    Off = 0u,
    O1  = 1u, // 消除逐拍空管线检查与冗余外部分发，允许块内 advanceTo
    O2  = 2u, // 无分支、无动态停顿直线对组批量发射
    O4  = 4u, // 静态依赖与倒数第二对分支+延迟槽基本块原生执行
};

struct Vu1NativeConfig
{
    bool enabled = false;                   // PS2X_VU1_NATIVE=1（默认 0）
    Vu1NativeTier tier = Vu1NativeTier::O1; // PS2X_VU1_NATIVE_TIER=O1|O2|O4（默认 O1）
    Vu1SafetyDebugConfig safety{};          // PS2X_VU1_FORCE_FALLBACK_REPLAY / PS2X_VU1_UNDO_CHECK
};

inline const Vu1NativeConfig &GetVu1NativeConfigOnce() noexcept
{
    static const Vu1NativeConfig kCfg = []() noexcept {
        Vu1NativeConfig cfg{};
        const char *en = std::getenv("PS2X_VU1_NATIVE");
        cfg.enabled = en != nullptr &&
                      (std::strcmp(en, "1") == 0 || std::strcmp(en, "true") == 0 ||
                       std::strcmp(en, "TRUE") == 0 || std::strcmp(en, "on") == 0);

        const char *tierRaw = std::getenv("PS2X_VU1_NATIVE_TIER");
        if (tierRaw != nullptr)
        {
            if (std::strcmp(tierRaw, "O4") == 0 || std::strcmp(tierRaw, "o4") == 0 || std::strcmp(tierRaw, "4") == 0)
                cfg.tier = Vu1NativeTier::O4;
            else if (std::strcmp(tierRaw, "O2") == 0 || std::strcmp(tierRaw, "o2") == 0 || std::strcmp(tierRaw, "2") == 0)
                cfg.tier = Vu1NativeTier::O2;
            else
                cfg.tier = Vu1NativeTier::O1;
        }
        cfg.safety = LoadVu1SafetyDebugConfigFromEnvOnce();
        return cfg;
    }();
    return kCfg;
}

// 下校写 16KB VU1 数据内存的精确类型（用于 UndoLog 正确计算写前目标 qword）
enum class Vu1LowerStoreKind : uint8_t
{
    None = 0u,
    SqOrIsw = 1u, // SQ(0x41) / ISW(0x45)：地址 = (vi[it] + imm11) & 0x3FF
    Sqi = 2u,     // SQI(0x40, lo6=0x35)：地址 = vi[it] & 0x3FF（后递增）
    Sqd = 3u,     // SQD(0x40, lo6=0x37)：地址 = (vi[it] - 1) & 0x3FF（预递减）
};

// 单个基本块内单条指令对的静态预编译描述
struct Vu1CompiledPairDesc
{
    uint32_t pc = 0u;
    uint32_t lower = 0u;
    uint32_t upper = 0u;
    uint8_t upperDstVf = 0u;
    uint8_t upperDestMask4 = 0u;
    uint8_t lowerDstVf = 0u;
    uint8_t effectiveLowerVfMask4 = 0u; // 同 VF 碰撞：上校优先，下校仅保留不重叠 lane
    uint8_t staticStallCycles = 0u;     // O4 静态依赖停顿拍数
    Vu1LowerStoreKind storeKind = Vu1LowerStoreKind::None;
    bool iBit = false;
    bool eBit = false;
    bool dBit = false;
    bool tBit = false;
    bool isBranch = false;
};

// 静态预编译块结构（固定上限 64 对，零堆分配，控 12GB DDR3 UMA 内存占用）
struct Vu1CompiledBlock
{
    static constexpr uint32_t kMaxPairsPerBlock = 64u;

    uint32_t startPc = 0u;
    uint32_t pairCount = 0u;
    uint32_t totalCycles = 0u;
    uint64_t codeGeneration = 0ull;
    uint64_t reqCleanLaneMask = 0ull;   // O4 推测依赖的 clean lane 掩码
    uint64_t knownCleanLaneMask = 0ull; // 块入口验证通过的 clean lane 掩码
    Vu1NativeTier compiledTier = Vu1NativeTier::Off;
    Vu1TranslateRejectReason rejectReason = Vu1TranslateRejectReason::Supported;
    bool valid = false;
    bool endsWithBranch = false;
    std::array<Vu1CompiledPairDesc, kMaxPairsPerBlock> pairs{};
};

// 快路径执行统计（供自检 harness 与守卫拒绝率断言读取）
struct Vu1NativeRunStats
{
    uint64_t entryAttempts = 0ull;
    uint64_t entryDeclinedByGuard = 0ull;
    uint64_t entryDeclinedByConcurrency = 0ull;
    uint64_t entryDeclinedByKillSwitch = 0ull;
    uint64_t blocksCompiled = 0ull;
    uint64_t blocksRejected = 0ull;
    uint64_t blocksCommitted = 0ull;
    uint64_t rollbacksTriggered = 0ull;
    uint64_t forceReplayRollbacks = 0ull;
    uint64_t pairsExecutedNative = 0ull;
};

// 轻量块缓存（直映 256 槽，按 startPc >> 3 索引，总内存约 ~512KB）
class Vu1CompiledBlockCache
{
public:
    static constexpr size_t kSlotCount = 256u;

    Vu1CompiledBlock *lookup(uint32_t startPc, uint64_t codeGen, Vu1NativeTier maxTier) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        if (slot.valid &&
            slot.startPc == startPc &&
            slot.codeGeneration == codeGen &&
            static_cast<uint8_t>(slot.compiledTier) <= static_cast<uint8_t>(maxTier))
        {
            return &slot;
        }
        return nullptr;
    }

    Vu1CompiledBlock &allocateSlot(uint32_t startPc) noexcept
    {
        Vu1CompiledBlock &slot = m_slots[(startPc >> 3u) & (kSlotCount - 1u)];
        slot = Vu1CompiledBlock{};
        slot.startPc = startPc;
        return slot;
    }

    void invalidateAll() noexcept
    {
        for (auto &slot : m_slots)
            slot.valid = false;
    }

private:
    std::array<Vu1CompiledBlock, kSlotCount> m_slots{};
};

// 外部实现接口声明（定义在 ps2_vu1_native_blocks.cpp）
Vu1LowerStoreKind ClassifyLowerDataStore(uint32_t lower, bool iBit) noexcept;
uint32_t ComputeLowerDataStoreQwordIndex(uint32_t lower,
                                         Vu1LowerStoreKind kind,
                                         const VU1State &state) noexcept;
Vu1TranslateRejectReason ValidateBlockPairsForTier(
    Vu1CompiledBlock &block,
    const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
    Vu1NativeTier targetTier) noexcept;
Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   Vu1LowerStoreKind &outStoreKind) noexcept;

} // namespace ps2x::vu1
```

=== FILE: ps2xRuntime/src/lib/vu/ps2_vu1_native_blocks.cpp ===
```cpp
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝，避免标志竞态）
bool isLowerFcset(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    return ((lower >> 25u) & 0x7Fu) == 0x1Cu; // FCSET opcode
}

// 检测下校指令是否为分支/跳转类
bool isLowerBranch(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29), IBLTZ..IBGEZ(0x2C..0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

// 11-bit 有符号立即数符号扩展（VU1 SQ/ISW 偏移）
int32_t signExtendImm11(uint32_t lower) noexcept
{
    const uint32_t raw = lower & 0x7FFu;
    return (raw & 0x400u) != 0u ? static_cast<int32_t>(raw | 0xFFFFF800u)
                                : static_cast<int32_t>(raw);
}

} // namespace

Vu1LowerStoreKind ClassifyLowerDataStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return Vu1LowerStoreKind::None; // I-bit 置位时下校为 32-bit 立即数 I
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    if (op == 0x41u || op == 0x45u) // SQ / ISW
        return Vu1LowerStoreKind::SqOrIsw;
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u) // SQI
            return Vu1LowerStoreKind::Sqi;
        if (lo6 == 0x37u) // SQD
            return Vu1LowerStoreKind::Sqd;
    }
    return Vu1LowerStoreKind::None;
}

// 按 PS2 VU1 下校存储指令真实编码计算目标 16KB qword 索引（修复 round7 误用 VIS+IMM11 问题）
uint32_t ComputeLowerDataStoreQwordIndex(uint32_t lower,
                                         Vu1LowerStoreKind kind,
                                         const VU1State &state) noexcept
{
    // SQ / ISW / SQI / SQD 的地址寄存器均位于 IT 字段（bits[20:16]，取低 4 位对应 vi[0..15]）
    const uint8_t itReg = static_cast<uint8_t>((lower >> 16u) & 0x0Fu);
    const int32_t baseVi = static_cast<int32_t>(state.vi[itReg]);

    switch (kind)
    {
    case Vu1LowerStoreKind::SqOrIsw:
        return static_cast<uint32_t>(baseVi + signExtendImm11(lower)) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::Sqi:
        // SQI 先写 vi[it]，随后 vi[it] += 1
        return static_cast<uint32_t>(baseVi) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::Sqd:
        // SQD 先递减 vi[it] -= 1，再写递减后的地址
        return static_cast<uint32_t>(baseVi - 1) & (kVu1DataMemQwords - 1u);
    case Vu1LowerStoreKind::None:
    default:
        return 0u;
    }
}

Vu1TranslateRejectReason ValidateBlockPairsForTier(
    Vu1CompiledBlock &block,
    const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
    Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        // O2 仅允许纯直线段；O4 允许倒数第二对分支 + 合法延迟槽
        if (targetTier == Vu1NativeTier::O2 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   Vu1LowerStoreKind &outStoreKind) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    outStoreKind = ClassifyLowerDataStore(lower, iBit);
    (void)upper;
    return pf;
}

} // namespace ps2x::vu1
```

=== FILE: ps2xRuntime/include/runtime/ps2_vu1_selfcheck.h ===
```h
#pragma once

#include "runtime/ps2_vu1.h"
#include "runtime/recomp_selfcheck.h"

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>

namespace ps2x::selfcheck
{

// VU1 完整位级快照（含全部寄存器、标志、周期、分支/停机状态与 16KB 数据区）
struct Vu1StateSnapshot
{
    VU1State state{};
    std::array<uint8_t, 16u * 1024u> vuData{};
    bool hasVuData = false;
};

// 逐比特比对 VU1 快照（整型/标志/PC/周期/16KB 内存严格 0 容差；浮点默认 0 ULP）
inline DiffReport CompareVu1Snapshots(const Vu1StateSnapshot &base,
                                      const Vu1StateSnapshot &fast,
                                      uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    const VU1State &b = base.state;
    const VU1State &f = fast.state;

    // 1) 精确控制、标志与周期状态（0 容差）
    if (b.pc != f.pc) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.pc", b.pc, f.pc);
    if (b.mac != f.mac) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.mac", b.mac, f.mac);
    if (b.clip != f.clip) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.clip", b.clip, f.clip);
    if (b.status != f.status) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.status", b.status, f.status);
    if (b.r != f.r) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.r", b.r, f.r);
    if (b.cycles != f.cycles) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.cycles", b.cycles, f.cycles);
    if (b.ebit != f.ebit) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.ebit", b.ebit, f.ebit);
    if (b.haltAfterDelaySlot != f.haltAfterDelaySlot)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.haltAfterDelaySlot",
                       b.haltAfterDelaySlot, f.haltAfterDelaySlot);
    if (b.branchPending != f.branchPending || b.branchTarget != f.branchTarget || b.branchDelay != f.branchDelay)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.branch", b.branchTarget, f.branchTarget);

    for (size_t i = 0; i < 16; ++i)
    {
        if (b.vi[i] != f.vi[i])
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.vi",
                           static_cast<uint32_t>(b.vi[i]), static_cast<uint32_t>(f.vi[i]));
    }

    // 2) VF[32][4]、ACC[4] 与标量 Q/P/I 位级比对
    auto checkFloat = [&](const char *name, float bf, float ff) {
        const uint32_t bb = std::bit_cast<uint32_t>(bf);
        const uint32_t fb = std::bit_cast<uint32_t>(ff);
        const uint32_t ulp = FloatUlpDistance(bb, fb);
        if (ulp > 0u)
        {
            const DiffSeverity sev = (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox
                                                          : DiffSeverity::MustRollbackBug;
            RecordMismatch(rep, sev, name, bb, fb);
        }
    };

    for (size_t r = 0; r < 32; ++r)
        for (size_t lane = 0; lane < 4; ++lane)
            checkFloat("vu1.vf", b.vf[r][lane], f.vf[r][lane]);

    for (size_t lane = 0; lane < 4; ++lane)
        checkFloat("vu1.acc", b.acc[lane], f.acc[lane]);

    checkFloat("vu1.q", b.q, f.q);
    checkFloat("vu1.p", b.p, f.p);
    checkFloat("vu1.i", b.i, f.i);

    // 3) 16KB 数据内存逐字节比对（0 容差）
    if (base.hasVuData && fast.hasVuData &&
        std::memcmp(base.vuData.data(), fast.vuData.data(), base.vuData.size()) != 0)
    {
        for (size_t i = 0; i < base.vuData.size(); ++i)
        {
            if (base.vuData[i] != fast.vuData[i])
            {
                RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.data16kb",
                               base.vuData[i], fast.vuData[i]);
                break;
            }
        }
    }
    return rep;
}

} // namespace ps2x::selfcheck
```

#### S3 函数级补丁

**补丁 S3-A**：`ps2xRuntime/include/runtime/ps2_vu1.h`（`VU1Interpreter` 的 `public:` 统计读取与 `private:` 尾部增补）
```cpp
// === 插入位置 1：ps2xRuntime/include/runtime/ps2_vu1.h 顶部 include ===
#include "vu/ps2_vu1_native_blocks.h" // 若构建路径从 src/lib/vu 引用，则改为对应相对/包含路径

// === 插入位置 2：class VU1Interpreter public: 区域 ===
    inline const ps2x::vu1::Vu1NativeRunStats &nativeRunStats() const noexcept
    {
        return m_nativeStats;
    }

    inline void invalidateNativeBlockCache() noexcept
    {
        m_nativeBlockCache.invalidateAll();
    }

// === 插入位置 3：class VU1Interpreter private: 区域尾部 ===
    bool tryExecuteNativeBlock(uint8_t *vuCode,
                               uint32_t codeSize,
                               uint8_t *vuData,
                               uint32_t dataSize,
                               GS &gs,
                               PS2Memory *memory,
                               uint64_t budgetEnd,
                               ps2x::vu1::Vu1QwordUndoLog &undoLog);

    bool compileNativeBlockAtPc(uint8_t *vuCode,
                                uint32_t codeSize,
                                PS2Memory *memory,
                                uint32_t startPc,
                                ps2x::vu1::Vu1NativeTier targetTier,
                                ps2x::vu1::Vu1CompiledBlock &outBlock);

    ps2x::vu1::Vu1CompiledBlockCache m_nativeBlockCache{};
    ps2x::vu1::Vu1QwordUndoLog m_undoLog{};
    ps2x::vu1::Vu1Mem16KBConcurrencyGuard m_memConcurrencyGuard{};
    ps2x::vu1::Vu1NativeRunStats m_nativeStats{};
```

**补丁 S3-B**：`ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp`（3 处落点：顶部 include、`reset()` 失效、lines 1682–1727 native 入口替换、文件末尾成员函数实现）
```cpp
// === 插入位置 1：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp 顶部 include ===
#include "runtime/recomp_selfcheck.h"
#include "ps2_vu1_native_blocks.h"

// === 插入位置 2：VU1Interpreter::reset() 末尾 ===
    m_nativeBlockCache.invalidateAll();

// === 替换位置 3：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp (替换 lines 1682-1727 native 入口占位) ===
    const auto &nativeCfg = ps2x::vu1::GetVu1NativeConfigOnce();
    if (nativeCfg.enabled && m_unit == Unit::VU1 && vuData != nullptr && dataSize >= ps2x::vu1::kVu1DataMemBytes)
    {
        ++m_nativeStats.entryAttempts;

        // 0) 全局熔断器已触发时直接绕过 native，零开销回落精确解释器
        if (ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
        {
            ++m_nativeStats.entryDeclinedByKillSwitch;
        }
        else
        {
            // 1) 入口守卫：任一活跃管线/XGKICK/分支/E-bit/停机标志必须拒绝并留在精确解释器
            ps2x::vu1::Vu1EntryGuardState guardState{};
            guardState.xgkickActive = m_xgkick.active;
            guardState.branchPending = m_state.branchPending;
            guardState.ebit = m_state.ebit;
            guardState.stopRequested = m_stopRequested;
            guardState.haltAfterDelaySlot = m_state.haltAfterDelaySlot;

            if (ps2x::vu1::ShouldDeclineNativeEntry(guardState) || pipelinesPending())
            {
                ++m_nativeStats.entryDeclinedByGuard;
            }
            else if (!m_memConcurrencyGuard.TryEnter(nativeCfg.safety.checkSingleWriter))
            {
                ++m_nativeStats.entryDeclinedByConcurrency;
            }
            else
            {
                // 2) 块级循环：每次迭代均在“管线为空”的干净边界启动，失败时 100% 无损回滚
                while (m_cycle < budgetEnd && !m_stopRequested &&
                       !ps2x::selfcheck::GlobalSelfCheckKillSwitch().isTripped())
                {
                    const VU1State stateSnapshot = m_state;
                    const uint64_t cycleSnapshot = m_cycle;
                    const uint32_t workingClipSnapshot = m_workingClip;
                    const bool pendingHaltDSnapshot = m_pendingHaltD;
                    const bool pendingHaltTSnapshot = m_pendingHaltT;

                    m_undoLog.BeginRun(ps2x::vu1::Vu1CompiledBlock::kMaxPairsPerBlock);
                    const bool ok = tryExecuteNativeBlock(
                        vuCode, codeSize, vuData, dataSize, gs, memory, budgetEnd, m_undoLog);

                    if (!ok || nativeCfg.safety.forceFallbackReplay)
                    {
                        // 3) 逆序回滚 16KB 数据区 + 恢复完整寄存器/标志/停机状态 + 清空本块残留管线
                        (void)m_undoLog.RollbackAndReturnFalse(vuData);
                        m_state = stateSnapshot;
                        m_cycle = cycleSnapshot;
                        m_workingClip = workingClipSnapshot;
                        m_pendingHaltD = pendingHaltDSnapshot;
                        m_pendingHaltT = pendingHaltTSnapshot;
                        clearPendingPipelines(); // 入口保证块前管线为空，回滚清空即精确复原
                        ++m_nativeStats.rollbacksTriggered;
                        if (ok && nativeCfg.safety.forceFallbackReplay)
                            ++m_nativeStats.forceReplayRollbacks;
                        break; // 无缝落入下方原 1701 行精确解释器循环
                    }

                    // 4) 块提交：清空 UndoLog 并提交已就绪管线
                    m_undoLog.Commit();
                    ++m_nativeStats.blocksCommitted;
                    commitReadyPipelines();

                    // 若块末进入 XGKICK/分支/E-D-T 停机或仍存在未结清管线，交还精确解释器推进
                    if (m_xgkick.active || m_state.branchPending || m_state.ebit ||
                        m_state.haltAfterDelaySlot || m_pendingHaltD || m_pendingHaltT ||
                        pipelinesPending())
                    {
                        break;
                    }
                }
                m_memConcurrencyGuard.Leave(nativeCfg.safety.checkSingleWriter);
            }
        }
    }

    // 原 1701 行精确解释器循环保持零改动：
    // while (m_cycle < budgetEnd && !m_stopRequested) { ... }

// === 插入位置 4：ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp 文件末尾 ===
bool VU1Interpreter::compileNativeBlockAtPc(uint8_t *vuCode,
                                            uint32_t codeSize,
                                            PS2Memory *memory,
                                            uint32_t startPc,
                                            ps2x::vu1::Vu1NativeTier targetTier,
                                            ps2x::vu1::Vu1CompiledBlock &outBlock)
{
    using namespace ps2x::vu1;

    outBlock = Vu1CompiledBlock{};
    outBlock.startPc = startPc;
    outBlock.codeGeneration = m_cachedCodeGeneration;
    outBlock.compiledTier = targetTier;

    std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> pairFlags{};
    const uint32_t addrMask = microAddressMask();
    uint32_t pc = startPc & addrMask;
    uint32_t accumulatedCycles = 0u;
    bool pendingBranchDelaySlot = false;

    for (uint32_t idx = 0u; idx < Vu1CompiledBlock::kMaxPairsPerBlock; ++idx)
    {
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, pc);

        // 遇 reserved、XGKICK、FDIV/EFU 长管线或 vi 延迟分支读，截断或拒绝
        if (decoded.upperUsage.reserved || decoded.lowerUsage.reserved ||
            decoded.lowerUsage.pipeline == PipelineXgkick ||
            decoded.lowerUsage.waitQ || decoded.lowerUsage.waitP ||
            decoded.lowerUsage.pipeline == PipelineFdiv ||
            decoded.lowerUsage.pipeline == PipelineEfu ||
            decoded.lowerUsage.delaysNextBranchRead)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
                return false;
            }
            break;
        }

        const bool hasRwHazard =
            (decoded.suppressedLowerVf != 0u &&
             (vfReadLanes(decoded.lowerUsage, decoded.suppressedLowerVf) != 0u ||
              vfReadLanes(decoded.upperUsage, decoded.suppressedLowerVf) != 0u));

        Vu1LowerStoreKind storeKind = Vu1LowerStoreKind::None;
        Vu1PairFlags pf = BuildPairFlagsFromRaw(
            decoded.upper,
            decoded.lower,
            decoded.iBit,
            decoded.eBit,
            decoded.dBit,
            decoded.tBit,
            decoded.upperUsage.writesClip,
            hasRwHazard,
            storeKind);

        if (pf.isBranch && targetTier != Vu1NativeTier::O4)
        {
            if (idx == 0u)
            {
                outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
                return false;
            }
            break;
        }

        Vu1CompiledPairDesc &desc = outBlock.pairs[idx];
        desc.pc = pc;
        desc.lower = decoded.lower;
        desc.upper = decoded.upper;
        desc.upperDstVf = decoded.upperUsage.vfWrite.reg;
        desc.upperDestMask4 = decoded.upperUsage.vfWrite.lanes;
        desc.lowerDstVf = decoded.lowerUsage.vfWrite.reg;
        desc.effectiveLowerVfMask4 = ComputeLowerVfWriteMaskAfterUpper(
            desc.upperDstVf, desc.upperDestMask4, desc.lowerDstVf, decoded.lowerUsage.vfWrite.lanes);
        desc.storeKind = storeKind;
        desc.iBit = decoded.iBit;
        desc.eBit = decoded.eBit;
        desc.dBit = decoded.dBit;
        desc.tBit = decoded.tBit;
        desc.isBranch = pf.isBranch;
        desc.staticStallCycles = 0u;

        pairFlags[idx] = pf;
        outBlock.pairCount = idx + 1u;
        accumulatedCycles += 1u + desc.staticStallCycles;

        pc = (pc + 8u) & addrMask;

        if (pendingBranchDelaySlot)
        {
            outBlock.endsWithBranch = true;
            break;
        }
        if (pf.isBranch)
        {
            pendingBranchDelaySlot = true;
            continue;
        }
        if (decoded.eBit || decoded.dBit || decoded.tBit)
        {
            break;
        }
    }

    // 截断未闭合的尾分支
    if (pendingBranchDelaySlot && !outBlock.endsWithBranch)
    {
        if (outBlock.pairCount <= 1u)
        {
            outBlock.rejectReason = Vu1TranslateRejectReason::BranchNotPenultimatePair;
            return false;
        }
        --outBlock.pairCount;
        --accumulatedCycles;
    }

    outBlock.reqCleanLaneMask = 0ull;
    outBlock.knownCleanLaneMask = ~0ull;
    outBlock.rejectReason = ValidateBlockPairsForTier(outBlock, pairFlags, targetTier);
    if (outBlock.rejectReason != Vu1TranslateRejectReason::Supported)
    {
        ++m_nativeStats.blocksRejected;
        return false;
    }

    outBlock.totalCycles = accumulatedCycles;
    outBlock.valid = true;
    ++m_nativeStats.blocksCompiled;
    return true;
}

bool VU1Interpreter::tryExecuteNativeBlock(uint8_t *vuCode,
                                           uint32_t codeSize,
                                           uint8_t *vuData,
                                           uint32_t dataSize,
                                           GS &gs,
                                           PS2Memory *memory,
                                           uint64_t budgetEnd,
                                           ps2x::vu1::Vu1QwordUndoLog &undoLog)
{
    using namespace ps2x::vu1;

    const auto &cfg = GetVu1NativeConfigOnce();
    const uint32_t addrMask = microAddressMask();
    const uint32_t startPc = m_state.pc & addrMask;

    Vu1CompiledBlock *block = m_nativeBlockCache.lookup(startPc, m_cachedCodeGeneration, cfg.tier);
    if (block == nullptr)
    {
        Vu1CompiledBlock &slot = m_nativeBlockCache.allocateSlot(startPc);
        if (!compileNativeBlockAtPc(vuCode, codeSize, memory, startPc, cfg.tier, slot))
        {
            return false;
        }
        block = &slot;
    }

    if (m_cycle + block->totalCycles > budgetEnd)
    {
        return false;
    }

    for (uint32_t idx = 0u; idx < block->pairCount; ++idx)
    {
        const Vu1CompiledPairDesc &desc = block->pairs[idx];
        const DecodedInstructionPair decoded =
            getDecodedInstructionPairForPc(vuCode, codeSize, memory, desc.pc);

        const uint64_t readyCycle = calculatePairReadyCycle(decoded);
        if (readyCycle > m_cycle)
        {
            if (cfg.tier == Vu1NativeTier::O1)
            {
                if (readyCycle >= budgetEnd)
                    return false;
                advanceTo(readyCycle);
            }
            else
            {
                // O2/O4 遇未预期动态停顿立即返回 false，交外层完整回滚并退回精确解释器
                return false;
            }
        }

        // 精确计算 SQ/ISW/SQI/SQD 的目标 qword，写前入 UndoLog；容量满则立刻中止回滚
        if (desc.storeKind != Vu1LowerStoreKind::None)
        {
            const uint32_t qwordIdx =
                ComputeLowerDataStoreQwordIndex(desc.lower, desc.storeKind, m_state);
            if (!undoLog.RecordBeforeWrite(vuData, qwordIdx))
            {
                return false;
            }
        }

        m_currentUpperInstruction = desc.upper;
        execUpper(desc.upper);
        if (desc.iBit)
        {
            std::memcpy(&m_state.i, &desc.lower, sizeof(float));
        }
        else
        {
            execLower(desc.lower, vuData, dataSize, gs, memory, desc.upper);
        }

        markPairWrites(decoded);
        m_cycle += 1u;
        m_state.cycles = m_cycle;
        commitReadyPipelines();

        if (m_state.branchPending)
        {
            if (m_state.branchDelay == 0u)
            {
                m_state.pc = m_state.branchTarget & addrMask;
                m_state.branchPending = false;
            }
            else
            {
                --m_state.branchDelay;
                m_state.pc = (desc.pc + 8u) & addrMask;
            }
        }
        else
        {
            m_state.pc = (desc.pc + 8u) & addrMask;
        }

        if (desc.eBit)
        {
            m_state.ebit = true;
            m_state.haltAfterDelaySlot = true;
            break;
        }
        if (desc.dBit && m_state.dBitEnabled)
        {
            m_pendingHaltD = true;
            break;
        }
        if (desc.tBit && m_state.tBitEnabled)
        {
            m_pendingHaltT = true;
            break;
        }

        ++m_nativeStats.pairsExecutedNative;
    }

    return true;
}
```

---

### ② 自检断言口径与离线 Headless 脚手架

#### 1. VU1 位级快照与回归断言清单
- **块前/块后/回退点逐字段 0 容差对照**（`CompareVu1Snapshots`）：`vf[32][4]`、`vi[16]`、`acc[4]`、`q`/`p`/`i`、`mac`、`clip`、`status`、`r`、`cycles`、`pc`、`ebit`、`haltAfterDelaySlot`、`branchPending`/`branchTarget`/`branchDelay`、以及 16KB `vuData` 逐字节比对。
- **语义回归必测项**：
  - FMAC sticky 位（`status` 低 6 位 + 高 6 位粘滞位）与红旗（NaN/溢出钳位）在块内跨对写后的精确传播；
  - `CLIP` 24-bit 移位历史与同对 `FCSET` 竞态被守卫拒绝（`blocksRejected >= 1`）；
  - O4 倒数第二对分支 + 延迟槽 + `eBit`/`dBit`/`tBit` 停机位精准在延迟槽后停机；
  - `UndoLog` 回滚闭环：开启 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 对含 `SQ`/`SQI`/`SQD`/`ISW` 的微码块执行强制回滚后，16KB `vuData` 与全部寄存器必须与块前快照逐比特一致，且 `forceReplayRollbacks >= 1`。

#### 2. EE 快照与调度 A/B 对照断言清单
- **状态对照**（`CompareEeSnapshots`）：`gpr[32]`（完整 128-bit）、`fpr[32]`、`fpu_acc`、`fcr31`、`hi`/`lo`、`pc`、`cop0Status`/`cop0Cause`/`cop0Epc`。
- **调度与计数断言**：切片预算耗尽必触发安全点（`safepointHits >= 1`）；中断/异常/SMC 注入点必须于同一逻辑 PC 交还调度器；缺函数触发 `missingFuncFallbacks >= 1` 且不锁死后续已编译函数。
- **A/B 差异分级**：`ExactMatch`（通过）、`AcceptableApprox`（仅显式允许 `maxFloatUlp > 0` 时的浮点尾数）、`MustRollbackBug`（立即回退并熔断）、`WatchdogTimeout`（单样本超步数或超 `maxWallMs` 永久熔断）。

#### 3. 离线 Headless 自检脚手架（不依赖真机、GPU 或特定游戏）

=== FILE: ps2xRuntime/tests/recomp_headless_selfcheck.cpp ===
```cpp
#include "runtime/gs/gs_backend.h"
#include "runtime/ee_native_state.h"
#include "runtime/ee_recomp_config.h"
#include "runtime/ps2_vu1_selfcheck.h"
#include "runtime/recomp_fastpath_proto.h"
#include "runtime/recomp_selfcheck.h"
#include "vu/ps2_vu1_native_blocks.h"

#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{

// 最小离线 GS 桩后端：严格实现 ps2xRuntime/include/runtime/gs/gs_backend.h 的全部 16 个纯虚方法
class NullGsBackend final : public GSBackend
{
public:
    void Initialize(uint8_t *vram, uint32_t vramSize) override
    {
        m_vram = vram;
        m_vramSize = vramSize;
    }

    void Reset() override
    {
        if (m_vram && m_vramSize > 0u)
            std::memset(m_vram, 0, m_vramSize);
    }

    void Submit(const GSPrimitiveBatch &batch) override { (void)batch; }
    void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut) override { (void)tex0; (void)texclut; }
    void BeginTransfer(const GSTransferCommand &command) override { (void)command; }
    void UploadImage(const uint8_t *data, uint32_t sizeBytes) override { (void)data; (void)sizeBytes; }
    void Flush() override {}
    void TextureFlush() override {}
    void Sync(GSSyncReason reason) override { (void)reason; }

    PresentationFrame Present(const GSPresentationRequest &request) override
    {
        (void)request;
        return PresentationFrame{};
    }

    bool ClearFramebuffer(const GSContext &context, uint32_t rgba) override
    {
        (void)context;
        (void)rgba;
        return true;
    }

    uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes) override
    {
        (void)dst;
        (void)maxBytes;
        return 0u;
    }

    uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const override
    {
        (void)psm; (void)base; (void)bw; (void)x; (void)y;
        return 0u;
    }

    void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value) override
    {
        (void)psm; (void)base; (void)bw; (void)x; (void)y; (void)value;
    }

    void SnapshotVram(std::vector<uint8_t> &out) const override
    {
        if (m_vram && m_vramSize > 0u)
            out.assign(m_vram, m_vram + m_vramSize);
        else
            out.clear();
    }

    GSTransferSnapshot GetTransferSnapshot() const override
    {
        return GSTransferSnapshot{};
    }

private:
    uint8_t *m_vram = nullptr;
    uint32_t m_vramSize = 0u;
};

// 测试 1：S1 熔断器与安全点传播断言
bool testKillSwitchPropagation()
{
    using namespace ps2x::ee;
    using namespace ps2x::selfcheck;

    EeSafepointControl ctrl{};
    auto &ks = GlobalSelfCheckKillSwitch();
    ks.resetForTests();
    ks.bindEeSafepoint(&ctrl);

    assert(!ks.isTripped());
    assert(!ctrl.hasUrgentEvent());

    // 触发熔断后必须立刻同步抬升 kSafepointForceFallback
    ks.trip(TripReason::EeSnapshotMismatch, /*forcePermanent=*/true);
    assert(ks.isTripped());
    assert(ks.isPermanentlyLocked());
    assert((ctrl.pendingFlags.load(std::memory_order_acquire) & kSafepointForceFallback) != 0u);

    ks.resetForTests();
    ks.bindEeSafepoint(nullptr);
    return true;
}

// 测试 2：S3 下校存储指令（SQ/ISW/SQI/SQD）UndoLog 地址解码与回滚闭环断言
bool testVu1StoreAddressAndUndoClosure()
{
    using namespace ps2x::vu1;

    VU1State st{};
    st.vi[3] = 0x0010u; // it=3

    // SQ: op=0x41, it=3 (bits 20..16), imm11=+2
    const uint32_t instSq = (0x41u << 25u) | (3u << 16u) | 2u;
    assert(ClassifyLowerDataStore(instSq, false) == Vu1LowerStoreKind::SqOrIsw);
    assert(ComputeLowerDataStoreQwordIndex(instSq, Vu1LowerStoreKind::SqOrIsw, st) == 0x12u);

    // SQI: op=0x40, it=3, lo6=0x35
    const uint32_t instSqi = (0x40u << 25u) | (3u << 16u) | 0x35u;
    assert(ClassifyLowerDataStore(instSqi, false) == Vu1LowerStoreKind::Sqi);
    assert(ComputeLowerDataStoreQwordIndex(instSqi, Vu1LowerStoreKind::Sqi, st) == 0x10u);

    // SQD: op=0x40, it=3, lo6=0x37（预递减）
    const uint32_t instSqd = (0x40u << 25u) | (3u << 16u) | 0x37u;
    assert(ClassifyLowerDataStore(instSqd, false) == Vu1LowerStoreKind::Sqd);
    assert(ComputeLowerDataStoreQwordIndex(instSqd, Vu1LowerStoreKind::Sqd, st) == 0x0Fu);

    // I-bit 置位时下校是立即数，绝不可误判为存储
    assert(ClassifyLowerDataStore(instSq, true) == Vu1LowerStoreKind::None);

    // 验证 16KB 数据区写入 -> UndoLog 回滚逐字节还原
    std::array<uint8_t, kVu1DataMemBytes> memBefore{};
    ps2x::selfcheck::DeterministicRng rng(0x123456789ABCDEF0ull);
    for (uint8_t &b : memBefore)
        b = static_cast<uint8_t>(rng.nextU32() & 0xFFu);

    std::array<uint8_t, kVu1DataMemBytes> memWork = memBefore;
    Vu1QwordUndoLog undo{};
    undo.BeginRun(64u);

    const uint32_t qIdx = ComputeLowerDataStoreQwordIndex(instSqd, Vu1LowerStoreKind::Sqd, st);
    assert(undo.RecordBeforeWrite(memWork.data(), qIdx));
    std::memset(memWork.data() + static_cast<size_t>(qIdx) * 16u, 0xA5, 16u);
    assert(std::memcmp(memBefore.data(), memWork.data(), kVu1DataMemBytes) != 0);

    (void)undo.RollbackAndReturnFalse(memWork.data());
    assert(std::memcmp(memBefore.data(), memWork.data(), kVu1DataMemBytes) == 0);
    return true;
}

// 测试 3：EE A/B 快照比对与自动熔断断言
bool testEeAbDiffAndAutoTrip()
{
    using namespace ps2x::selfcheck;

    SelfCheckConfig cfg{};
    cfg.enabled = true;
    cfg.maxFloatUlp = 0u;
    cfg.autoTripKillSwitch = true;

    auto &ks = GlobalSelfCheckKillSwitch();
    ks.resetForTests();

    EeStateSnapshot base{};
    base.pc = 0x00100040u;
    base.gpr[2][0] = 0xDEADBEEFull;

    // 3a) 完全一致 -> ExactMatch，不熔断
    DiffReport okRep = RunAbSelfCheck<EeStateSnapshot>(
        cfg, ks, TripReason::EeSnapshotMismatch,
        [&]() { return base; },
        [&]() { return base; },
        CompareEeSnapshots);
    assert(okRep.severity == DiffSeverity::ExactMatch);
    assert(!ks.isTripped());

    // 3b) 注入单比特 GPR 偏差 -> MustRollbackBug，自动熔断
    EeStateSnapshot broken = base;
    broken.gpr[2][0] ^= 1ull;
    DiffReport badRep = RunAbSelfCheck<EeStateSnapshot>(
        cfg, ks, TripReason::EeSnapshotMismatch,
        [&]() { return base; },
        [&]() { return broken; },
        CompareEeSnapshots);
    assert(badRep.severity == DiffSeverity::MustRollbackBug);
    assert(ks.isTripped());

    ks.resetForTests();
    return true;
}

} // namespace

int main()
{
    NullGsBackend stubGs{};
    std::vector<uint8_t> dummyVram(4u * 1024u * 1024u, 0u);
    stubGs.Initialize(dummyVram.data(), static_cast<uint32_t>(dummyVram.size()));

    assert(testKillSwitchPropagation());
    assert(testVu1StoreAddressAndUndoClosure());
    assert(testEeAbDiffAndAutoTrip());

    std::printf("[PASS] recomp_headless_selfcheck: S1/S2/S3 baseline assertions passed.\n");
    return 0;
}
```

---

### ③ 熔断、冷却与失效回退口径

1. **熔断触发与双域传播**：
   - 任一 `MustRollbackBug`、`WatchdogTimeout` 或 `UndoLogOverflowOrFail` 触发 `GlobalSelfCheckKillSwitch().trip(reason)`。
   - **EE 域**：`trip()` 立刻向绑定的 `EeSafepointControl` 置位 `kSafepointForceFallback`；正在运行的函数在下一循环头/特权后安全点立即 `return` 交还 `EeScheduler`，且 `EeScheduler` burst 入口同步检测 `isTripped()` 直接跳过快路径。
   - **VU1 域**：`VU1Interpreter::run()` 块级入口与块间 `while` 条件均检测 `isTripped()`，立刻中止块循环，落回原 1701 行精确解释器。
2. **冷却与永久锁死状态机**：
   - 默认 `PS2X_RECOMP_FALLBACK_COOLDOWN_MS=0` 且 `PS2X_RECOMP_MAX_TRIPS=1`：**首次熔断即永久锁死**（`m_permanentlyLocked = true`），整机直至进程重启均运行于精确基线，杜绝快慢路径反复震荡。
   - 仅当调试显式设置 `PS2X_RECOMP_FALLBACK_COOLDOWN_MS=<ms>` 且 `PS2X_RECOMP_MAX_TRIPS > 1` 时，冷却到期后允许有限次重试，达到上限仍永久锁死。
3. **开关关闭零改动**：所有 `PS2X_RECOMP_*` 与 `PS2X_VU1_NATIVE` 默认 `0`，关闭时发射代码与运行期热路径均与 HEAD 逐项一致。
4. **设备丢失 / SMC / 微码改写失效路径**：
   - **图形设备丢失（DX11 `DXGI_ERROR_DEVICE_REMOVED` / WGL 上下文重建）**：恢复前调用 `GlobalSelfCheckKillSwitch().trip(TripReason::DeviceLostOrExternal, /*forcePermanent=*/false)` 暂停快路径，避免在重建窗口触发异步状态竞态。
   - **EE 代码自修改（SMC / `CACHE` I-Cache 刷新 / DMA 覆写代码页）**：写路径调用 `runtime->eeSafepointControl().notifyCodeModified()`，递增 `smcEpoch` 并抬 `kSafepointSmcDirty`，当前块在安全点退出并重查分派表。
   - **VU1 微码改写（VIF1 `MPG` / VU1 `reset()`）**：`m_cachedCodeGeneration` 递增使旧 `Vu1CompiledBlockCache` 槽位在 `lookup()` 自动失效；`reset()` 显式调用 `m_nativeBlockCache.invalidateAll()`。

---

### 收益与风险评估（不预设加速比，锚定 i3-4170 + HD4400 + 12GB DDR3 UMA）

| 阶段 | 预期收益（机制级） | 主要风险与缓解 |
| :--- | :--- | :--- |
| **S1 地基** | 建立零热路径 `getenv` 的统一开关、缓存行对齐（64B）控制块与双域熔断底座，为后续灰度验证提供可复现断言 | 风险极低；仅需确保 `PS2Runtime` 析构解绑防止静态析构序问题（已处理） |
| **S2 EE 快分派** | 减少 Haswell 2C4T 上直线指令频繁写回 `ctx->pc` 带来的 store buffer 压力与 L1D 写带宽占用；闭合循环减少 `EeScheduler` 高频查表开销 | **风险**：长循环缺安全点会延迟中断响应；非 MMIO 但触发异常的指令若漏判 `requiresExactPc` 会导致 `EPC` 偏移。**缓解**：全部内部标签插桩、特权/陷阱/CACHE 强制物化 PC、默认关+A/B 熔断 |
| **S3 VU1 块级 native** | O1 减少逐拍空管线检查开销；O2/O4 消除直线微码块的重复外部循环分派；固定 256 槽块缓存约 512KB，不挤占 12GB DDR3-1333 UMA 带宽 | **风险**：VU1 管线延迟/FMAC 粘滞/存储地址计算偏差会导致顶点或骨骼静默错位。**缓解**：已修复 `SQ/ISW/SQI/SQD` UndoLog 编码、回滚清理残留管线、提供 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 逐块回滚压力验证 |
WebChannel 会话已建立并关闭 (SID=LsDeV-..._Bbg)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_0155935469500060 requestId=r_98f3a303873760e4 responseId=rc_1f47b43312cb9a32
生成遥测: 出 25.4K tok · 解码 153.5 t/s (峰值 322) · 端到端 109.8 t/s · 首字 57.0s · 总 230.8s
