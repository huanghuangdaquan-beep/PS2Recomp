#include <cstdint>

#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
#include <immintrin.h>
#endif

namespace ps2x::gs::cpu
{

// 独立 /arch:AVX2 (-mavx2) 编译单元：仅在运行时 ProbeCpuAvx2Support() 通过后经函数指针调用。
// 禁止将此文件合入 unity build，避免 VEX 指令污染基线 x86-64-v2 代码。
void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (count >= 8u)
    {
        const __m256i v = _mm256_set1_epi32(static_cast<int>(rgba));
        // 每次写入 8 个 uint32_t（32 字节），对 8x8 CT32 块（64 像素）恰好 8 次循环无尾部。
        for (; i + 8u <= count; i += 8u)
        {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }
#endif
    // 非 8 对齐尾部回退标量，确保任意 count 行为与标量实现逐像素一致。
    for (; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

} // namespace ps2x::gs::cpu
```
=== END FILE ===

#### 2. `ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h`（函数级补丁：替换 `LoadCpuOptConfigFromEnvOnce` 与 `FillCt32Span32`，新增函数指针分派）
- **落点**：替换 `gs_cpu_opt_helpers.h` 末尾 `LoadCpuOptConfigFromEnvOnce` 至文件尾：
```h
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;

// 标量基线实现（留在主编译单元，纯 x86-64-v2 / 跨架构安全）。
inline void FillCt32Span32Scalar(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    for (uint32_t i = 0u; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

#if defined(PS2X_HAS_AVX2_TU)
// 定义在独立编译单元 gs_cpu_opt_avx2.cpp 中（仅该文件带 /arch:AVX2 或 -mavx2）。
void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
#endif

// Parsed ONCE at Initialize / ReloadConfig (never on Submit/QueuePrimitive hot path).
inline GSCpuOptConfig LoadCpuOptConfigFromEnvOnce() noexcept
{
    GSCpuOptConfig cfg{};
    cfg.enableFastPageBitsetQueue = ParseCpuOptBoolEnvOnce("PS2X_CPU_FAST_QUEUE", false);
    // 默认 0（保守基线）；PS2X_CPU_AVX2=1 且硬件/OS 探针通过才启用 AVX2 分派。
    const bool reqAvx2 = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", false);
#if defined(PS2X_HAS_AVX2_TU)
    cfg.enableAvx2SpanFill = reqAvx2 && ProbeCpuAvx2Support();
#else
    (void)reqAvx2;
    cfg.enableAvx2SpanFill = false;
#endif
    cfg.envRasterParticipants = ParseCpuOptU32EnvOnce("PS2X_GS_RASTER_THREADS", 0u, 8u);
    return cfg;
}

inline FillCt32Span32Fn ResolveFillCt32Span32Fn(bool enableAvx2) noexcept
{
#if defined(PS2X_HAS_AVX2_TU)
    if (enableAvx2)
        return &FillCt32Span32Avx2;
#else
    (void)enableAvx2;
#endif
    return &FillCt32Span32Scalar;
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

// 兼容旧签名：内部经函数指针分派到独立 AVX2 TU 或标量实现。
inline void FillCt32Span32(uint32_t *dst, uint32_t count, uint32_t rgba, bool enableAvx2) noexcept
{
    ResolveFillCt32Span32Fn(enableAvx2)(dst, count, rgba);
}

} // namespace ps2x::gs::cpu
```

#### 3. `ps2xRuntime/CMakeLists.txt`（插入位置：`add_library(ps2_runtime STATIC ...)` 之后、`option(PS2X_ENABLE_DX11 ...)` 之前）
```cmake
# 独立 AVX2 编译单元：仅对 gs_cpu_opt_avx2.cpp 启用 AVX2 指令集，禁止全局 /arch:AVX2 或 -march=native。
if(NOT PS2X_IS_VITA AND NOT PS2X_IS_ANDROID AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|i[3-6]86|x86)$")
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/gs_cpu_opt_avx2.cpp
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_HAS_AVX2_TU=1)
    if(MSVC)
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

#### 4. `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（两处落点）
- **落点 1**：`GSCpuBackend::InitializeNow`（完整替换）：
```cpp
void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    if (vram && vramSize < GSMem::MEMORY_SIZE)
        throw std::invalid_argument("GS CPU backend requires at least 4 MiB of VRAM");

    std::lock_guard<std::mutex> lock(m_mutex);
    // A new VRAM binding makes queued primitives meaningless; nothing may still refer to the old memory.
    WaitInFlightUnlocked();
    ClearPendingUnlocked();
    m_vram = vram;
    m_vramSize = vramSize;
    // 统一从 LoadCpuOptConfigFromEnvOnce 解析（PS2X_CPU_AVX2 默认 0，命中 CPUID.7 EBX bit5 + XCR0 才挂 AVX2）。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    m_cpuAvx2 = optCfg.enableAvx2SpanFill;
    m_fillCt32Span32 = ps2x::gs::cpu::ResolveFillCt32Span32Fn(m_cpuAvx2);
    ResetUnlocked();
}
```
- **落点 2**：`GSCpuBackend::ClearFramebufferNow` 中 `clearRows` lambda（替换原 `auto clearRows = ...` 块）：
```cpp
    const bool fastCt32BlockFill = (context.frame.psm == GS_PSM_CT32 && mask == 0u);
    const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        if (fastCt32BlockFill)
        {
            // PSMCT32 每个 8x8 像素块（64 uint32_t = 256B）在 VRAM 中严格连续，
            // 对齐的整块直接走 AVX2/标量 64-word span 填充，非 8 对齐边缘走标量兜底。
            const uint32_t alignedX0 = (x0 + 7u) & ~7u;
            const uint32_t alignedX1 = (x1 + 1u) & ~7u; // 开区间上界
            uint32_t y = first;
            while (y <= last)
            {
                if ((y & 7u) == 0u && y + 7u <= last && alignedX0 < alignedX1)
                {
                    // 左侧非对齐列
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = x0; x < alignedX0; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    // 中间完整 8x8 块（每块 64 个连续 uint32_t）
                    for (uint32_t bx = alignedX0; bx < alignedX1; bx += 8u)
                    {
                        const uint32_t off = GSMem::TargetOffset<GSMem::PSM_CT32>(fbp, fbw, bx, y);
                        if (off + 256u <= m_vramSize)
                            fillSpanFn(reinterpret_cast<uint32_t *>(m_vram + off), 64u, source);
                        else
                            for (uint32_t row = y; row < y + 8u; ++row)
                                for (uint32_t x = bx; x < bx + 8u; ++x)
                                    write(m_vram, fbp, fbw, x, row, source);
                    }
                    // 右侧非对齐列
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = alignedX1; x <= x1; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    y += 8u;
                }
                else
                {
                    for (uint32_t x = x0; x <= x1; ++x)
                        write(m_vram, fbp, fbw, x, y, source);
                    ++y;
                }
            }
            return;
        }

        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
```

### 验证方式
1. **指令集隔离验证**：Windows MSVC 编译后用 `dumpbin /disasm gs_cpu_backend.obj | findstr /i "vpbroadcastd vmovdqu"` 确认主编译单元零 AVX2 VEX 指令；对 `gs_cpu_opt_avx2.obj` 确认存在 `vpbroadcastd` + `vmovdqu ymmword ptr`。
2. **等价性单测**：对 `ClearFramebufferNow` 在 `x0/x1/y0/y1` 覆盖对齐（`0..639 × 0..447`）与非对齐（`3..637 × 5..445`、宽度 `< 8`、高度 `< 8`），比较 `PS2X_CPU_AVX2=0` 与 `PS2X_CPU_AVX2=1` 后整块 4 MiB VRAM `memcmp == 0`。
3. **尾部对齐单测**：对 `FillCt32Span32Avx2` 测 `count = 0, 1, 7, 8, 9, 15, 16, 63, 64, 65`，并在前后各加 16 字节哨兵（canary）确认无越界写。

### 未验证风险
- **非 8 对齐尾部**：`FillCt32Span32Avx2` 尾部走标量循环，性能在 `count < 8` 时退化为标量；`ClearFramebufferNow` 已把非对齐边缘单独分流。
- **非 CT32 span**：CT24（保留高字节）与 CT16/CT16S（16-bit）不走 `FillCt32Span32`，仍走原标量路径，不会破坏上字节或像素格式。
- **跨块/低位偏移假设**：`ClearFramebufferNow` 的 8×8 连续块填充依赖 `GSMem::TargetOffset<PSM_CT32>(fbp, fbw, bx, y)` 在 `(bx & 7)==0 && (y & 7)==0` 时返回块内字节偏移 0 且整块 256B 连续；若未来修改 `ps2_gs_psmct32.h` 布局，上述 4 MiB `memcmp` 单测会立即捕获。

---

## (c) `UploadFrame` 残影回归用例与漏项

> 注：本次提问未附 `ps2xRuntime/src/lib/ps2_runtime.cpp` 原文，以下漏项分析与函数级补丁严格基于题面给出的静态状态与分支口径（`s_lastWidth/s_lastHeight/s_hasUploadedFrame` `:387-389`、`s_scratch` `:390`、`s_uploadBuffer` `:391`、`s_uploadBufferZeroed` `:538`、`directUpload` `:540-542`、`UpdateTexture` `:547`、非直传行拷贝 `:557-585`），落地时请对照本地 `:535-590` 行号微调变量名。

### 裁决要点（现有口径 4 处漏项）
1. **`s_uploadBufferZeroed` 漏翻 `false`（收缩残影）**：若 `s_uploadBufferZeroed` 仅在首次分配后置 `true`，当帧尺寸从**宽/高收缩**（如 `640×448 → 512×448` 或 `640×448 → 640×224`）时，`s_uploadBuffer` 的右侧 `[width, s_uploadDirtyW)` 与底部 `[height, s_uploadDirtyH)` 仍残留上一帧像素；即使绘制裁剪了 `sourceRect`，raylib 双线性过滤采样边界 texel 也会产生 1px 彩色残影边。
2. **直传与非直传交错时 `s_lastWidth/Height` 掩盖 `s_uploadBuffer` 真实脏区**：帧 1 为 `640×448`（写 `s_uploadBuffer`）→ 帧 2 为 `640×512`（走 `directUpload`，未碰 `s_uploadBuffer`，把 `s_lastHeight` 改成 `512`）→ 帧 3 为 `512×448`（走 `s_uploadBuffer`）：必须单独记录 `s_uploadBuffer` 自身的高水位 `s_uploadDirtyW / s_uploadDirtyH`，不能只看 `s_lastWidth / s_lastHeight`。
3. **`s_scratch` 尺寸/步幅不一致与越界读**：`directUpload` 若只检查 `s_scratch.size() >= FB_WIDTH * FB_HEIGHT * 4`，而未校验 `srcStrideBytes == FB_WIDTH * 4`（或某后端返回紧凑打包行），直传会错行撕裂；非直传行拷贝若未校验 `srcOffset + copyRowBytes <= s_scratch.size()`，在 `s_scratch` 截断时会越界读。
4. **帧源切换（`preferredSource` / `contextFrames`）与 Alpha 通道残留**：帧源切换常伴随宽高/步幅/Alpha 口径变化（PS2 GS Alpha 范围 `0x00..0x80`，未归一化直接交给 raylib alpha 混合会透出底色残影）；帧源切换或尺寸收缩时必须把 `s_uploadBufferZeroed` 翻回 `false`（或精确清零收缩边距），并在 `preserveAlpha == false` 时确保有效区 alpha = `0xFF`。

### 必测回归用例矩阵

| 用例 | 输入序列 | 期望 `s_uploadBufferZeroed` / 缓冲行为 |
|---|---|---|
| **1. 满宽高 → 窄帧** | `640×512`（direct）→ `512×448`（non-direct） | 帧 1 直传 `s_scratch`；帧 2 行拷贝 `0..447` 的前 512 像素，且 `[512..639]` 右边与 `[448..511]` 底边必须全 0（无帧 1 残留） |
| **2. 窄帧 → 满宽高** | `512×448`（non-direct）→ `640×512`（direct） | 帧 2 满足直传条件直接 `UpdateTexture(tex, s_scratch.data())`，覆盖 GPU 纹理全区；`s_uploadDirtyW/H` 保留 `512/448` 不被误清 |
| **3. 窄帧 → 更窄帧（双向收缩）** | `640×448` → `512×224`（均 non-direct） | 检测到 `width < s_uploadDirtyW || height < s_uploadDirtyH`，`s_uploadBufferZeroed` 翻回 `false` 并清零 `[512..639]×[0..447]` 与 `[0..639]×[224..447]` |
| **4. 帧源轮换（preferredSource / contextFrames）** | 源 A（`fbp=0, 640×448`）→ 源 B（`fbp=150, 512×448`）→ 源 A | 每次 `(sourceFbp, usedPreferred)` 切换触发 `s_uploadBufferZeroed = false`，保证旧源像素不残留于边距或缓存 |
| **5. 非满高（640×448 / 640×224）** | `height < FB_HEIGHT`，`width == FB_WIDTH` | `directUpload` 必须为 `false`（因 `height != FB_HEIGHT`），底边 `[height..FB_HEIGHT-1]` 全 0 |
| **6. `s_scratch` 尺寸不足 / 步幅不匹配** | `s_scratch.size() < FB_WIDTH*FB_HEIGHT*4` 或行不足 | `directUpload` 必须为 `false`；行拷贝按 `std::min` 钳制安全行/列，未覆盖区域清零，禁止越界读 |
| **7. Alpha 通道** | 有效区像素含 `a=0x00 / 0x80`，边距全 0 | `preserveAlpha=false` 时有效区上传前保证 `a=0xFF`（不透底残影），边距保持 `RGBA=(0,0,0,0)` 或全 0 |

### 最小修复补丁（`ps2xRuntime/src/lib/ps2_runtime.cpp`，`UploadFrame` `:535-590` 替换片段）
- **配置与回退**：沿用现有 `s_uploadOptimize`（环境变量 `PS2X_UPLOAD_OPTIMIZE=0` 可强制关闭直传、每帧全清 `s_uploadBuffer` 回退最保守路径）。

```cpp
// 静态状态（对应 ps2_runtime.cpp:387-391 与 :538 附近）
static uint32_t s_lastWidth = 0u;
static uint32_t s_lastHeight = 0u;
static bool s_hasUploadedFrame = false;
static uint32_t s_uploadDirtyW = 0u;        // s_uploadBuffer 实际被写入过的最大宽
static uint32_t s_uploadDirtyH = 0u;        // s_uploadBuffer 实际被写入过的最大高
static uint64_t s_lastUploadSourceKey = 0u; // (displayFbp << 32) | (sourceFbp << 1) | usedPreferred
static bool s_uploadBufferZeroed = false;

// --- UploadFrame 核心上传片段（替换 :538-585） ---
const uint32_t safeW = std::min<uint32_t>(width, FB_WIDTH);
const uint32_t safeH = std::min<uint32_t>(height, FB_HEIGHT);
const size_t fullUploadBytes = static_cast<size_t>(FB_WIDTH) * static_cast<size_t>(FB_HEIGHT) * 4u;
const size_t srcStrideBytes = static_cast<size_t>(FB_WIDTH) * 4u; // 与 GSCpuBackend::kHostFrameWidth 对齐
const uint64_t sourceKey = (static_cast<uint64_t>(frame.displayFbp) << 32u) |
                           (static_cast<uint64_t>(frame.sourceFbp) << 1u) |
                           (frame.usedPreferred ? 1ull : 0ull);

// 尺寸变化、首次上传或帧源切换时，翻回清零标记，避免旧帧/旧源边距残留。
const bool sourceChanged = !s_hasUploadedFrame || (sourceKey != s_lastUploadSourceKey);
const bool shrunkVsUploadBuf = (safeW < s_uploadDirtyW) || (safeH < s_uploadDirtyH);
if (sourceChanged || shrunkVsUploadBuf)
{
    s_uploadBufferZeroed = false;
}

// 仅当开启优化、满宽高、s_scratch 严格满足整帧 RGBA 字节数时允许直传。
const bool directUpload = s_uploadOptimize &&
                          !s_scratch.empty() &&
                          safeW == FB_WIDTH &&
                          safeH == FB_HEIGHT &&
                          s_scratch.size() >= fullUploadBytes;

if (directUpload)
{
    UpdateTexture(tex, s_scratch.data());
}
else
{
    if (s_uploadBuffer.size() != fullUploadBytes)
    {
        s_uploadBuffer.assign(fullUploadBytes, 0u);
        s_uploadBufferZeroed = true;
        s_uploadDirtyW = 0u;
        s_uploadDirtyH = 0u;
    }
    else if (!s_uploadBufferZeroed || !s_uploadOptimize)
    {
        // 保守回退（s_uploadOptimize=false）或标记失效（收缩/切源）：清零整个上传缓冲，彻底杜绝残影。
        std::memset(s_uploadBuffer.data(), 0, fullUploadBytes);
        s_uploadBufferZeroed = true;
        s_uploadDirtyW = 0u;
        s_uploadDirtyH = 0u;
    }

    const size_t rowCopyBytes = static_cast<size_t>(safeW) * 4u;
    for (uint32_t y = 0u; y < safeH; ++y)
    {
        const size_t srcOff = static_cast<size_t>(y) * srcStrideBytes;
        const size_t dstOff = static_cast<size_t>(y) * static_cast<size_t>(FB_WIDTH) * 4u;
        if (srcOff >= s_scratch.size())
            break;
        // 防止 s_scratch 尺寸不足导致越界读；不足部分保持已清零状态。
        const size_t availBytes = std::min<size_t>(rowCopyBytes, s_scratch.size() - srcOff);
        std::memcpy(s_uploadBuffer.data() + dstOff, s_scratch.data() + srcOff, availBytes);
        if (availBytes < rowCopyBytes)
            std::memset(s_uploadBuffer.data() + dstOff + availBytes, 0, rowCopyBytes - availBytes);
    }

    // 记录 s_uploadBuffer 实际写入高水位，供下一帧收缩判定使用。
    s_uploadDirtyW = std::max(s_uploadDirtyW, safeW);
    s_uploadDirtyH = std::max(s_uploadDirtyH, safeH);
    UpdateTexture(tex, s_uploadBuffer.data());
}

s_lastWidth = safeW;
s_lastHeight = safeH;
s_lastUploadSourceKey = sourceKey;
s_hasUploadedFrame = true;
```

### 独立 Smoke Harness 设计（无 GPU / 无 raylib 窗口离线自检）
- 抽取上述逻辑为纯函数 `UploadFramePlanAndCopy(const UploadFrameInput &in, UploadFrameState &st, std::vector<uint8_t> &mockGpuTex)`（将 `UpdateTexture(tex, ptr)` 替换为 `memcpy(mockGpuTex.data(), ptr, fullUploadBytes)`）：
  1. 依次回放上述 7 个回归用例，每帧后对 `mockGpuTex` 执行两项断言：
     - **有效区断言**：`[0, safeW) × [0, safeH)` 逐像素匹配本帧期望图案（且 `alpha == 0xFF`）。
     - **边距零残影断言**：所有 `x >= safeW || y >= safeH` 像素必须严格等于 `0x00000000`。
  2. 分别以 `s_uploadOptimize = true` 和 `false` 各跑一遍，确认两条路径的 `mockGpuTex` 结果逐字节一致。

### 未验证风险
- 由于未提供 `ps2_runtime.cpp` 原文，需核实本地 `s_scratch` 的行步幅是否始终为 `FB_WIDTH * 4`（若存在紧凑打包 `width * 4` 的来源，需将 `srcStrideBytes` 改为由 `PresentationFrame` 显式携带或在 `s_scratch.size() == safeW * safeH * 4` 时按 `safeW * 4` 计算）。
- 若 `directUpload` 路径中某后端（如 DX11/GL readback）未执行 `normalizePresentationAlpha` 导致 `a == 0x80`，需在渲染 `tex` 的着色器或 `DrawTexturePro` 处关闭源 alpha 混合（`rlDisableColorBlend()`），否则不能在直传路径里做原地全帧 alpha 改写（会抵消零拷贝收益）。
WebChannel 会话已建立并关闭 (SID=cBp1Zy...97EA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_5af0cd49cff36b32 requestId=r_ccd651e9ad285020 responseId=rc_1d7ddee5ba4244e6
生成遥测: 出 18.8K tok · 解码 48.5 t/s (峰值 727) · 端到端 38.2 t/s · 首字 100.2s · 总 490.7s