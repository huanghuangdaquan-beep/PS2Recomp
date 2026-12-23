// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp
#include "runtime/gs/dx11/gs_dx11_config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <limits>
#include <string>

namespace
{
std::string ReadEnvRaw(const char *name)
{
    if (name == nullptr) return {};
#if defined(_MSC_VER)
    char *buf = nullptr;
    size_t len = 0;
    if (_dupenv_s(&buf, &len, name) != 0 || buf == nullptr) return {};
    std::string out(buf);
    std::free(buf);
    return out;
#else
    const char *val = std::getenv(name);
    return val != nullptr ? std::string(val) : std::string{};
#endif
}

std::string NormalizeToken(std::string s)
{
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front())) != 0) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())) != 0) s.pop_back();
    for (char &ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

bool ParseBoolEnv(const char *name, bool defaultVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty()) return defaultVal;
    if (t == "1" || t == "true" || t == "yes" || t == "on") return true;
    if (t == "0" || t == "false" || t == "no" || t == "off") return false;
    return defaultVal;
}

uint32_t ParseUintClampedEnv(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal)
{
    const std::string t = NormalizeToken(ReadEnvRaw(name));
    if (t.empty() || t[0] == '-' || t[0] == '+') return defaultVal;
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(t.c_str(), &endPtr, 10);
    if (endPtr == t.c_str() || *endPtr != '\0') return defaultVal;
    const uint32_t val = static_cast<uint32_t>(
        std::min<unsigned long>(parsed, std::numeric_limits<uint32_t>::max()));
    return std::clamp(val, minVal, maxVal);
}

