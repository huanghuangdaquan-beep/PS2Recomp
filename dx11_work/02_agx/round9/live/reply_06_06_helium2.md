生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Integrating execution stages and finalizing the GS batcher
[Agent 状态] Implementing S1 foundation with safety self-check
[Agent 状态] Applying S2 EE fast dispatch patches
[Agent 状态] Applying S3 VU1 native block execution
[Agent 状态] Integrating GS DX11 batcher offscreen harness
[Agent 状态] Finalizing GS DX11 present helper implementation
[思考] 解析代码结构以修复补丁程序
模型输出:
### 结论与关键问题定位

对照嵌入源码逐行核对，本轮合入前有 **4 处实锤缺陷** 与 **1 处脚本不一致** 必须先修，再按 **S1 → S2 → S3** 逐阶段开默认 `0` 开关：

1. **`include/runtime/recomp_fastpath_proto.h`（MSVC 编译失败点）**：调用了 `__cpuid` / `__cpuidex`，但未 `#include <intrin.h>`，在 Windows/MSVC 上无法通过编译。
2. **`include/runtime/recomp_selfcheck.h`（严格位比对与配置缓存缺陷）**：
   - `LoadSelfCheckConfigOnce()` 实际未做 `static const` 缓存，每次调用仍触发 `std::getenv`；
   - `FloatUlpDistance(+0.0f, -0.0f)` 返回 `0`，导致 `maxFloatUlp == 0`（严格逐比特比对）时漏报符号位差异；
   - 缺少全局共享熔断器访问器，S2（EE）与 S3（VU1）无法统一挂接同一 kill-switch。
3. **`src/lib/vu/ps2_vu1_native_blocks.cpp`（VU1 下校真实编码错位）**：
   - `isLowerDataMemStore()` 错误检查了 `op == 0x41 / 0x45`；PS2 VU 真实下校编码中（bits `31..25`），`LQ=0x00`、`SQ=0x01`、`ILW=0x04`、`ISW=0x05`，`0x40` 才是特殊扩展组（`SQI=0x35`、`SQD=0x37`、`XGKICK=0x3C`）；
   - 缺少 `XGKICK` 拦截守卫与按真实下校编码计算 16KB qword 索引（1024 qwords，`& 0x3FFu`）及 `vi` 16-bit 回绕的辅助函数。
4. **`include/runtime/ee_native_state.h`（跨安全点复用隐患）**：`FlushHotStateToContext()` 写回规范上下文后未清零 `hot.dirtyMask`，且 `EeSafepointControl` 缺少与自检熔断器联动的 helper。
5. **`dx11_work/03_impl/dev_build_ninja.ps1` 与 `cmake/ReleaseMode.cmake`（开关未显式同步）**：`ReleaseMode.cmake` 已实现默认 `OFF` 的 `PS2X_FAST_ITER`（关闭 `/GL` + `/LTCG` + IPO，保留 `/O2` `/Ob2` `/fp:precise`），但 `dev_build_ninja.ps1` 只传了 `-DPS2X_ENABLE_LTO`，未显式传 `-DPS2X_FAST_ITER`（易在复用旧缓存目录时漂移）。

---

## ① S1 → S2 → S3 精确合入步骤

| 阶段 | 独立默认 0 开关 | 关时一致性保证 | 失败回退动作 |
| :--- | :--- | :--- | :--- |
| **S1 地基** | `PS2X_RECOMP_SELFCHECK=0` | 零执行路径变更；不修改 EE/VU1 分派与解释器 | 自动置位 `SelfCheckKillSwitch`；或 unset env 重启 |
| **S2 EE 快分派** | `PS2X_RECOMP_FAST_DISPATCH=0`、`PS2X_RECOMP_NATIVE_STATE=0`、`PS2X_RECOMP_CLOSED_LOOP=0`、`PS2X_RECOMP_SAFEPOINTS=0` | 任一为 `0` 时走原有逐指令 `ctx->pc` 写回与原调度器入口 | 命中熔断或任意安全点标志立即 `FlushHotStateToContext` 交还旧调度器 |
| **S3 VU1 块级 native** | `PS2X_VU1_NATIVE=0`（默认 tier `O1`，可选 `PS2X_VU1_NATIVE_TIER=O1/O2/O4`） | 关闭时 `ps2_vu1_core.cpp` 纯解释器原样运行，不触碰块缓存 | 守卫拒绝或违例触发 `Vu1QwordUndoLog` 精确回滚并重放精确解释器 |

