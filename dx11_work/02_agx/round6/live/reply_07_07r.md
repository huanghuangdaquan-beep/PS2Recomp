生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 从 BlendLinearRgba8Span32Avx2 处接着输出代码
模型输出:
# ① 续完 D8：AVX2 独立编译单元、CMake 分派与 A/B 口径

## 1. 完整独立编译单元（含 `FillCt32Span32Avx2` 与完整 `BlendLinearRgba8Span32Avx2`）

=== FILE: src/lib/gs/gs_cpu_opt_avx2.cpp ===
```cpp
#include <cstdint>

#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
#include <immintrin.h>
#endif

namespace ps2x::gs::cpu
{

// 独立 /arch:AVX2 (-mavx2) 编译单元：
// 1) 仅当 ProbeCpuAvx2Support() && PS2X_CPU_AVX2!=0 && PS2X_CPU_AVX2_KERNEL=1 全部满足后经函数指针调用。
// 2) 不接触任何 VU/GS 架构状态位（CLIP/VI/Q/R/MAC/STATUS），不支持指令或非 8 对齐尾部直接走标量。
// 3) CMake 强制 SKIP_UNITY_BUILD_INCLUSION TRUE，避免 VEX 指令泄漏进 x86-64-v2 基线 TU。

void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (count >= 8u)
    {
        const __m256i v = _mm256_set1_epi32(static_cast<int>(rgba));
        // 每次写入 8 个 uint32_t（32 字节）；PS2 CT32 8x8 连续块（64 像素）恰好 8 轮无尾部。
        for (; i + 8u <= count; i += 8u)
        {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }
#endif
    for (; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

// 线性 RGBA32 固定因子 Alpha 混合内核（用于 Present 双 CRT 合成或宿主线性帧缓冲混合）：
// 公式与标量对照逐位一致：out_c = (src_c * factor + dst_c * (255 - factor)) / 255
// Alpha 通道：preserveDstAlpha==true 保留 dst[3]，否则取 src[3]（对应 PMODE.AMOD）。
void BlendLinearRgba8Span32Avx2(uint8_t *dstRgba,
                                const uint8_t *srcRgba,
                                uint32_t pixelCount,
                                uint8_t factor,
                                bool preserveDstAlpha) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (pixelCount >= 8u)
    {
        const uint16_t f16 = static_cast<uint16_t>(factor);
        const uint16_t invF16 = static_cast<uint16_t>(255u - factor);
        const __m256i vFactor = _mm256_set1_epi16(static_cast<short>(f16));
        const __m256i vInvFactor = _mm256_set1_epi16(static_cast<short>(invF16));
        const __m256i vOne = _mm256_set1_epi16(1);
        const __m256i vZero = _mm256_setzero_si256();
        // 写回掩码：仅替换每像素第 3 字节（Alpha）为 dst 或 src 原值
        const __m256i vAlphaMask = _mm256_set1_epi32(static_cast<int>(0xFF000000u));

        // 每轮处理 8 像素（32 字节），拆为两个 128-bit lane 的 16-bit 无符号通道运算
        for (; i + 8u <= pixelCount; i += 8u)
        {
            const __m256i src8 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(srcRgba + i * 4u));
            const __m256i dst8 = _mm256_loadu_si256(reinterpret_cast<const __m256i *>(dstRgba + i * 4u));

            // lane 内 8->16 位零扩展，packus 时还原原始像素顺序
            const __m256i srcLo = _mm256_unpacklo_epi8(src8, vZero);
            const __m256i srcHi = _mm256_unpackhi_epi8(src8, vZero);
            const __m256i dstLo = _mm256_unpacklo_epi8(dst8, vZero);
            const __m256i dstHi = _mm256_unpackhi_epi8(dst8, vZero);

            // 最大值 255*255 = 65025，无符号 16-bit 不溢出
            const __m256i sumLo = _mm256_add_epi16(_mm256_mullo_epi16(srcLo, vFactor),
                                                   _mm256_mullo_epi16(dstLo, vInvFactor));
            const __m256i sumHi = _mm256_add_epi16(_mm256_mullo_epi16(srcHi, vFactor),
                                                   _mm256_mullo_epi16(dstHi, vInvFactor));

            // 精确 /255 恒等式：((x + 1 + (x >> 8)) >> 8) 对全部 0 <= x <= 65025 与 x / 255 逐位一致
            const __m256i resLo = _mm256_srli_epi16(
                _mm256_add_epi16(_mm256_add_epi16(sumLo, vOne), _mm256_srli_epi16(sumLo, 8)), 8);
            const __m256i resHi = _mm256_srli_epi16(
                _mm256_add_epi16(_mm256_add_epi16(sumHi, vOne), _mm256_srli_epi16(sumHi, 8)), 8);

            const __m256i blendedRgb = _mm256_packus_epi16(resLo, resHi);
            const __m256i alphaSrc = preserveDstAlpha ? dst8 : src8;
            const __m256i out8 = _mm256_or_si256(_mm256_andnot_si256(vAlphaMask, blendedRgb),
                                                 _mm256_and_si256(vAlphaMask, alphaSrc));
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dstRgba + i * 4u), out8);
        }
    }
#endif
    // 不足 8 像素尾部走标量回退
    const uint32_t f = static_cast<uint32_t>(factor);
    const uint32_t invF = 255u - f;
    for (; i < pixelCount; ++i)
    {
        const uint8_t *s = srcRgba + i * 4u;
        uint8_t *d = dstRgba + i * 4u;
        d[0] = static_cast<uint8_t>((static_cast<uint32_t>(s[0]) * f + static_cast<uint32_t>(d[0]) * invF) / 255u);
        d[1] = static_cast<uint8_t>((static_cast<uint32_t>(s[1]) * f + static_cast<uint32_t>(d[1]) * invF) / 255u);
        d[2] = static_cast<uint8_t>((static_cast<uint32_t>(s[2]) * f + static_cast<uint32_t>(d[2]) * invF) / 255u);
        d[3] = preserveDstAlpha ? d[3] : s[3];
    }
}

} // namespace ps2x::gs::cpu
```
=== END FILE ===

