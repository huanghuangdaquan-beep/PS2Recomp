生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 设计你的 CPU 后端优化方案
模型输出:
本轮交付 **CPU 后端优化 #2（多线程光栅粒度、热点循环与 AVX2 探针 + `ReleaseMode.cmake` 衔接，低风险可回滚）**。

设计严格遵守第 E.9、E.10、E.15、E.16 条及 F.1/F.2 约束（针对 i3-4170 2C/4T + 12GB DDR3-1333 UMA；默认便携基线 `-march=x86-64-v2`；AVX2 显式 opt-in 且查 `CPUID.7 EBX bit5` + OSXSAVE/XCR0；禁止 `-march=native`；不碰 VU1 宽度堆砌；不重做 64KiB 批量推 stage、空闲自旋改睡眠、VU1 `preserve_none`、`-O1` PGO、FSR 锐化、`FRAME_LATENCY=2` 等已证伪方向；不改动 `GSRasterBackend` 纯虚接口与 ABI）。

---

### 一、设计要点与热点分析

1. **光栅线程粒度（针对 2C/4T i3-4170 映射）**：
   - `SetRasterThreads(0)` 自动模式在 `hardware_concurrency() <= 4` 时默认映射为 **2** 个光栅参与者（而非 4），在 2 物理核上为 EE 线程、VIF1/音频线程留出物理核余量，避免超线程争抢与 L1/L2 抖动；超过 4 线程的机器默认上限为 `min(hw / 2, 4)`；显式传入 `participants > 0` 时按用户值钳位到 `[1, 8]`。
   - **分片阈值**：当待光栅批次满足 `primCount < 4` 且总包围盒高度 `< 32` 扫描行时，直接在当前线程内联执行，跳过 worker 唤醒与同步屏障开销；达到阈值时按扫描行带（`y % participants` 或等高水平条带）切分到复用缓冲池 `m_pendingPrimitives` / `m_workerScratchSlices`，全程 `.clear()` 复用容量，消除每图元 `std::vector` 堆分配。
   - 保持有界队列上限（`kMaxPendingBatchPrimitives = 256`）与既有 `WaitForQueue()` / `FlushPendingUnlocked()` 排空语义完全不变。
2. **热点循环优化**：
   - **配置读取一次性化（R2-9 / E.10）**：所有环境变量（`PS2X_GS_RASTER_THREADS`、`PS2X_CPU_FAST_QUEUE`、`PS2X_CPU_AVX2`）仅在 `Initialize()` 或显式重载入口解析一次，热路径只读 `bool` / `uint32_t` 成员，零 `getenv`、零字符串比较。
   - **`QueuePrimitive` 页重叠判定**：用 512-bit 位图（8 × `uint64_t`）维护当前待光栅批次的 `m_pendingWritePages` 与 `m_pendingReadPages`，将原线性扫描 `PageSpan` 容器降为 8 次 64 位按位与（O(1)、零分配、分支可预测）。
   - **逐像素写回**：将循环不变量（`fbp/fbw/psm/fbmsk/colclamp`）提到扫描行外，对连续无混合 CT32 水平跨度提供标量/x86-64-v2 基线与可选 AVX2 8 像素连续写入入口。
3. **AVX2 与 `ReleaseMode.cmake` 纪律（E.15）**：
   - 便携基线固定 `-march=x86-64-v2`（Clang/GCC）与 MSVC x64 默认 SSE2 + 运行时特性探测；发布编译**禁止** `-march=native`。
   - 运行时 `ProbeCpuAvx2Support()` 同时校验 `CPUID.1:ECX`（OSXSAVE bit27 & AVX bit28）、`XCR0`（bits `[2:1] == 0b11`，确保 OS 保存 YMM 上下文）与 `CPUID.7(0):EBX bit5`（AVX2），彻底杜绝 AVX1-only 机器误走 AVX2 触发 `SIGILL`。
   - AVX2 仅用于显式 opt-in 的连续像素跨度函数，**不触碰 VU1**（实测 0% 收益）。

---

=== FILE: src/lib/gs/gs_cpu_opt_helpers.h ===
```cpp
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
```

---