### 阶段 S1：地基（配置 + 熔断骨架 + 严格位级快照）

最小接线只需 3 个头文件（无执行路径变更）：
- `include/runtime/recomp_fastpath_proto.h`（补 `<intrin.h>`，保留 `CPUID.7 EBX bit5` AVX2 opt-in 探针，基线 x86-64-v2）；
- `include/runtime/recomp_selfcheck.h`（修 `GetSelfCheckConfigOnce()` 单次解析、`maxFloatUlp==0` 严控符号位、增加 `GetGlobalRecompKillSwitch()`）；
- `include/runtime/ee_native_state.h`（`FlushHotStateToContext` 写回后清 `dirtyMask`，增加 `tripForceFallback()`）。

**S1 必须通过的自检断言**：
1. `FloatUlpDistance(0x00000000u, 0x80000000u)` 在 `maxFloatUlp == 0` 路径下触发 `MustRollbackBug`（不得漏报 `+0.0f` vs `-0.0f`）。
2. `CompareEeSnapshots` 对 `gpr[i]` 高/低 64 位、`fprBits`、`fpuAccBits`、`fcr31`、`hi/lo`、`pc`、`cop0Status/Cause/Epc` 任意 1-bit 翻转均返回 `MustRollbackBug`。
3. `CompareVu1Snapshots` 对 `pc/mac/clip/status/r/cycles/ebit/branch/vi[16]/vf[32][4]/acc[4]/q/p/i/vuData[16KB]` 任意 1-bit 翻转均返回 `MustRollbackBug`。
4. `RunAbSelfCheck` 注入 `MustRollbackBug` 或模拟超 `maxWallMs` 时，`GetGlobalRecompKillSwitch().isTripped()` 必须立即变为 `true`。

=== FILE: include/runtime/recomp_fastpath_proto.h ===
```h
#pragma once

#include <cstdint>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h> // MSVC 下 __cpuid / __cpuidex 必须显式包含，否则编译失败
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

// 通用最小原型块描述符（EE 基本块/函数 与 VU1 微码块统一抽象，禁止硬编码地址或游戏特化）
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

// 统一回退钩子签名：快路径拒绝或回滚时调用，确保 100% 回到精确基线
using FallbackExecutorFn = void (*)(void *opaqueContext, uint32_t startPc, uint32_t maxCycles);

// 最小原型分发器骨架：能力探测 -> 尝试快路径 -> 失败自动回退基线
class FastPathDispatcherProto
{
public:
    struct CpuCapabilities
    {
        bool hasSse42 = false; // x86-64-v2 基线
        bool hasAvx2 = false;  // CPUID.7 EBX bit5（仅作 opt-in，Haswell i3-4170 支持）
    };

    static CpuCapabilities probeCpuOnce() noexcept
    {
        static const CpuCapabilities kCaps = []() noexcept {
            CpuCapabilities c{};
            c.hasSse42 = true; // 目标平台基线保证 x86-64-v2
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
            int regs[4] = {0, 0, 0, 0};
            __cpuid(regs, 0);
            if (regs[0] >= 1)
            {
                __cpuid(regs, 1);
                c.hasSse42 = (regs[2] & (1 << 20)) != 0; // ECX bit 20: SSE4.2
            }
            if (regs[0] >= 7)
            {
                __cpuidex(regs, 7, 0);
                c.hasAvx2 = (regs[1] & (1 << 5)) != 0; // EBX bit 5: AVX2
            }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
            unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
            __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0u));
            const unsigned int maxLeaf = eax;
            if (maxLeaf >= 1u)
            {
                __asm__ __volatile__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1u), "c"(0u));
                c.hasSse42 = (ecx & (1u << 20)) != 0u;
            }
            if (maxLeaf >= 7u)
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
        // 守卫拒绝或已回滚：无条件交回精确基线执行器
        if (fallbackFn != nullptr)
        {
            fallbackFn(opaqueContext, desc.entryPc, budgetCycles);
        }
        return res;
    }
};

} // namespace ps2x::fastpath
```