uint32_t RoundUpPow2(uint32_t v) noexcept
{
    if (v <= 1u) return 1u;
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

GSDx11Config ParseAllConfigFromEnv()
{
    GSDx11Config cfg{};
    const std::string backendTok = NormalizeToken(ReadEnvRaw("PS2X_GS_BACKEND"));
    if (backendTok == "dx11") cfg.backend = GSDx11BackendChoice::Dx11;
    else if (backendTok == "cpu") cfg.backend = GSDx11BackendChoice::Cpu;

    cfg.enableCompare = ParseBoolEnv("PS2X_GS_COMPARE", false);
    cfg.compareTolerance = ParseUintClampedEnv("PS2X_GS_COMPARE_TOLERANCE", 0u, 0u, 255u);

    const std::string failTok = NormalizeToken(ReadEnvRaw("PS2X_GS_FAIL_TEST"));
    if (failTok == "context") cfg.failTest = GSDx11FailTestMode::Context;
    else if (failTok == "shaders") cfg.failTest = GSDx11FailTestMode::Shaders;

    cfg.enableHwRt = ParseBoolEnv("PS2X_GS_DX11_HW_RT", false);
    cfg.enableBatching = ParseBoolEnv("PS2X_GS_DX11_BATCH", false);
    cfg.enableRingReuse = ParseBoolEnv("PS2X_GS_DX11_RING_REUSE", false);
    cfg.enableD1D2 = ParseBoolEnv("PS2X_GS_DX11_D1D2", false);
    cfg.enableGpuTiming = ParseBoolEnv("PS2X_GS_DX11_GPU_TIMING", false);

    const uint32_t rawClut = ParseUintClampedEnv("PS2X_GS_DX11_CLUT_SLOTS", 64u, 8u, 256u);
    cfg.clutSlots = std::clamp(RoundUpPow2(rawClut), 8u, 256u);

    cfg.enablePerfProbe = ParseBoolEnv("PS2X_GS_DX11_PERF_PROBE", false);
    cfg.diagIntervalFrames = ParseUintClampedEnv("PS2X_GS_DX11_DIAG_INTERVAL", 60u, 1u, 3600u);
    cfg.errCheckBudget = ParseUintClampedEnv("PS2X_GS_DX11_ERR_CHECK_BUDGET", 64u, 1u, 4096u);
    cfg.enablePerfLadder = ParseBoolEnv("PS2X_GS_DX11_PERF_LADDER", false);
    cfg.targetFps = ParseUintClampedEnv("PS2X_GS_DX11_TARGET_FPS", 60u, 15u, 240u);
    cfg.enableCpuAsync = ParseBoolEnv("PS2X_GS_DX11_CPU_ASYNC", false);
    cfg.useWarpAdapter = ParseBoolEnv("PS2X_GS_DX11_WARP", false);

    if (ParseBoolEnv("PS2X_GS_DX11", false) || ParseBoolEnv("PS2X_DX11", false))
        cfg.backend = GSDx11BackendChoice::Dx11;
    if (!ReadEnvRaw("PS2X_DX11_BATCH").empty())
        cfg.enableBatching = ParseBoolEnv("PS2X_DX11_BATCH", cfg.enableBatching);
    cfg.batchMaxPrims = ParseUintClampedEnv("PS2X_DX11_BATCH_MAX", 256u, 1u, 256u);
    if (!ReadEnvRaw("PS2X_DX11_STAT_EVERY").empty())
    {
        const uint32_t statN = ParseUintClampedEnv("PS2X_DX11_STAT_EVERY", 10u, 0u, 3600u);
        cfg.diagIntervalFrames = (statN == 0u) ? 1u : statN;
    }
    cfg.skipEmptyMask = ParseUintClampedEnv("PS2X_DX11_SKIP_EMPTY", 0u, 0u, 15u);
    cfg.enableDynamicRing = ParseBoolEnv("PS2X_DX11_DYNAMIC_RING", false);

    uint32_t probe = ParseUintClampedEnv("PS2X_DX11_PERF_PROBE", cfg.enablePerfProbe ? 1u : 0u, 0u, 2u);
    if (probe == 0u && ParseBoolEnv("PS2X_DX11_NULL_PS", false)) probe = 1u;
    cfg.perfProbeMode = static_cast<uint8_t>(probe);
    cfg.enablePerfProbe = (cfg.perfProbeMode > 0u);

    cfg.enableFrameDiag = ParseBoolEnv("PS2X_DX11_FRAME_DIAG", false);
    cfg.enablePrimDiag = ParseBoolEnv("PS2X_DX11_PRIM_DIAG", false);
    cfg.enableCoveredPx = ParseBoolEnv("PS2X_DX11_COVERED_PX", false);
    cfg.enableHwRtSurvey = ParseBoolEnv("PS2X_DX11_HW_RT_SURVEY", false);
    cfg.surveyEvery = ParseUintClampedEnv("PS2X_DX11_SURVEY_EVERY", 60u, 1u, 3600u);
    cfg.enableUpdDiag = ParseBoolEnv("PS2X_DX11_UPD_DIAG", false);
    cfg.updEvery = ParseUintClampedEnv("PS2X_DX11_UPD_EVERY", 60u, 1u, 3600u);

    cfg.enableShaderCache = ParseBoolEnv("PS2X_DX11_SHADER_CACHE", false);
    cfg.presentFallback = ParseBoolEnv("PS2X_GS_PRESENT_FALLBACK", true);
    cfg.skipVk = ParseBoolEnv("PS2X_DX11_SKIP_VK", false);
    const uint32_t minRing = 16u * 1024u * 1024u;
    const uint32_t maxRing = 64u * 1024u * 1024u;
    cfg.ringBytes = ParseUintClampedEnv("PS2X_DX11_RING_BYTES", 32u * 1024u * 1024u, minRing, maxRing);

    cfg.batchFlushDrain = ParseBoolEnv("PS2X_DX11_BATCH_DRAIN", true);
    cfg.preciseDirtyPages = ParseBoolEnv("PS2X_DX11_PRECISE_PAGES", true);
    cfg.sameStateBatching = ParseBoolEnv("PS2X_DX11_SAME_STATE_BATCH", false);
    cfg.enableTextureSampling = ParseBoolEnv("PS2X_DX11_TEXTURE_SAMPLE", true);
    cfg.enableClutSample = ParseBoolEnv("PS2X_DX11_CLUT_SAMPLE", false);
    cfg.enableCsm2Clut = ParseBoolEnv("PS2X_DX11_CLUT_CSM2", false);
    cfg.hwBlendOpen = ParseBoolEnv("PS2X_DX11_HW_BLEND", false);
    cfg.regionPresentPull = ParseBoolEnv("PS2X_DX11_REGION_PULL", true);
    cfg.asyncPull = ParseBoolEnv("PS2X_DX11_ASYNC_PULL", false);
    cfg.statsLogging = ParseBoolEnv("PS2X_DX11_STATS", false);
    cfg.enableEdgeCoverage = ParseBoolEnv("PS2X_DX11_EDGE_COVERAGE", false);
    // R6-D2/D3：三项新门控开关默认均关，保留旧路径零改动
    cfg.enableTexMirrorLayout = ParseBoolEnv("PS2X_DX11_TEX_MIRROR_LAYOUT", false);
    cfg.enableSwizzleC16 = ParseBoolEnv("PS2X_DX11_SWIZZLE_C16", false);
    cfg.enableSwizzleZ32 = ParseBoolEnv("PS2X_DX11_SWIZZLE_Z32", false);
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
}
```

#### 3C. `gs_dx11_vram.cpp`（506–583 行 `ComputePixelOffset` / `ReadVram` / `WriteVram` 完整函数级补丁）

**落点**：`ps2xRuntime/src/lib/gs/dx11/gs_dx11_vram.cpp` 第 506–583 行，替换 `ComputePixelOffset` / `ReadVram` / `WriteVram`（需在 `GSDx11Vram` 初始化时从 `GSDx11Config` 传入 `enableSwizzleC16_` 与 `enableSwizzleZ32_`，默认均为 `false`）：

```cpp
#include "runtime/gs/ps2_gs_memory.h"

#include <cstring>

uint32_t GSDx11Vram::ComputePixelOffset(uint32_t psm,
                                        uint32_t baseBlocks,
                                        uint32_t bw64,
                                        uint32_t x,
                                        uint32_t y) const noexcept
{
    const uint32_t maskedPsm = psm & 0x3Fu;
    const bool useSwizzle =
        (maskedPsm == GS_PSM_CT32 || maskedPsm == GS_PSM_CT24) ||
        ((maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S) && enableSwizzleC16_) ||
        ((maskedPsm == GS_PSM_Z32 || maskedPsm == GS_PSM_Z24) && enableSwizzleZ32_);

    if (useSwizzle)
    {
        if (const GSMem::PixelOffsetFn fn = GSMem::TargetPixelOffset(maskedPsm); fn != nullptr)
        {
            // 与 HLSL AddrC32Swizzle / AddrC16Swizzle / AddrC16SSwizzle / AddrZ32Swizzle 逐位一致
            return fn(baseBlocks, bw64, x, y);
        }
    }

    // 开关关闭时保持现状线性占位口径，旧行为零改动
    const uint32_t bpp = (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
                          maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
                             ? 2u
                             : 4u;
    const uint32_t stride = (bw64 != 0u ? bw64 : 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

uint32_t GSDx11Vram::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return 0u;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        uint16_t val16 = 0u;
        std::memcpy(&val16, hostVram_ + (offset & (vramSize_ - 2u)), sizeof(val16));
        return static_cast<uint32_t>(val16);
    }
    uint32_t val32 = 0u;
    std::memcpy(&val32, hostVram_ + (offset & (vramSize_ - 4u)), sizeof(val32));
    return (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24) ? (val32 & 0x00FFFFFFu) : val32;
}

void GSDx11Vram::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (hostVram_ == nullptr || vramSize_ < 4u) return;
    const uint32_t maskedPsm = psm & 0x3Fu;
    const uint32_t offset = ComputePixelOffset(maskedPsm, base, bw, x, y);
    if (maskedPsm == GS_PSM_CT16 || maskedPsm == GS_PSM_CT16S ||
        maskedPsm == GS_PSM_Z16 || maskedPsm == GS_PSM_Z16S)
    {
        const uint16_t val16 = static_cast<uint16_t>(value & 0xFFFFu);
        std::memcpy(hostVram_ + (offset & (vramSize_ - 2u)), &val16, sizeof(val16));
        return;
    }
    const uint32_t aligned = offset & (vramSize_ - 4u);
    if (maskedPsm == GS_PSM_CT24 || maskedPsm == GS_PSM_Z24)
    {
        uint32_t oldVal = 0u;
        std::memcpy(&oldVal, hostVram_ + aligned, sizeof(oldVal));
        const uint32_t merged = (oldVal & 0xFF000000u) | (value & 0x00FFFFFFu);
        std::memcpy(hostVram_ + aligned, &merged, sizeof(merged));
        return;
    }
    std::memcpy(hostVram_ + aligned, &value, sizeof(value));
}
```

---

### 4. 自检扩展（完整文件：`dx11_compare_selfcheck.cpp`）