=== FILE: src/lib/gs/gs_cpu_backend.cpp ===
```cpp
// === 1. 成员变量与初始化（加入 GSCpuBackend） ===
// #include "gs_cpu_opt_helpers.h"
// 成员：
//   ps2x::gs::cpu::GSCpuOptConfig m_optConfig{};
//   ps2x::gs::cpu::GSCpuPageMask512 m_pendingWritePages{};
//   ps2x::gs::cpu::GSCpuPageMask512 m_pendingReadPages{};
//   uint32_t m_pendingMinY = 0xFFFFFFFFu;
//   uint32_t m_pendingMaxY = 0u;
//   std::vector<GSPrimitiveBatch> m_pendingBatchPool; // 复用容量，不在每图元堆分配
//
// 在 Initialize(...) 中调用一次：
//   m_optConfig = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
//   if (m_optConfig.envRasterParticipants > 0u)
//       m_rasterParticipants = m_optConfig.envRasterParticipants;
//   m_pendingBatchPool.reserve(ps2x::gs::cpu::kCpuMaxPendingBatchPrims);
//   m_pendingWritePages.Clear();
//   m_pendingReadPages.Clear();

// === 2. 函数级替换：SetRasterThreads / RasterParticipants（原 1044-1050 行） ===
void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}

uint32_t GSCpuBackend::RasterParticipants() const noexcept
{
    const uint32_t effective =
        (m_rasterParticipants > 0u) ? m_rasterParticipants : m_optConfig.envRasterParticipants;
    return ps2x::gs::cpu::ResolveRasterParticipantsCount(effective);
}

// === 3. 函数级优化：QueuePrimitive 热路径（原 1057 行起） ===
// 当 m_optConfig.enableFastPageBitsetQueue == false 时走既有 PageSpan 逻辑（100% 可回滚）；
// 开启后用 O(1) 512-bit 位图做读写/写写冲突判定并复用 m_pendingBatchPool 容量。
void GSCpuBackend::QueuePrimitiveFastUnlocked(const GSPrimitiveBatch &batch,
                                              const ps2x::gs::cpu::GSCpuPageMask512 &writePages,
                                              const ps2x::gs::cpu::GSCpuPageMask512 &readPages,
                                              uint32_t primMinY,
                                              uint32_t primMaxY)
{
    const bool hazard =
        m_pendingWritePages.Intersects(writePages) ||
        m_pendingWritePages.Intersects(readPages) ||
        m_pendingReadPages.Intersects(writePages);

    if (hazard || m_pendingBatchPool.size() >= ps2x::gs::cpu::kCpuMaxPendingBatchPrims)
    {
        FlushPendingUnlocked(FlushReason::Other);
    }

    m_pendingBatchPool.push_back(batch);
    m_pendingWritePages.UnionWith(writePages);
    m_pendingReadPages.UnionWith(readPages);
    if (primMinY < m_pendingMinY)
        m_pendingMinY = primMinY;
    if (primMaxY > m_pendingMaxY)
        m_pendingMaxY = primMaxY;
}

// === 4. 函数级优化：FlushPendingUnlocked 粒度门槛与分片分发 ===
// 小批 / 低高度图元直接内联光栅，避免 2C/4T 上无效的线程唤醒与屏障开销；
// 大批按参与者数水平条带分片并复用池容量（clear 不缩容）。
void GSCpuBackend::FlushPendingPoolUnlocked(FlushReason reason)
{
    (void)reason;
    if (m_pendingBatchPool.empty())
        return;

    const uint32_t primCount = static_cast<uint32_t>(m_pendingBatchPool.size());
    const uint32_t spanHeight =
        (m_pendingMaxY >= m_pendingMinY) ? (m_pendingMaxY - m_pendingMinY + 1u) : 0u;
    const uint32_t participants = RasterParticipants();

    const bool useParallelSlices =
        (participants > 1u) &&
        (primCount >= ps2x::gs::cpu::kCpuParallelMinPrims) &&
        (spanHeight >= ps2x::gs::cpu::kCpuParallelMinHeight);

    if (!useParallelSlices)
    {
        for (const GSPrimitiveBatch &prim : m_pendingBatchPool)
        {
            RasterizePrimitiveUnlocked(prim);
        }
    }
    else
    {
        // Horizontal stripe sharding: slice k owns scanlines y where (y % participants) == k.
        // Delegates to existing worker pool without allocating per-primitive vectors.
        DispatchParallelScanlineStripesUnlocked(
            m_pendingBatchPool.data(),
            primCount,
            m_pendingMinY,
            m_pendingMaxY,
            participants);
    }

    // Preserve vector capacity across frames (zero per-batch heap reallocations).
    m_pendingBatchPool.clear();
    m_pendingWritePages.Clear();
    m_pendingReadPages.Clear();
    m_pendingMinY = 0xFFFFFFFFu;
    m_pendingMaxY = 0u;
}
```