=== FILE: include/runtime/recomp_selfcheck.h ===
```h
#pragma once

#include "runtime/ps2_vu1.h"

#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace ps2x::selfcheck
{

enum class DiffSeverity : uint8_t
{
    ExactMatch = 0u,       // 逐比特完全一致
    AcceptableApprox = 1u, // 仅在显式允许 ULP 容差范围内的浮点尾数近似
    MustRollbackBug = 2u,  // 任何整数/标志/PC/内存/周期/超界浮点差异，必须回退并熔断
    WatchdogTimeout = 3u,  // 超过步数或墙钟超时，疑似死循环或安全点缺失
};

struct SelfCheckConfig
{
    bool enabled = false;                  // PS2X_RECOMP_SELFCHECK=1
    uint64_t seed = 0x9E3779B97F4A7C15ull; // PS2X_RECOMP_SELFCHECK_SEED
    uint32_t maxFloatUlp = 0u;             // 默认 0：严格逐比特比对（含 +0.0/-0.0 符号位）
    uint32_t maxSteps = 100000u;           // 单样本最大执行步数
    uint32_t maxWallMs = 2000u;            // 单样本墙钟超时（毫秒）
    bool autoTripKillSwitch = true;
};

// 进程级单次解析，消除重复 getenv 开销
inline const SelfCheckConfig &GetSelfCheckConfigOnce() noexcept
{
    static const SelfCheckConfig kCfg = []() noexcept {
        SelfCheckConfig cfg{};
        if (const char *en = std::getenv("PS2X_RECOMP_SELFCHECK"))
        {
            cfg.enabled = (std::strcmp(en, "1") == 0 ||
                           std::strcmp(en, "true") == 0 ||
                           std::strcmp(en, "TRUE") == 0 ||
                           std::strcmp(en, "on") == 0);
        }
        if (const char *s = std::getenv("PS2X_RECOMP_SELFCHECK_SEED"))
        {
            char *end = nullptr;
            unsigned long long v = std::strtoull(s, &end, 0);
            if (end != s && v != 0ull)
                cfg.seed = static_cast<uint64_t>(v);
        }
        return cfg;
    }();
    return kCfg;
}

// 兼容旧调用名：直接返回缓存副本
inline SelfCheckConfig LoadSelfCheckConfigOnce() noexcept
{
    return GetSelfCheckConfigOnce();
}

// 确定性 PRNG（xorshift64*），保证任意机器、任意次运行生成完全相同的合成测试序列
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

// VU1 可序列化精确快照（含 16KB 数据区与全状态）
struct Vu1StateSnapshot
{
    VU1State state{};
    std::array<uint8_t, 16u * 1024u> vuData{};
    bool hasVuData = false;
};

// 调度与周期回归指标
struct ScheduleRegressionMetrics
{
    uint32_t sliceBudgetCycles = 0u;
    uint64_t safepointTriggers = 0ull;
    uint64_t interruptsInjected = 0ull;
    uint64_t fallbackCount = 0ull;
    uint64_t undoRollbackCount = 0ull;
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

// 按有序整数空间计算两个 IEEE-754 float 之间的 ULP 距离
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

// 严格浮点比对：maxFloatUlp==0 时直接按位比较，避免 +0.0f 与 -0.0f 被 ULP 距离折叠为 0
inline DiffSeverity CompareFloatBits(uint32_t baseBits, uint32_t fastBits, uint32_t maxFloatUlp) noexcept
{
    if (baseBits == fastBits)
        return DiffSeverity::ExactMatch;
    if (maxFloatUlp == 0u)
        return DiffSeverity::MustRollbackBug;
    const uint32_t ulp = FloatUlpDistance(baseBits, fastBits);
    return (ulp <= maxFloatUlp) ? DiffSeverity::AcceptableApprox : DiffSeverity::MustRollbackBug;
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

// 逐比特比对 EE 快照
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
            const uint64_t bv = (base.gpr[i][0] != fast.gpr[i][0]) ? base.gpr[i][0] : base.gpr[i][1];
            const uint64_t fv = (base.gpr[i][0] != fast.gpr[i][0]) ? fast.gpr[i][0] : fast.gpr[i][1];
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "ee.gpr", bv, fv);
        }
        const DiffSeverity sev = CompareFloatBits(base.fprBits[i], fast.fprBits[i], maxFloatUlp);
        if (sev != DiffSeverity::ExactMatch)
            RecordMismatch(rep, sev, "ee.fpr", base.fprBits[i], fast.fprBits[i]);
    }

    const DiffSeverity accSev = CompareFloatBits(base.fpuAccBits, fast.fpuAccBits, maxFloatUlp);
    if (accSev != DiffSeverity::ExactMatch)
        RecordMismatch(rep, accSev, "ee.fpu_acc", base.fpuAccBits, fast.fpuAccBits);
    return rep;
}

// 逐比特比对 VU1 快照（含 FMAC/CLIP/Status/VI/PC/Cycles 与 16KB 数据区）
inline DiffReport CompareVu1Snapshots(const Vu1StateSnapshot &base,
                                      const Vu1StateSnapshot &fast,
                                      uint32_t maxFloatUlp = 0u)
{
    DiffReport rep{};
    const VU1State &b = base.state;
    const VU1State &f = fast.state;

    // 1) 精确整型、标志与控制状态（0 容差）
    if (b.pc != f.pc) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.pc", b.pc, f.pc);
    if (b.mac != f.mac) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.mac", b.mac, f.mac);
    if (b.clip != f.clip) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.clip", b.clip, f.clip);
    if (b.status != f.status) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.status", b.status, f.status);
    if (b.r != f.r) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.r", b.r, f.r);
    if (b.cycles != f.cycles) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.cycles", b.cycles, f.cycles);
    if (b.ebit != f.ebit) RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.ebit", b.ebit, f.ebit);
    if (b.branchPending != f.branchPending || b.branchTarget != f.branchTarget)
        RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.branch", b.branchTarget, f.branchTarget);

    for (size_t i = 0; i < 16; ++i)
    {
        if (b.vi[i] != f.vi[i])
            RecordMismatch(rep, DiffSeverity::MustRollbackBug, "vu1.vi",
                           static_cast<uint32_t>(b.vi[i]), static_cast<uint32_t>(f.vi[i]));
    }

    // 2) 向量寄存器 VF[32][4]、ACC[4] 与标量 Q/P/I 位级比对
    auto checkFloat = [&](const char *name, float bf, float ff) {
        const uint32_t bb = std::bit_cast<uint32_t>(bf);
        const uint32_t fb = std::bit_cast<uint32_t>(ff);
        const DiffSeverity sev = CompareFloatBits(bb, fb, maxFloatUlp);
        if (sev != DiffSeverity::ExactMatch)
            RecordMismatch(rep, sev, name, bb, fb);
    };

    for (size_t r = 0; r < 32; ++r)
        for (size_t lane = 0; lane < 4; ++lane)
            checkFloat("vu1.vf", b.vf[r][lane], f.vf[r][lane]);

    for (size_t lane = 0; lane < 4; ++lane)
        checkFloat("vu1.acc", b.acc[lane], f.acc[lane]);

    checkFloat("vu1.q", b.q, f.q);
    checkFloat("vu1.p", b.p, f.p);
    checkFloat("vu1.i", b.i, f.i);

    // 3) 16KB VU1 数据内存逐字节比对（0 容差）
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

// 运行期自动熔断器：任一 MustRollbackBug 或 WatchdogTimeout 立刻关闭快路径
class SelfCheckKillSwitch
{
public:
    bool isTripped() const noexcept { return m_tripped.load(std::memory_order_acquire); }
    void trip() noexcept { m_tripped.store(true, std::memory_order_release); }
    void reset() noexcept { m_tripped.store(false, std::memory_order_release); }

private:
    std::atomic<bool> m_tripped{false};
};

// S1 全局共享熔断骨架：S2(EE) 与 S3(VU1) 统一查询此实例，避免各自私建熔断状态
inline SelfCheckKillSwitch &GetGlobalRecompKillSwitch() noexcept
{
    static SelfCheckKillSwitch kSwitch{};
    return kSwitch;
}

// 通用 A/B 双跑驱动器（带墙钟看门狗与自动熔断）
template <typename SnapshotT, typename RunBaselineFn, typename RunFastFn, typename CompareFn>
inline DiffReport RunAbSelfCheck(const SelfCheckConfig &cfg,
                                 SelfCheckKillSwitch &killSwitch,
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
            killSwitch.trip();
        return timeoutRep;
    }

    DiffReport rep = compareFn(baseSnap, fastSnap, cfg.maxFloatUlp);
    rep.metrics.elapsedWallUs = elapsedUs;

    if (rep.severity == DiffSeverity::MustRollbackBug && cfg.autoTripKillSwitch)
    {
        killSwitch.trip();
    }
    return rep;
}

} // namespace ps2x::selfcheck
```

