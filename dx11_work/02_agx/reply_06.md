生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补充 GS DX11 相关的寄存器解码及辅助结构
[Agent 状态] 编写 gs_dx11_regs.h 寄存器解码逻辑
[思考] 核对文件方法签名限制
模型输出:
### 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_regs.h
#pragma once

#include <cstdint>

struct GSDecodedTestReg
{
    bool ate = false;      // bit 0: Alpha Test Enable
    uint8_t atst = 0;      // bits 1..3: Alpha Test Method
    uint8_t aref = 0;      // bits 4..11: Alpha Reference
    uint8_t afail = 0;     // bits 12..13: 0=KEEP,1=FB_ONLY,2=ZB_ONLY,3=RGB_ONLY
    bool date = false;     // bit 14: Destination Alpha Test Enable
    bool datm = false;     // bit 15: Destination Alpha Test Mode
    bool zte = false;      // bit 16: Depth Test Enable
    uint8_t ztst = 0;      // bits 17..18: 0=NEVER,1=ALWAYS,2=GEQUAL,3=GREATER
};

struct GSDecodedAlphaReg
{
    uint8_t a = 0;         // bits 0..1: 0=Cs,1=Cd,2=0,3=reserved
    uint8_t b = 0;         // bits 2..3: 0=Cs,1=Cd,2=0,3=reserved
    uint8_t c = 0;         // bits 4..5: 0=As,1=Ad,2=FIX,3=reserved
    uint8_t d = 0;         // bits 6..7: 0=Cs,1=Cd,2=0,3=reserved
    uint8_t fix = 0;       // bits 32..39: Fixed alpha (0..255)
};

struct GSDecodedClampReg
{
    uint8_t wms = 0;       // bits 0..1: Wrap S
    uint8_t wmt = 0;       // bits 2..3: Wrap T
    uint16_t minu = 0;     // bits 4..13
    uint16_t maxu = 0;     // bits 14..23
    uint16_t minv = 0;     // bits 24..33
    uint16_t maxv = 0;     // bits 34..43
};

struct GSDecodedTex1Reg
{
    bool lcm = false;      // bit 0: LOD Calculation Method
    uint8_t mxl = 0;       // bits 2..4: Max MIP Level
    bool mmag = false;     // bit 5: 0=NEAREST,1=LINEAR
    uint8_t mmin = 0;      // bits 6..8: Min filter
    bool mtba = false;     // bit 9: MIPMAP Base Address auto-calc
    uint8_t l = 0;         // bits 19..20: LOD L
    int16_t k = 0;         // bits 32..43: LOD K (signed 12-bit)
};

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

constexpr GSDecodedAlphaReg DecodeAlphaReg(uint64_t alpha) noexcept
{
    GSDecodedAlphaReg r{};
    r.a = static_cast<uint8_t>(alpha & 0x3ull);
    r.b = static_cast<uint8_t>((alpha >> 2) & 0x3ull);
    r.c = static_cast<uint8_t>((alpha >> 4) & 0x3ull);
    r.d = static_cast<uint8_t>((alpha >> 6) & 0x3ull);
    r.fix = static_cast<uint8_t>((alpha >> 32) & 0xFFull);
    return r;
}

constexpr GSDecodedClampReg DecodeClampReg(uint64_t clamp) noexcept
{
    GSDecodedClampReg r{};
    r.wms = static_cast<uint8_t>(clamp & 0x3ull);
    r.wmt = static_cast<uint8_t>((clamp >> 2) & 0x3ull);
    r.minu = static_cast<uint16_t>((clamp >> 4) & 0x3FFull);
    r.maxu = static_cast<uint16_t>((clamp >> 14) & 0x3FFull);
    r.minv = static_cast<uint16_t>((clamp >> 24) & 0x3FFull);
    r.maxv = static_cast<uint16_t>((clamp >> 34) & 0x3FFull);
    return r;
}

constexpr GSDecodedTex1Reg DecodeTex1Reg(uint64_t tex1) noexcept
{
    GSDecodedTex1Reg r{};
    r.lcm = (tex1 & 0x1ull) != 0ull;
    r.mxl = static_cast<uint8_t>((tex1 >> 2) & 0x7ull);
    r.mmag = ((tex1 >> 5) & 0x1ull) != 0ull;
    r.mmin = static_cast<uint8_t>((tex1 >> 6) & 0x7ull);
    r.mtba = ((tex1 >> 9) & 0x1ull) != 0ull;
    r.l = static_cast<uint8_t>((tex1 >> 19) & 0x3ull);
    const uint16_t rawK = static_cast<uint16_t>((tex1 >> 32) & 0xFFFull);
    r.k = (rawK & 0x800u) != 0u ? static_cast<int16_t>(rawK | 0xF000u) : static_cast<int16_t>(rawK);
    return r;
}

