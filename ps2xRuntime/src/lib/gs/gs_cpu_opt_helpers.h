#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <immintrin.h>
#include <intrin.h>
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
#include <immintrin.h>
#endif

namespace ps2x::gs::cpu
{

static constexpr uint32_t kCpuOptPageCount = 512u; // 4 MiB / 8 KB
static constexpr uint32_t kCpuOptPageWords = kCpuOptPageCount / 64u;
static constexpr uint32_t kCpuMaxPendingBatchPrims = 256u;
static constexpr uint32_t kCpuParallelMinPrims = 4u;
static constexpr uint32_t kCpuParallelMinHeight = 32u;

// O(1) 512-page bitset for QueuePrimitive read/write hazard detection.
struct GSCpuPageMask512
{
    std::array<uint64_t, kCpuOptPageWords> words{};

    void Clear() noexcept { words.fill(0ull); }

    void Set(uint32_t page) noexcept
    {
        const uint32_t p = page & (kCpuOptPageCount - 1u);
        words[p >> 6u] |= (1ull << (p & 63u));
    }

    bool Intersects(const GSCpuPageMask512 &other) const noexcept
    {
        uint64_t acc = 0ull;
        for (uint32_t i = 0u; i < kCpuOptPageWords; ++i)
            acc |= (words[i] & other.words[i]);
        return acc != 0ull;
    }

    void UnionWith(const GSCpuPageMask512 &other) noexcept
    {
        for (uint32_t i = 0u; i < kCpuOptPageWords; ++i)
            words[i] |= other.words[i];
    }
};

// Runtime AVX2 probe (E.15):
// Verifies OSXSAVE + AVX + XCR0(XMM/YMM) + CPUID.7(0).EBX bit 5 (AVX2).
// Prevents SIGILL on AVX1-only CPUs (e.g. Sandy/Ivy Bridge) or OS without YMM save.
inline bool ProbeCpuAvx2Support() noexcept
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int cpuInfo[4] = {0, 0, 0, 0};
    __cpuid(cpuInfo, 0);
    const int maxLeaf = cpuInfo[0];
    if (maxLeaf < 7)
        return false;

    __cpuid(cpuInfo, 1);
    const bool hasOsxsave = (cpuInfo[2] & (1 << 27)) != 0;
    const bool hasAvx = (cpuInfo[2] & (1 << 28)) != 0;
    if (!hasOsxsave || !hasAvx)
        return false;

    const unsigned long long xcr0 = _xgetbv(0);
    if ((xcr0 & 0x6ull) != 0x6ull)
        return false;

    __cpuidex(cpuInfo, 7, 0);
    const bool hasAvx2 = (cpuInfo[1] & (1 << 5)) != 0; // CPUID.7 EBX bit 5
    return hasAvx2;
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
    unsigned int eax = 0u, ebx = 0u, ecx = 0u, edx = 0u;
    if (__get_cpuid_max(0, nullptr) < 7u)
        return false;

    __cpuid(1u, eax, ebx, ecx, edx);
    const bool hasOsxsave = (ecx & (1u << 27u)) != 0u;
    const bool hasAvx = (ecx & (1u << 28u)) != 0u;
    if (!hasOsxsave || !hasAvx)
        return false;

    unsigned int xcr0Lo = 0u, xcr0Hi = 0u;
    __asm__ __volatile__("xgetbv" : "=a"(xcr0Lo), "=d"(xcr0Hi) : "c"(0u));
    if ((xcr0Lo & 0x6u) != 0x6u)
        return false;

    __cpuid_count(7u, 0u, eax, ebx, ecx, edx);
    return (ebx & (1u << 5u)) != 0u; // CPUID.7 EBX bit 5
#else
    return false;
#endif
}

struct GSCpuOptConfig
{
    // New optimizations default OFF so legacy path stays default & trivially revertible.
    bool enableFastPageBitsetQueue = false; // PS2X_CPU_FAST_QUEUE=1
    bool enableAvx2SpanFill = false;        // PS2X_CPU_AVX2=1 AND ProbeCpuAvx2Support()
    uint32_t envRasterParticipants = 0u;    // PS2X_GS_RASTER_THREADS=<N> (0 = auto)
};

inline bool ParseCpuOptBoolEnvOnce(const char *name, bool defaultVal) noexcept
{
    const char *raw = std::getenv(name);
    if (!raw || raw[0] == '\0')
        return defaultVal;
    if (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
        std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0)
        return true;
    if (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0 ||
        std::strcmp(raw, "FALSE") == 0 || std::strcmp(raw, "off") == 0)
        return false;
    return defaultVal;
}

inline uint32_t ParseCpuOptU32EnvOnce(const char *name, uint32_t defaultVal, uint32_t maxVal) noexcept
{
    const char *raw = std::getenv(name);
    if (!raw || raw[0] == '\0')
        return defaultVal;
    char *end = nullptr;
    const unsigned long v = std::strtoul(raw, &end, 10);
    if (end == raw)
        return defaultVal;
    return static_cast<uint32_t>(std::min<unsigned long>(v, maxVal));
}

// Parsed ONCE at Initialize / ReloadConfig (never on Submit/QueuePrimitive hot path).
inline GSCpuOptConfig LoadCpuOptConfigFromEnvOnce() noexcept
{
    GSCpuOptConfig cfg{};
    cfg.enableFastPageBitsetQueue = ParseCpuOptBoolEnvOnce("PS2X_CPU_FAST_QUEUE", false);
    const bool reqAvx2 = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", false);
#if defined(PS2X_COMPILED_WITH_AVX2)
    cfg.enableAvx2SpanFill = reqAvx2 && ProbeCpuAvx2Support();
#else
    (void)reqAvx2;
    cfg.enableAvx2SpanFill = false;
#endif
    cfg.envRasterParticipants = ParseCpuOptU32EnvOnce("PS2X_GS_RASTER_THREADS", 0u, 8u);
    return cfg;
}

// Maps requested participant count to an UMA/2C4T-friendly raster worker count.
// On 2C/4T i3-4170 (hw == 4), defaults to 2 participants to avoid thrashing EE/VIF1/audio.
inline uint32_t ResolveRasterParticipantsCount(uint32_t requested) noexcept
{
    if (requested > 0u)
        return std::clamp<uint32_t>(requested, 1u, 8u);

    const uint32_t hw = std::thread::hardware_concurrency();
    if (hw <= 2u)
        return 1u;
    if (hw <= 4u)
        return 2u;
    return std::clamp<uint32_t>(hw / 2u, 2u, 4u);
}

// Contiguous opaque CT32 horizontal span fill (portable baseline + opt-in AVX2).
// Only called when enableAvx2 is true (which already verified CPUID.7 EBX bit5 + XCR0).
inline void FillCt32Span32(uint32_t *dst, uint32_t count, uint32_t rgba, bool enableAvx2) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (enableAvx2 && count >= 8u)
    {
        const __m256i v = _mm256_set1_epi32(static_cast<int>(rgba));
        for (; i + 8u <= count; i += 8u)
        {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }
#else
    (void)enableAvx2;
#endif
    for (; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

} // namespace ps2x::gs::cpu