---

### 阶段 S2：EE 快分派（去直线 PC 回写 + 安全点 + 闭合循环）

**落点与补丁**：
1. `include/runtime/ee_native_state.h`：替换 `FlushHotStateToContext` 与 `EeSafepointControl`（补 `dirtyMask = 0u` 清零与 `tripForceFallback()`，保证跨安全点恢复后不会重复写回脏镜像）。
2. `ps2xRecomp/src/lib/function_emitter.cpp`（离线工具链，由 round7 `q_01..q_08` 接入）：
   - **去直线 PC 回写**：仅在 `fastDispatch` 开启时，省略同一基本块内部非分支、非异常、非 MMIO 指令前的逐指令 `ctx->pc = ...;`；**在函数入口、分支延迟槽前、SYSCALL/BREAK/MTC0/EI/DI/ERET 前、安全点出口前必须补回精确 `ctx->pc`**。
   - **安全点插入位置**：只在**循环回边 / 基本块边界**插入安全点检查，**禁止放在指令中间或延迟槽与分支之间**。
3. `EeScheduler` 闭合循环检查点：
   - 进入快路径前先检查 `GetGlobalRecompKillSwitch().isTripped()` 与 `!EeSafepointControl::hasUrgentEvent()`；
   - 循环体每消耗一拍累加 `pendingCycles`，命中 `sliceLimit`（默认 `4096u`）或任意 `kSafepointIrqPending | kSafepointException | kSafepointCopUnusable | kSafepointCop0StateWrite | kSafepointSmcDirty | kSafepointForceFallback` 时，立即 `FlushHotStateToContext` 并交还调度器。

