// File: ps2xRuntime/include/runtime/recomp_l3_specializer.h
// 说明：L3 按需特化最小原型接口（P2；仅通用能力探测，禁止游戏名/地址特化）。
#pragma once

#include "runtime/recomp_feedback.h"
#include <cstdint>
#include <memory>

class PS2Runtime;

namespace ps2x::feedback
{
struct L3CpuCapabilities { bool hasAvx2 = false; }; // CPUID.7:EBX bit 5

enum class L3ArtifactKind : uint8_t { AotTemplateStub = 0, NativeCodeBlock = 1 };

struct L3SpecializedArtifact final : public PromotedArtifact
{
    L3ArtifactKind kind = L3ArtifactKind::AotTemplateStub;
    uint32_t guardMask = 0u;     // 复用 Q2 EE/VU1 守卫掩码
    bool usesUndoLog = false;    // VU1 O4 绑定 UndoLog 回滚
    uint8_t branchBiasHint = 0u; // 0=neutral, 1=likely, 2=unlikely
    void *nativeCodeSlab = nullptr;
    ~L3SpecializedArtifact() override = default;
};

using L3TemplateMatcherFn = void *(*)(const PromotionRequest &req,
                                      const L3CpuCapabilities &caps,
                                      uint32_t &outGuardMask,
                                      bool &outUsesUndoLog);

class L3Specializer
{
public:
    void Configure(PS2Runtime *runtime, const RecompFeedbackConfig &cfg,
                   L3TemplateMatcherFn matcher = nullptr) noexcept
    {
        runtime_ = runtime; cfg_ = cfg; matcher_ = matcher;
        caps_ = ProbeCpuCapabilities();
    }

    std::unique_ptr<PromotedArtifact> BuildArtifact(const PromotionRequest &req) const
    {
        if (runtime_ == nullptr || matcher_ == nullptr) return nullptr;
        uint32_t guardMask = 0u; bool usesUndoLog = false;
        void *stub = matcher_(req, caps_, guardMask, usesUndoLog);
        if (stub == nullptr) return nullptr;

        auto art = std::make_unique<L3SpecializedArtifact>();
        art->key = req.key; art->codeHash64 = req.codeHash64;
        art->configEpoch = req.configEpoch; art->tier = req.targetTier;
        art->fastEntryPtr = stub; art->guardMask = guardMask;
        art->usesUndoLog = usesUndoLog;
        const uint64_t br = static_cast<uint64_t>(req.branchTaken) + req.branchNotTaken;
        if (br >= 64ull)
        {
            const uint64_t pm = (static_cast<uint64_t>(req.branchTaken) * 1000ull) / br;
            art->branchBiasHint = (pm >= 850ull) ? 1u : (pm <= 150ull ? 2u : 0u);
        }
        art->estimatedByteSize = static_cast<uint32_t>(sizeof(L3SpecializedArtifact));
        return art;
    }

    const L3CpuCapabilities &Capabilities() const noexcept { return caps_; }

    static L3CpuCapabilities ProbeCpuCapabilities() noexcept
    {
        L3CpuCapabilities caps{};
#if defined(_MSC_VER) && (defined(_M_X64) || defined(_M_IX86))
        int info[4]{}; __cpuid(info, 0);
        if (info[0] >= 7) { __cpuidex(info, 7, 0); caps.hasAvx2 = ((info[1] & (1 << 5)) != 0); }
#elif (defined(__GNUC__) || defined(__clang__)) && (defined(__x86_64__) || defined(__i386__))
        unsigned int a = 0, b = 0, c = 0, d = 0;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0u), "c"(0u));
        if (a >= 7u) { __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7u), "c"(0u)); caps.hasAvx2 = ((b & (1u << 5)) != 0u); }
#endif
        return caps;
    }

private:
    PS2Runtime *runtime_ = nullptr;
    RecompFeedbackConfig cfg_{};
    L3TemplateMatcherFn matcher_ = nullptr;
    L3CpuCapabilities caps_{};
};
} // namespace ps2x::feedback