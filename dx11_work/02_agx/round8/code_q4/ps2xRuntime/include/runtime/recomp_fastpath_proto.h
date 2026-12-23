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