**函数级补丁（`include/runtime/ee_native_state.h` 内替换）**：

```h
inline void tripForceFallback(EeSafepointControl &ctrl) noexcept
{
    ctrl.fallbackCount.fetch_add(1ull, std::memory_order_relaxed);
    ctrl.raiseFlag(kSafepointForceFallback);
}

template <typename ContextT>
inline void FlushHotStateToContext(EeNativeHotState &hot, ContextT &ctx) noexcept
{
    // 函数出口/MMIO/异常/安全点前调用，把热镜像精确写回规范上下文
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
    // 写回后清零脏位，避免同一热镜像在跨安全点恢复后重复覆盖规范上下文
    hot.dirtyMask = 0u;
}
```

**S2 必须通过的自检断言**：
1. 任意 `fastDispatch=1` 合成函数与 `fastDispatch=0` 跑同一随机种子序列，`CompareEeSnapshots(base, fast, 0)` 零差异。
2. 延迟槽与分支之间不插入安全点：在分支前注入 `kSafepointIrqPending` 时，必须按精确 PC（非指令中间）退出。
3. 注入 `kSafepointSmcDirty` / `kSafepointCop0StateWrite` / `kSafepointForceFallback` 时，`pendingFlags` 在下一个回边立即响应并 `FlushHotStateToContext`，`safepointHits` 递增且不丢 GPR/FPR/HI/LO/PC。
4. 切片周期耗尽（默认 `4096` 拍）时，闭合循环准确退出交还调度器，不触发 `WatchdogTimeout`。