## 2. 标量对照实现、配置门控与函数指针分派表（完整替换文件）

=== FILE: src/lib/gs/gs_cpu_opt_helpers.h ===
```h
#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <thread>

#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
#include <intrin.h>
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
#include <cpuid.h>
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
// 校验 OSXSAVE + AVX + XCR0(XMM/YMM=0x6) + CPUID.7(0).EBX bit 5 (AVX2)。
inline bool ProbeCpuAvx2Support() noexcept
{
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
    int cpuInfo[4] = {0, 0, 0, 0};
    __cpuid(cpuInfo, 0);
    if (cpuInfo[0] < 7)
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
    return (cpuInfo[1] & (1 << 5)) != 0; // CPUID.7 EBX bit 5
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

// 函数指针签名（基线 TU 仅持有函数指针，绝不编入 AVX2 intrinsic）
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
using BlendLinearRgba8Span32Fn = void (*)(uint8_t *dstRgba,
                                          const uint8_t *srcRgba,
                                          uint32_t pixelCount,
                                          uint8_t factor,
                                          bool preserveDstAlpha) noexcept;

// 标量对照实现（常驻基线 x86-64-v2 TU）
inline void FillCt32Span32Scalar(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    for (uint32_t i = 0u; i < count; ++i)
        dst[i] = rgba;
}

inline void BlendLinearRgba8Span32Scalar(uint8_t *dstRgba,
                                         const uint8_t *srcRgba,
                                         uint32_t pixelCount,
                                         uint8_t factor,
                                         bool preserveDstAlpha) noexcept
{
    const uint32_t f = static_cast<uint32_t>(factor);
    const uint32_t invF = 255u - f;
    for (uint32_t i = 0u; i < pixelCount; ++i)
    {
        const uint8_t *s = srcRgba + i * 4u;
        uint8_t *d = dstRgba + i * 4u;
        d[0] = static_cast<uint8_t>((static_cast<uint32_t>(s[0]) * f + static_cast<uint32_t>(d[0]) * invF) / 255u);
        d[1] = static_cast<uint8_t>((static_cast<uint32_t>(s[1]) * f + static_cast<uint32_t>(d[1]) * invF) / 255u);
        d[2] = static_cast<uint8_t>((static_cast<uint32_t>(s[2]) * f + static_cast<uint32_t>(d[2]) * invF) / 255u);
        d[3] = preserveDstAlpha ? d[3] : s[3];
    }
}

#if defined(PS2X_HAS_AVX2_TU)
// 定义在独立编译单元 src/lib/gs/gs_cpu_opt_avx2.cpp（per-file /arch:AVX2 或 -mavx2）
void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
void BlendLinearRgba8Span32Avx2(uint8_t *dstRgba,
                                const uint8_t *srcRgba,
                                uint32_t pixelCount,
                                uint8_t factor,
                                bool preserveDstAlpha) noexcept;
#endif

// 运行时分派表：默认全部指向标量回退
struct GSCpuAvx2KernelTable
{
    bool usingAvx2 = false;
    FillCt32Span32Fn fillCt32Span32 = &FillCt32Span32Scalar;
    BlendLinearRgba8Span32Fn blendLinearRgba8Span32 = &BlendLinearRgba8Span32Scalar;
};

struct GSCpuOptConfig
{
    bool enableFastPageBitsetQueue = false; // PS2X_CPU_FAST_QUEUE=1（默认 0）
    bool enableAvx2Master = true;           // PS2X_CPU_AVX2=0 强制总闸关闭（默认 1，与 gs_cpu_backend.cpp:1875 一致）
    bool enableAvx2Kernel = false;          // PS2X_CPU_AVX2_KERNEL=1 显式开启新内核（默认 0）
    bool enableAvx2SpanFill = false;        // 最终生效 = enableAvx2Master && enableAvx2Kernel && ProbeCpuAvx2Support()
    uint32_t envRasterParticipants = 0u;    // PS2X_GS_RASTER_THREADS=<N>（0=auto）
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

// 仅在 InitializeNow / ReloadConfig 调用一次（热路径禁读 env）
inline GSCpuOptConfig LoadCpuOptConfigFromEnvOnce() noexcept
{
    GSCpuOptConfig cfg{};
    cfg.enableFastPageBitsetQueue = ParseCpuOptBoolEnvOnce("PS2X_CPU_FAST_QUEUE", false);
    cfg.enableAvx2Master = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true);
    cfg.enableAvx2Kernel = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2_KERNEL", false);
#if defined(PS2X_HAS_AVX2_TU)
    cfg.enableAvx2SpanFill = cfg.enableAvx2Master && cfg.enableAvx2Kernel && ProbeCpuAvx2Support();
#else
    cfg.enableAvx2SpanFill = false;
#endif
    cfg.envRasterParticipants = ParseCpuOptU32EnvOnce("PS2X_GS_RASTER_THREADS", 0u, 8u);
    return cfg;
}

inline GSCpuAvx2KernelTable ResolveCpuAvx2KernelTable(bool enableAvx2) noexcept
{
    GSCpuAvx2KernelTable tbl{};
#if defined(PS2X_HAS_AVX2_TU)
    if (enableAvx2)
    {
        tbl.usingAvx2 = true;
        tbl.fillCt32Span32 = &FillCt32Span32Avx2;
        tbl.blendLinearRgba8Span32 = &BlendLinearRgba8Span32Avx2;
    }
#else
    (void)enableAvx2;
#endif
    return tbl;
}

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

inline void FillCt32Span32(uint32_t *dst, uint32_t count, uint32_t rgba, bool enableAvx2) noexcept
{
    ResolveCpuAvx2KernelTable(enableAvx2).fillCt32Span32(dst, count, rgba);
}

} // namespace ps2x::gs::cpu
```
=== END FILE ===