constexpr bool DecodeFbaReg(uint64_t fba) noexcept { return (fba & 0x1ull) != 0ull; }
constexpr bool DecodeDtheReg(uint64_t dthe) noexcept { return (dthe & 0x1ull) != 0ull; }
// bit 0: true=CLAMP, false=MASK
constexpr bool DecodeColclampReg(uint64_t colclamp) noexcept { return (colclamp & 0x1ull) != 0ull; }
// bits 0..1: 0=normal, 2=odd masked, 3=even masked
constexpr uint8_t DecodeScanmskReg(uint64_t scanmsk) noexcept { return static_cast<uint8_t>(scanmsk & 0x3ull); }
```

### 2. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_pages.h
#pragma once

#include <bit>
#include <cstdint>

inline constexpr uint32_t kGSDx11VramBytes = 4u * 1024u * 1024u;
inline constexpr uint32_t kGSDx11PageBytes = 8192u;
inline constexpr uint32_t kGSDx11PageShift = 13u;
inline constexpr uint32_t kGSDx11PageCount = 512u;
inline constexpr uint32_t kGSDx11PageWords = 8u;

struct GSDx11PageSet
{
    uint64_t words[kGSDx11PageWords]{};

    static constexpr uint32_t pageOfOffset(uint32_t offset) noexcept
    {
        return offset >= kGSDx11VramBytes ? (kGSDx11PageCount - 1u) : (offset >> kGSDx11PageShift);
    }

    constexpr void set(uint32_t page) noexcept
    {
        if (page < kGSDx11PageCount) words[page >> 6u] |= (1ull << (page & 63u));
    }

    constexpr void clear(uint32_t page) noexcept
    {
        if (page < kGSDx11PageCount) words[page >> 6u] &= ~(1ull << (page & 63u));
    }

    constexpr bool test(uint32_t page) const noexcept
    {
        return page < kGSDx11PageCount && ((words[page >> 6u] & (1ull << (page & 63u))) != 0ull);
    }

    constexpr void setAll() noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i) words[i] = ~0ull;
    }

    constexpr void clearAll() noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i) words[i] = 0ull;
    }

    constexpr void orWith(const GSDx11PageSet &other) noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i) words[i] |= other.words[i];
    }

    constexpr GSDx11PageSet unionWith(const GSDx11PageSet &other) const noexcept
    {
        GSDx11PageSet out{};
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i) out.words[i] = words[i] | other.words[i];
        return out;
    }

    constexpr void clearBits(const GSDx11PageSet &mask) noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i) words[i] &= ~mask.words[i];
    }

    constexpr bool intersects(const GSDx11PageSet &other) const noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i)
        {
            if ((words[i] & other.words[i]) != 0ull) return true;
        }
        return false;
    }

    constexpr bool isEmpty() const noexcept
    {
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i)
        {
            if (words[i] != 0ull) return false;
        }
        return true;
    }

    constexpr uint32_t count() const noexcept
    {
        uint32_t total = 0u;
        for (uint32_t i = 0; i < kGSDx11PageWords; ++i)
        {
            total += static_cast<uint32_t>(std::popcount(words[i]));
        }
        return total;
    }

    static constexpr GSDx11PageSet pagesForRect(uint32_t baseByte, uint32_t sizeBytes) noexcept
    {
        GSDx11PageSet out{};
        if (sizeBytes == 0u || baseByte >= kGSDx11VramBytes) return out;
        const uint64_t endEx = static_cast<uint64_t>(baseByte) + static_cast<uint64_t>(sizeBytes);
        const uint64_t clamped = endEx > kGSDx11VramBytes ? kGSDx11VramBytes : endEx;
        const uint32_t firstPage = pageOfOffset(baseByte);
        const uint32_t lastPage = pageOfOffset(static_cast<uint32_t>(clamped - 1ull));
        for (uint32_t p = firstPage; p <= lastPage; ++p) out.set(p);
        return out;
    }
};
```

### 3. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_perf_ladder.h
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

class GSDx11PerfLadder
{
public:
    static constexpr std::array<float, 6> kScales = {0.35f, 0.45f, 0.55f, 0.70f, 0.85f, 1.00f};
    static constexpr uint32_t kDeadbandFrames = 3u;
    static constexpr uint64_t kDownCooldownMs = 2000ull;
    static constexpr uint64_t kUpCooldownMs = 6000ull;
    static constexpr uint64_t kStableWindowMs = 3000ull;
    static constexpr uint64_t kStableLockMs = 10000ull;

    explicit GSDx11PerfLadder(uint32_t targetFps = 60u) noexcept
        : targetFps_(targetFps == 0u ? 60u : targetFps)
    {
    }