**`function_emitter.cpp` 本机离线单独编译验证方式（不依赖运行时 lib）**：
`function_emitter.cpp` 属于离线代码生成工具 `ps2xRecomp`，完全不链接 `ps2_runtime` / DX11 / OpenGL / raylib。在 VS2022 Developer PowerShell 下直接做语法与单元验证即可：
```powershell
# 1) 若只需快速语法/类型检查（不链接生成 exe）：
cl.exe /nologo /std:c++20 /EHsc /O2 /fp:precise /W3 /c `
  /I ps2xRecomp\include `
  ps2xRecomp\src\lib\function_emitter.cpp `
  /Fo:dx11_work\tmp_function_emitter.obj

# 2) 若通过 CMake 只构建离线工具（不影响 ninja_build 运行时缓存）：
cmake -S . -B dx11_work\recomp_tool_build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DPS2X_BUILD_RECOMP=ON -DPS2X_BUILD_ANALYZER=OFF `
  -DPS2X_BUILD_TEST=OFF -DPS2X_BUILD_STUDIO=OFF `
  -DPS2X_ENABLE_DX11=OFF -DPS2X_ENABLE_OPENGL=OFF
cmake --build dx11_work\recomp_tool_build --target ps2xRecomp -j 4
```

---

### 阶段 S3：VU1 块级 native（O1 → O2/O4 + 精确 UndoLog + 真实下校编码）

**本阶段核心修复**：
1. 按 PS2 VU 真实下校编码（bits `31..25`）重写存储与 `XGKICK` 识别：`SQ=0x01`、`ISW=0x05`、`0x40` 扩展组内 `SQI=0x35`、`SQD=0x37`、`XGKICK=0x3C`。
2. 提供 `ComputeVu1LowerStoreQwordIndex()` 统一按真实编码算 16KB qword 索引（11-bit 有符号立即数符号扩展、`vi` 16-bit 回绕、最终 `& 0x3FFu`）。
3. 入口守卫覆盖：活跃管线（FMAC/FDIV/EFU 非空）、`XGKICK`、非法位置分支、E-bit/D-bit/T-bit、停机延迟槽、`CLIP` 与 `FCSET` 同对、上下校读写冲突。
4. 涉及内存写前必须调用 `WriteVu1DataQwordWithUndo()` 记录原始 16B，任意违例触发 `undoLog.Rollback()` 后重放精确解释器。

=== FILE: src/lib/vu/ps2_vu1_native_blocks.cpp ===
```cpp
#include "ps2_vu1_native_blocks.h"
#include "ps2_vu1_detail.h"

#include <algorithm>
#include <cmath>

namespace ps2x::vu1
{

namespace
{

// 11-bit 有符号立即数符号扩展（用于 LQ/SQ/ILW/ISW qword 偏移）
constexpr int32_t signExtendImm11(uint32_t lower) noexcept
{
    const uint32_t raw = lower & 0x7FFu;
    return (raw & 0x400u) != 0u ? static_cast<int32_t>(raw | 0xFFFFF800u)
                                : static_cast<int32_t>(raw);
}

// 检测单条下校指令是否写 16KB VU1 数据内存（严格按 PS2 VU 真实下校编码）
bool isLowerDataMemStore(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false; // I-bit 置位时下校 32-bit 为立即数 I，不执行下校指令
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    // 真实编码：LQ=0x00, SQ=0x01, ILW=0x04, ISW=0x05（不得误写成 0x41/0x45）
    if (op == 0x01u || op == 0x05u)
        return true;
    // 0x40 特殊扩展组：低 6 位 0x35=SQI, 0x37=SQD
    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u || lo6 == 0x37u)
            return true;
    }
    return false;
}

// 检测下校指令是否为 XGKICK（具有外部 GIF 副作用，UndoLog 无法回滚，必须拒出）
bool isLowerXgkick(uint32_t lower, bool iBit) noexcept
{
    if (iBit)
        return false;
    const uint32_t op = (lower >> 25u) & 0x7Fu;
    return op == 0x40u && (lower & 0x3Fu) == 0x3Cu;
}

// 检测下校指令是否为 FCSET（与上校 CLIP 同对时必须拒绝）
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
    // B(0x20), BAL(0x21), JR(0x24), JALR(0x25), IBEQ(0x28), IBNE(0x29),
    // IBLTZ(0x2C), IBGTZ(0x2D), IBLEZ(0x2E), IBGEZ(0x2F)
    return op == 0x20u || op == 0x21u || op == 0x24u || op == 0x25u ||
           op == 0x28u || op == 0x29u || (op >= 0x2Cu && op <= 0x2Fu);
}

} // namespace