## 3. CMake 单文件编译选项片段

- **落点**：`ps2xRuntime/CMakeLists.txt`，插入在 `add_library(ps2_runtime STATIC ...)` 定义之后、`option(PS2X_ENABLE_DX11 ...)` 之前（与 `ReleaseMode.cmake` 兼容，不修改 target/全局架构标志，禁止 `-march=native` 与全局 `/arch:AVX2`）：

```cmake
# R6-D8: 独立 AVX2 编译单元，仅对 gs_cpu_opt_avx2.cpp 启用 AVX2，其余全部 TU 维持 x86-64-v2 基线。
if(NOT PS2X_IS_VITA AND NOT PS2X_IS_ANDROID AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|i[3-6]86|x86)$")
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/gs_cpu_opt_avx2.cpp
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_HAS_AVX2_TU=1)
    if(MSVC)
        # 覆盖 MSVC 与 clang-cl；仅追加单文件 COMPILE_OPTIONS，不覆盖 ReleaseMode.cmake 目标级选项
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            SKIP_UNITY_BUILD_INCLUSION TRUE
            COMPILE_DEFINITIONS "PS2X_COMPILED_WITH_AVX2=1"
            COMPILE_OPTIONS "/arch:AVX2"
        )
    else()
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            SKIP_UNITY_BUILD_INCLUSION TRUE
            COMPILE_DEFINITIONS "PS2X_COMPILED_WITH_AVX2=1"
            COMPILE_OPTIONS "-mavx2"
        )
    endif()
endif()
```