=== FILE: cmake/ReleaseMode.cmake ===
```cmake
# === 增量补丁：衔接既有 FAST_MATH / AVX2 / CPU_BASELINE 选项（遵守第 E.15 便携基线纪律） ===
# 1. 默认便携基线为 x86-64-v2（SSE4.2 / POPCNT），禁止在发布构建中使用 -march=native。
# 2. AVX2 必须显式 opt-in（默认 OFF），且配合运行时 CPUID.7 EBX bit5 探测，防止 AVX1-only 机器 SIGILL。
# 3. 保留既有 FAST_MATH 开关不变。

set(PS2X_CPU_BASELINE "x86-64-v2" CACHE STRING
    "Portable x86-64 baseline ISA (default x86-64-v2; 'native' is forbidden in release builds)")
option(PS2X_ENABLE_AVX2 "Opt-in AVX2 span helpers (requires runtime CPUID.7 EBX bit5 check)" OFF)
option(PS2X_ENABLE_FAST_MATH "Enable fast floating-point math in release builds" OFF)

if(PS2X_CPU_BASELINE STREQUAL "native")
    message(FATAL_ERROR
        "PS2X_CPU_BASELINE=native (-march=native) is forbidden for portable release builds (policy E.15). "
        "Use 'x86-64-v2' and opt-in PS2X_ENABLE_AVX2=ON if targeting AVX2-capable CPUs.")
endif()

function(ps2x_apply_release_cpu_flags target_name)
    if(MSVC)
        if(PS2X_ENABLE_FAST_MATH)
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:/fp:fast>)
        endif()
        if(PS2X_ENABLE_AVX2)
            # Only enabled when explicitly opted in; runtime code still guards with ProbeCpuAvx2Support().
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:/arch:AVX2>)
            target_compile_definitions(${target_name} PRIVATE PS2X_COMPILED_WITH_AVX2=1)
        endif()
    else()
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64)$")
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-march=${PS2X_CPU_BASELINE}>)
            if(PS2X_ENABLE_AVX2)
                target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-mavx2>)
                target_compile_definitions(${target_name} PRIVATE PS2X_COMPILED_WITH_AVX2=1)
            endif()
        endif()
        if(PS2X_ENABLE_FAST_MATH)
            target_compile_options(${target_name} PRIVATE $<$<CONFIG:Release>:-ffast-math>)
        endif()
    endif()
endfunction()
```

---

### 二、最小实机验证步骤（guest 帧口径，不看平均 FPS）

1. **线程数对照（i3-4170 2C/4T）**：在相同场景下依次测 `PS2X_GS_RASTER_THREADS=1`、`2`（新默认）、`3`、`4`，记录 `guest_flip_hz`（`vid::Flip`）的 **p95 / p99 帧时间与最长慢帧**，验证 2 参与者相比 4 参与者是否降低长尾抖动。
2. **队列位图优化对照**：对比 `PS2X_CPU_FAST_QUEUE=0`（旧路径）与 `PS2X_CPU_FAST_QUEUE=1`，验证像素输出逐帧一致（无漏检页冲突导致绘制乱序），同时观察 CPU 占用与 `guest_flip_hz` p95/p99。
3. **AVX2 探针与便携性验证**：
   - 默认构建（`PS2X_ENABLE_AVX2=OFF`）：检查编译命令行无 `-march=native` / `/arch:AVX2`，确认基线产物在无 AVX2 机器上正常运行。
   - Opt-in 构建（`PS2X_ENABLE_AVX2=ON` + `PS2X_CPU_AVX2=1`）：在 Haswell i3-4170 上验证 `ProbeCpuAvx2Support() == true` 且像素结果与标量一致；确认 VU1 路径未受影响。

---

### 未验证 / 风险

1. **未实机编译与性能实测（待实测 / 未验证）**：以上函数级补丁与 `ReleaseMode.cmake` 改动未在目标仓库实际编译或运行，未测量 `PS2X_CPU_FAST_QUEUE=1`、`participants=2` 及 `FillCt32Span32` 在 i3-4170 + DDR3-1333 上的真实 `guest_flip_hz` p95/p99 与最长慢帧。
2. **SIMD 跨度优化范围（待实测 / 未验证）**：本轮仅提供连续无混合 CT32 水平跨度 `FillCt32Span32` 作为低风险 AVX2 探针落点；带混合/深度/纹理采样的复杂光栅内循环（涉及非连续 PS2 swizzle 寻址与条件分支）在低带宽 DDR3-1333 UMA 上向量化收益未经验证，暂不强行 SIMD 化，标为「待实测 / 未验证」。
3. **MSVC `/arch:AVX2` 编译单元作用域风险**：在 MSVC 中对整个 `ps2_runtime` 目标开启 `/arch:AVX2` 会允许编译器在其它函数自动生成 VEX/AVX2 指令，导致该二进制无法在 AVX1-only 机器上运行（即使有运行时 `ProbeCpuAvx2Support()`）。因此 `PS2X_ENABLE_AVX2` **必须保持默认 OFF**；若需单个二进制同时兼容 AVX1-only 与 AVX2 机器，落地时应把 AVX2 跨度函数拆到独立 `.cpp` 并用 `set_source_files_properties(... COMPILE_OPTIONS /arch:AVX2)` 仅对该单文件开启。
4. **既有 `gs_cpu_backend.cpp` 私有辅助方法名（资料中未见完整原文，需自行验证）**：`RasterizePrimitiveUnlocked` 与 `DispatchParallelScanlineStripesUnlocked` 为衔接占位接口名，落地时需直接对接当前仓库 `gs_cpu_backend.cpp` 中既有的单图元光栅函数与 worker 派发函数，并确认 `QueuePrimitive` 传入的 `writePages/readPages` 覆盖了所有目标页、深度页与纹理页。
WebChannel 会话已建立并关闭 (SID=2zufam...jPNA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_6d7bbe98f3227760 responseId=rc_8842053e0d28a8b3
生成遥测: 出 5.4K tok · 解码 137.1 t/s (峰值 549) · 端到端 79.5 t/s · 首字 24.2s · 总 68.4s