// 按真实下校存储编码计算 16KB VU1 数据区 qword 索引（0..1023）
// 返回 true 表示该指令为存储类并成功算出索引；同时按规则回绕 vi[it]（16-bit）
bool ComputeVu1LowerStoreQwordIndex(uint32_t lower,
                                    bool iBit,
                                    const uint16_t vi[16],
                                    uint32_t &outQwordIndex,
                                    uint8_t &outPostViReg,
                                    uint16_t &outPostViVal) noexcept
{
    outQwordIndex = 0u;
    outPostViReg = 0u;
    outPostViVal = 0u;
    if (iBit || !vi)
        return false;

    const uint32_t op = (lower >> 25u) & 0x7Fu;
    const uint32_t it = (lower >> 16u) & 0x0Fu;

    // SQ fs, imm11(it) (0x01)：基址寄存器位于 it(20..16)
    if (op == 0x01u)
    {
        const int32_t addr = static_cast<int32_t>(vi[it]) + signExtendImm11(lower);
        outQwordIndex = static_cast<uint32_t>(addr) & (kVu1DataMemQwords - 1u);
        return true;
    }

    // ISW it, imm11(is) (0x05)：基址寄存器位于 is(15..11)
    if (op == 0x05u)
    {
        const uint32_t is = (lower >> 11u) & 0x0Fu;
        const int32_t addr = static_cast<int32_t>(vi[is]) + signExtendImm11(lower);
        outQwordIndex = static_cast<uint32_t>(addr) & (kVu1DataMemQwords - 1u);
        return true;
    }

    if (op == 0x40u)
    {
        const uint32_t lo6 = lower & 0x3Fu;
        if (lo6 == 0x35u)
        {
            // SQI fs, (it++)：先取 vi[it]，再 16-bit 回绕加 1（vi0 恒为 0）
            outQwordIndex = static_cast<uint32_t>(vi[it]) & (kVu1DataMemQwords - 1u);
            if (it != 0u)
            {
                outPostViReg = static_cast<uint8_t>(it);
                outPostViVal = static_cast<uint16_t>((vi[it] + 1u) & 0xFFFFu);
            }
            return true;
        }
        if (lo6 == 0x37u)
        {
            // SQD fs, (--it)：先 16-bit 回绕减 1，再用新值寻址（vi0 恒为 0）
            const uint16_t nextVi = (it != 0u) ? static_cast<uint16_t>((vi[it] - 1u) & 0xFFFFu) : 0u;
            outQwordIndex = static_cast<uint32_t>(nextVi) & (kVu1DataMemQwords - 1u);
            if (it != 0u)
            {
                outPostViReg = static_cast<uint8_t>(it);
                outPostViVal = nextVi;
            }
            return true;
        }
    }

    return false;
}

// 供 VU1Interpreter 内部调用的块级静态结构验证封装
Vu1TranslateRejectReason ValidateBlockPairsForTier(Vu1CompiledBlock &block,
                                                   const std::array<Vu1PairFlags, Vu1CompiledBlock::kMaxPairsPerBlock> &flags,
                                                   Vu1NativeTier targetTier) noexcept
{
    if (block.pairCount == 0u)
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

    bool prevWasBranch = false;
    for (uint32_t idx = 0u; idx < block.pairCount; ++idx)
    {
        const Vu1PairFlags &pf = flags[idx];
        const Vu1CompiledPairDesc &pd = block.pairs[idx];

        // XGKICK 涉及外部 GIF/GS 副作用，无法被 VU1 UndoLog 回滚，一律拒出
        if (isLowerXgkick(pd.lower, pd.iBit))
            return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;

        // O2 只允许纯直线段（不含分支）；O4 允许标准倒数第二对分支 + 合法延迟槽
        if (targetTier == Vu1NativeTier::O2 && pf.isBranch)
            return Vu1TranslateRejectReason::BranchNotPenultimatePair;

        const Vu1TranslateRejectReason reason =
            ValidateVu1PairStructure(pf, idx, block.pairCount, prevWasBranch);
        if (reason != Vu1TranslateRejectReason::Supported)
            return reason;

        prevWasBranch = pf.isBranch;
    }

    // O4 额外验证 lane 推测守卫：未满足则必须拒绝并回退精确解释器
    if (targetTier == Vu1NativeTier::O4 &&
        !AreSpeculatedLanesSatisfied(block.reqCleanLaneMask, block.knownCleanLaneMask))
    {
        return Vu1TranslateRejectReason::UnsupportedOpcodeOrFlagRead;
    }

    return Vu1TranslateRejectReason::Supported;
}