    void Reset(uint32_t initialIndex = static_cast<uint32_t>(kScales.size() - 1u)) noexcept
    {
        index_ = initialIndex < kScales.size() ? initialIndex : static_cast<uint32_t>(kScales.size() - 1u);
        prevScale_ = kScales[index_];
        lastFps_ = 0.0f;
        changedThisUpdate_ = false;
        downStreak_ = 0u;
        upStreak_ = 0u;
        lastNowMs_ = 0ull;
        lastChangeMs_ = 0ull;
        stableSinceMs_ = 0ull;
        lockedUntilMs_ = 0ull;
        hasTimestamp_ = false;
        hasChangedOnce_ = false;
        invalidInputs_ = 0u;
    }

    void Update(float fps, uint64_t nowMs) noexcept
    {
        changedThisUpdate_ = false;
        prevScale_ = kScales[index_];

        if (!std::isfinite(fps) || fps <= 0.0f)
        {
            ++invalidInputs_;
            downStreak_ = 0u;
            upStreak_ = 0u;
            return;
        }
        lastFps_ = fps;

        if (!hasTimestamp_ || nowMs < lastNowMs_)
        {
            hasTimestamp_ = true;
            lastNowMs_ = nowMs;
            stableSinceMs_ = nowMs;
        }
        else
        {
            lastNowMs_ = nowMs;
        }

        const float target = static_cast<float>(targetFps_);
        if (fps < (target - 2.0f))
        {
            ++downStreak_;
            upStreak_ = 0u;
            stableSinceMs_ = nowMs;
        }
        else if (fps > (target + 1.0f))
        {
            ++upStreak_;
            downStreak_ = 0u;
            stableSinceMs_ = nowMs;
        }
        else
        {
            downStreak_ = 0u;
            upStreak_ = 0u;
            if (nowMs >= lockedUntilMs_ && (nowMs - stableSinceMs_) >= kStableWindowMs)
            {
                lockedUntilMs_ = nowMs + kStableLockMs;
            }
            return;
        }

        if (nowMs < lockedUntilMs_) return;

        if (downStreak_ >= kDeadbandFrames && index_ > 0u)
        {
            if (!hasChangedOnce_ || (nowMs - lastChangeMs_) >= kDownCooldownMs)
            {
                applyTransition(index_ - 1u, nowMs);
            }
        }
        else if (upStreak_ >= kDeadbandFrames && index_ + 1u < kScales.size())
        {
            if (!hasChangedOnce_ || (nowMs - lastChangeMs_) >= kUpCooldownMs)
            {
                applyTransition(index_ + 1u, nowMs);
            }
        }
    }

    float CurrentScale() const noexcept { return kScales[index_]; }
    bool ChangedThisUpdate() const noexcept { return changedThisUpdate_; }
    uint32_t invalidInputs() const noexcept { return invalidInputs_; }

    void FormatLog(char *out, size_t cap) const noexcept
    {
        if (out == nullptr || cap == 0u) return;
        std::snprintf(out, cap, "%.2f -> %.2f (fps %.1f, target %u)",
                      static_cast<double>(prevScale_), static_cast<double>(kScales[index_]),
                      static_cast<double>(lastFps_), targetFps_);
    }

private:
    void applyTransition(uint32_t nextIdx, uint64_t nowMs) noexcept
    {
        prevScale_ = kScales[index_];
        index_ = nextIdx;
        changedThisUpdate_ = true;
        downStreak_ = 0u;
        upStreak_ = 0u;
        lastChangeMs_ = nowMs;
        stableSinceMs_ = nowMs;
        hasChangedOnce_ = true;
    }

    uint32_t targetFps_ = 60u;
    uint32_t index_ = static_cast<uint32_t>(kScales.size() - 1u);
    float prevScale_ = 1.00f;
    float lastFps_ = 0.0f;
    bool changedThisUpdate_ = false;
    uint32_t downStreak_ = 0u;
    uint32_t upStreak_ = 0u;
    uint64_t lastNowMs_ = 0ull;
    uint64_t lastChangeMs_ = 0ull;
    uint64_t stableSinceMs_ = 0ull;
    uint64_t lockedUntilMs_ = 0ull;
    bool hasTimestamp_ = false;
    bool hasChangedOnce_ = false;
    uint32_t invalidInputs_ = 0u;
};
```
WebChannel 会话已建立并关闭 (SID=2IlFOa...Sh1w)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_063421df0364ed08 responseId=rc_bfa01ccd048b2404
生成遥测: 出 3.5K tok · 解码 152.0 t/s (峰值 266) · 端到端 75.9 t/s · 首字 16.6s · 总 45.9s
