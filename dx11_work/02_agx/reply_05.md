生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 整理你的C++20代码以修复网关超时错误
模型输出:
### 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_config.h
#pragma once

#include <cstdint>

enum class GSDx11BackendChoice : uint8_t
{
    Cpu = 0,
    Dx11 = 1,
};

enum class GSDx11FailTestMode : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
};

struct GSDx11Config
{
    GSDx11BackendChoice backend = GSDx11BackendChoice::Cpu; // PS2X_GS_BACKEND: "cpu"|"dx11"
    bool enableCompare = false;                             // PS2X_GS_COMPARE: 0..1
    uint32_t compareTolerance = 0;                          // PS2X_GS_COMPARE_TOLERANCE: 0..255
    GSDx11FailTestMode failTest = GSDx11FailTestMode::None; // PS2X_GS_FAIL_TEST: ""|"context"|"shaders"

    // 未验证路径，默认全部 OFF
    bool enableHwRt = false;                                // PS2X_GS_DX11_HW_RT: 0..1
    bool enableBatching = false;                            // PS2X_GS_DX11_BATCH: 0..1
    bool enableRingReuse = false;                           // PS2X_GS_DX11_RING_REUSE: 0..1
    bool enableD1D2 = false;                                // PS2X_GS_DX11_D1D2: 0..1
    bool enableGpuTiming = false;                           // PS2X_GS_DX11_GPU_TIMING: 0..1

    uint32_t clutSlots = 64;                                // PS2X_GS_DX11_CLUT_SLOTS: [8,256] pow2
    bool enablePerfProbe = false;                           // PS2X_GS_DX11_PERF_PROBE: 0..1
    uint32_t diagIntervalFrames = 60;                       // PS2X_GS_DX11_DIAG_INTERVAL: [1,3600]
    uint32_t errCheckBudget = 64;                           // PS2X_GS_DX11_ERR_CHECK_BUDGET: [1,4096]

    bool enablePerfLadder = false;                          // PS2X_GS_DX11_PERF_LADDER: 0..1
    uint32_t targetFps = 60;                                // PS2X_GS_DX11_TARGET_FPS: [15,240]
    bool enableCpuAsync = false;                            // PS2X_GS_DX11_CPU_ASYNC: 0..1
    bool useWarpAdapter = false;                            // PS2X_GS_DX11_WARP: 0..1
};

const GSDx11Config &LoadGSDx11ConfigFromEnv();

inline bool IsDx11BackendRequestedFromEnv() noexcept
{
    return LoadGSDx11ConfigFromEnv().backend == GSDx11BackendChoice::Dx11;
}

inline const char *FailTestModeName(GSDx11FailTestMode mode) noexcept
{
    switch (mode)
    {
    case GSDx11FailTestMode::Context: return "context";
    case GSDx11FailTestMode::Shaders: return "shaders";
    case GSDx11FailTestMode::None:
    default: return "none";
    }
}
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_config.cpp`

```cpp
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
    return cfg;
}
} // namespace

const GSDx11Config &LoadGSDx11ConfigFromEnv()
{
    static const GSDx11Config s_cached = ParseAllConfigFromEnv();
    return s_cached;
}
```

### 3. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h
#pragma once

#include <cstdint>

struct GSDecodedTestReg
{
    bool ate = false;      // bit 0: Alpha Test Enable
    uint8_t atst = 0;      // bits 1..3: Alpha Test Method (0..7)
    uint8_t aref = 0;      // bits 4..11: Alpha Reference (0..255)
    uint8_t afail = 0;     // bits 12..13: Alpha Fail (0=KEEP,1=FB_ONLY,2=ZB_ONLY,3=RGB_ONLY)
    bool date = false;     // bit 14: Destination Alpha Test Enable
    bool datm = false;     // bit 15: Destination Alpha Test Mode
    bool zte = false;      // bit 16: Depth Test Enable
    uint8_t ztst = 0;      // bits 17..18: Depth Test Method (0=NEVER,1=ALWAYS,2=GEQUAL,3=GREATER)
};

struct GSDecodedAlphaReg
{
    uint8_t a = 0;         // bits 0..1: A (0=Cs,1=Cd,2=0,3=reserved)
    uint8_t b = 0;         // bits 2..3: B (0=Cs,1=Cd,2=0,3=reserved)
    uint8_t c = 0;         // bits 4..5: C (0=As,1=Ad,2=FIX,3=reserved)
    uint8_t d = 0;         // bits 6..7: D (0=Cs,1=Cd,2=0,3=reserved)
    uint8_t fix = 0;       // bits 32..39: Fixed alpha (0..255)
};

struct GSDecodedClampReg
{
    uint8_t wms = 0;       // bits 0..1: Wrap S (0=REPEAT,1=CLAMP,2=REGION_CLAMP,3=REGION_REPEAT)
    uint8_t wmt = 0;       // bits 2..3: Wrap T
    uint16_t minu = 0;     // bits 4..13: MINU (10-bit)
    uint16_t maxu = 0;     // bits 14..23: MAXU (10-bit)
    uint16_t minv = 0;     // bits 24..33: MINV (10-bit)
    uint16_t maxv = 0;     // bits 34..43: MAXV (10-bit)
};

struct GSDecodedTex1Reg
{
    bool lcm = false;      // bit 0: LOD Calculation Method
    uint8_t mxl = 0;       // bits 2..4: Max MIP Level
    bool mmag = false;     // bit 5: Mag filter (0=NEAREST,1=LINEAR)
    uint8_t mmin = 0;      // bits 6..8: Min filter (0..5)
    bool mtba = false;     // bit 9: MIPMAP Base Address auto-calc
    uint8_t l = 0;         // bits 19..20: LOD parameter L
    int16_t k = 0;         // bits 32..43: LOD parameter K (signed 12-bit)
};

// TEST_1 / TEST_2 (0x47 / 0x48)
constexpr GSDecodedTestReg DecodeTestReg(uint64_t test) noexcept
{
    GSDecodedTestReg r{};
    r.ate = (test & 0x1ull) != 0ull;
    r.atst = static_cast<uint8_t>((test >> 1) & 0x7ull);
    r.aref = static_cast<uint8_t>((test >> 4) & 0xFFull);
    r.afail = static_cast<uint8_t>((test >> 12) & 0x3ull);
    r.date = ((test >> 14) & 0x1ull) != 0ull;
    r.datm = ((test >> 15) & 0x1ull) != 0ull;
    r.zte = ((test >> 16) & 0x1ull) != 0ull;
    r.ztst = static_cast<uint8_t>((test >> 17) & 0x3ull);
    return r;
}

// ALPHA_1 / ALPHA_2 (0x42 / 0x43)
constexpr GSDecodedAlphaReg DecodeAlphaReg(uint64
WebChannel 会话已建立并关闭 (SID=Llywsb...lIIA)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_3feae65422dedc5e responseId=rc_c0616bb33dbe25d3
生成遥测: 出 2.8K tok · 解码 158.5 t/s (峰值 202) · 端到端 59.3 t/s · 首字 29.3s · 总 48.0s