// 辅助：构建单对的 Vu1PairFlags 与内存写标记
Vu1PairFlags BuildPairFlagsFromRaw(uint32_t upper,
                                   uint32_t lower,
                                   bool iBit,
                                   bool eBit,
                                   bool dBit,
                                   bool tBit,
                                   bool writesClip,
                                   bool hasRwHazard,
                                   bool &outWritesDataMem) noexcept
{
    Vu1PairFlags pf{};
    pf.isBranch = isLowerBranch(lower, iBit);
    pf.hasEBit = eBit;
    pf.hasDBit = dBit;
    pf.hasTBit = tBit;
    pf.writesClip = writesClip;
    pf.writesFcset = isLowerFcset(lower, iBit);
    pf.hasRwHazard = hasRwHazard;
    outWritesDataMem = isLowerDataMemStore(lower, iBit);
    (void)upper;
    return pf;
}

} // namespace ps2x::vu1
```

（若 `ps2_vu1_native_blocks.h` 未声明 `ComputeVu1LowerStoreQwordIndex`，在命名空间 `ps2x::vu1` 末尾补一行声明即可。）

**S3 必须通过的 VU 位级断言**：
1. FMAC sticky / 标志红旗、CLIP 24-bit 移位历史、上下校写同一 VF 掩码碰撞、`vi` 16-bit 回绕（`0xFFFF + 1 == 0x0000`、`0x0000 - 1 == 0xFFFF`）、`vi0` 写忽略。
2. 块内含 `SQ` (`0x01`)、`ISW` (`0x05`)、`SQI` (`0x40/0x35`)、`SQD` (`0x40/0x37`) 强制触发 `PS2X_VU1_FORCE_FALLBACK_REPLAY=1` 后，16KB `vuData` 逐字节与执行前一致。
3. 块内含 `XGKICK` (`0x40/0x3C`) 必须返回拒出原因，不进入 native 执行。
4. `CompareVu1Snapshots(interp, native, 0)` 全字段逐比特一致。

---

## ② 残留补齐

### 1) V2 batcher 离屏对照夹具（无窗口直连 `GSDx11BatcherV2`）

直接对接现有 `GSDx11BatcherV2`（使用 `D3D_DRIVER_TYPE_WARP`，无窗口、无 SwapChain），完整覆盖 3 条绘制路径：
1. **Plain VB**（`TRIANGLE` / `TRISTRIP` / `TRIFAN` 或未索引 `SPRITE`）
2. **Indexed Sprite IB**（`useBatcherV2SpriteIb=true`，`GS_PRIM_SPRITE` 2 顶点）
3. **UAV Instanced**（`useBatcherV2UavInst=true`，`instSrv != nullptr`，`uavInstanced == true`）

并验证 **3 条铁律**：不跨 CLUT 合批、缺字段 key 强制保守拆批、UAV BBox 重叠拆批。

=== FILE: src/lib/gs/dx11/gs_dx11_batcher_v2_offscreen_test.cpp ===
```cpp
// File: ps2xRuntime/src/lib/
WebChannel 会话已建立并关闭 (SID=xoSezt...uDlg)
执行阶段: ROUTED -> STREAMING
实际响应模型: Helium
会话坐标: conversationId=c_b9087b41579ea022 requestId=r_2a14fc27bd3b842a responseId=rc_772329b24794c2ac
生成遥测: 出 9.8K tok · 解码 21.5 t/s (峰值 455) · 端到端 19.6 t/s · 首字 32.8s · 总 501.0s