## 4. `gs_cpu_backend.{h,cpp}` 分派点与边界说明

- **落点 1**：`ps2xRuntime/include/runtime/gs/gs_cpu_backend.h`
  - 前向声明区新增函数指针别名 `FillCt32Span32Fn`、`BlendLinearRgba8Span32Fn`；类尾成员区替换 `bool m_cpuAvx2 = false;` 为：
```h
    bool m_cpuAvx2 = false;
    ps2x::gs::cpu::FillCt32Span32Fn m_fillCt32Span32 = nullptr;
    ps2x::gs::cpu::BlendLinearRgba8Span32Fn m_blendLinearRgba8Span32 = nullptr;
```
- **落点 2**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp:1875-1877`（`GSCpuBackend::InitializeNow` 探针初始化处替换）：
```cpp
    // 一次性解析 env 并绑定函数指针分派表：
    // 必须同时满足 PS2X_CPU_AVX2!=0（默认 1）、PS2X_CPU_AVX2_KERNEL=1（默认 0）与 CPUID.7 EBX bit5 + XCR0。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    const ps2x::gs::cpu::GSCpuAvx2KernelTable kernels =
        ps2x::gs::cpu::ResolveCpuAvx2KernelTable(optCfg.enableAvx2SpanFill);
    m_cpuAvx2 = kernels.usingAvx2;
    m_fillCt32Span32 = kernels.fillCt32Span32;
    m_blendLinearRgba8Span32 = kernels.blendLinearRgba8Span32;
```
- **落点 3**：`ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp` — `GSCpuBackend::ClearFramebufferNow`（替换 `clearRows` lambda）：
```cpp
    const bool fastCt32BlockFill = (context.frame.psm == GS_PSM_CT32 && mask == 0u);
    const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        if (fastCt32BlockFill)
        {
            // PS2 PSMCT32 每个 8x8 像素块（64 uint32_t = 256B）在 VRAM 内严格连续；
            // 对齐块经函数指针走 AVX2/标量 64-word 填充，非 8 对齐边缘回退标量。
            const uint32_t alignedX0 = (x0 + 7u) & ~7u;
            const uint32_t alignedX1 = (x1 + 1u) & ~7u;
            uint32_t y = first;
            while (y <= last)
            {
                if ((y & 7u) == 0u && y + 7u <= last && alignedX0 < alignedX1)
                {
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = x0; x < alignedX0; ++x)
                            write(m_vram, fbp, fbw, x, row, source);

                    for (uint32_t bx = alignedX0; bx < alignedX1; bx += 8u)
                    {
                        const uint32_t off = GSMem::TargetOffset<GSMem::PSM_CT32>(fbp, fbw, bx, y);
                        if (off + 256u <= m_vramSize)
                            fillSpanFn(reinterpret_cast<uint