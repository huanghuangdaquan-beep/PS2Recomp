生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 评估需求以规划修复方案
模型输出:
本轮交付 **DX11 修复 #3b（混合放开 + 深度门按能力合理放行 + 反深度前提门禁 + 可追溯拒绝理由与计数）**。

设计严格遵守第 E.2、E.8、E.10、E.13、E.14 条及 F.1/F.2 约束（新路径默认 OFF，未证明安全一律保序回退 CPU，禁止在 `DepthEnable=TRUE` 时用常数 `z=0` 冒充深度测试，不改动 `GSRasterBackend` 纯虚接口，不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建）。

---

### 核心设计说明

1. **硬件混合放开（`MapPs2BlendToD3D11`）**：
   - 仅在 `cfg.enableHwBlend`（默认 `false`，`PS2X_DX11_HW_BLEND=1` 启用）且当前为 **HW_RT 路径** 时放行（Legacy UAV 路径无 RTV，OM BlendState 不生效，仍拒绝回退）。
   - 显式拒绝并记录独立理由：选择子为 `3`（保留值）、`C == 1`（`Ad` 目标 Alpha 因子）、`C == 2 && FIX > 0x80`（超 1.0 权重）、`C == 0` 且无法证明源 Alpha `<= 0x80`（PS2 `0x80 == 1.0`）、`PABE == true`（逐像素开关混合）、需要双源混合但 `supportsDualSourceBlend == false`、以及 `(A, B, C, D)` 无法无损映射到单 Pass D3D11 混合方程的组合。
2. **深度门分级放宽与反深度前提（`MapPs2DepthToD3D11`）**：
   - **ZMSK 口径（第 E.14）**：代码严格按当前仓库 `gs_dx11_eval.cpp:207` 的语义（`gs.zbuf.zmask == true` 视为深度写被屏蔽、`!gs.zbuf.zmask` 视为允许写深度），并用常量命名与注释标明，待落地前与 `GSCpuBackend` 交叉核实。
   - **反深度前提（要求 3 / 第 E.13）**：通过显式枚举 `GSDx11DepthConvention`（`Unnormalized_NotReady` / `DirectNormalized_LargerCloser` / `ReversedNormalized_SmallerCloser`）约束 `MapDepthFunc`。在 HW_RT 未完成真实 0..1 归一化与明确深度方向前，默认传入 `Unnormalized_NotReady`，**禁止**放行任何 `DepthEnable = TRUE` 的深度写入或 `GEQUAL/GREATER` 比较，杜绝用常数 `z=0` 冒充深度测试。
   - **已证明安全的放行组合**：
     - `ztst == ALWAYS(1)` + `zmask` 屏蔽写深度 → `DepthEnable=FALSE, DepthWriteMask=ZERO`（原有基线，无需 DSV）。
     - `ATE=1, ATST=NEVER(0), AFAIL=FB_ONLY(1)`：
       - 若 `ztst == ALWAYS(1)` → 无需写深度亦不丢弃颜色，`DepthEnable=FALSE, DepthWriteMask=ZERO`。
       - 若 `ztst == GEQUAL(2)/GREATER(3)` 且已具备真实归一化深度 + DSV → 走 `DepthEnable=TRUE, DepthWriteMask=ZERO, DepthFunc=MapDepthFunc(...)`（只读深度测试、不写深度）。
     - `ztst == ALWAYS(1)` + 允许写深度（只写深度）且已具备真实归一化深度 + DSV → `DepthEnable=TRUE, DepthWriteMask=ALL, DepthFunc=ALWAYS`。
     - `ztst == GEQUAL(2)/GREATER(3)`（只读或读写深度）且已具备真实归一化深度 + DSV + 已确认 `GSDx11DepthConvention` → `DepthEnable=TRUE, DepthWriteMask=(writeEnabled ? ALL : ZERO), DepthFunc=MapDepthFunc(...)`。
     - `ztst == NEVER(0)` 且无 `AFAIL` 副作用 → `DepthEnable=TRUE, DepthWriteMask=ZERO, DepthFunc=NEVER`（仅在具备 DSV 时，或直接剔除）。
3. **状态缓存与参数级去重（第 E.8）**：
   - `GSDx11Shaders` 仅做 `ID3D11BlendState` / `ID3D11DepthStencilState` 对象缓存与参数级绑定去重（状态指针 + `blendFactor` 未变才跳过 `OMSet*`），并在 `UnbindAllPipelineResources` 时立即失效缓存，不做整条管线跳过 setter 的负收益缓存。

---

=== FILE: src/lib/gs/dx11/gs_dx11_blend_depth.h ===
```cpp
#pragma once

#if defined(_WIN32)

#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <d3d11.h>

namespace ps2x::gs::dx11
{

// Explicit contract for vertex-shader Z normalization & direction.
// PS2 GS depth convention: larger Z is closer (ZTST: 2=GEQUAL, 3=GREATER).
// IMPORTANT:
// - If VS has NOT implemented real 0..1 depth normalization (Unnormalized_NotReady),
//   ANY DepthEnable=TRUE path MUST be rejected (E.13: never fake depth with z=0).
// - DirectNormalized_LargerCloser: VS outputs zNdc = clamp(z / zMax, 0, 1);
//   PS2 GEQUAL -> D3D11_COMPARISON_GREATER_EQUAL, PS2 GREATER -> D3D11_COMPARISON_GREATER.
// - ReversedNormalized_SmallerCloser: VS outputs zNdc = 1.0 - clamp(z / zMax, 0, 1);
//   PS2 GEQUAL -> D3D11_COMPARISON_LESS_EQUAL, PS2 GREATER -> D3D11_COMPARISON_LESS.
//   Using Reversed mapping on non-reversed Z (or vice versa) silently flips occlusion!
enum class GSDx11DepthConvention : uint8_t
{
    Unnormalized_NotReady = 0,
    DirectNormalized_LargerCloser = 1,
    ReversedNormalized_SmallerCloser = 2,
};

// Traceable rejection reasons aligned 1:1 with kBlendDepthReasonNames.
enum class GSDx11BlendDepthRejectReason : uint8_t
{
    Accepted = 0,

    // Blend rejection reasons
    BlendFeatureDisabled,
    BlendRequiresHwRtPath,
    BlendPabeUnsupported,
    BlendReservedSelector3,
    BlendDestAlphaFactorUnsupported, // C == 1 (Ad)
    BlendFixOver128Unsupported,      // C == 2 && FIX > 0x80
    BlendSourceAlphaOver128Risk,     // C == 0 (As) when As > 0x80 cannot be ruled out
    BlendEquationUnmappable,
    BlendDualSourceUnavailable,

    // Depth / Alpha-test interaction rejection reasons
    DepthFeatureDisabled,
    DepthRequiresHwRtPath,
    DepthUnnormalizedNotReady, // E.13 guard: no real normalized Z / reversed-Z contract yet
    DepthNoValidDsv,
    DepthUnsupportedZpsm,
    DepthOverlapsColorTarget,
    DepthWriteOrCompareUnsupported,
    AlphaTestAfailUnsupported,

    Count
};

const char *GetBlendDepthRejectReasonName(GSDx11BlendDepthRejectReason reason) noexcept;

// Optional diagnostic counters (updated ONLY when diagEnabled == true; hot path is a single bool check).
struct GSDx11BlendDepthDiagCounters
{
    std::array<uint64_t, static_cast<size_t>(GSDx11BlendDepthRejectReason::Count)> counts{};

    void Reset() noexcept
    {
        counts.fill(0ull);
    }

    inline void Record(bool diagEnabled, GSDx11BlendDepthRejectReason reason) noexcept
    {
        if (diagEnabled)
        {
            const size_t idx = static_cast<size_t>(reason);
            if (idx < counts.size())
                ++counts[idx];
        }
    }
};

// Compact hashable key for ID3D11BlendState cache & batch key.
struct GSDx11BlendStateKey
{
    bool blendEnable = false;
    uint8_t srcBlend = static_cast<uint8_t>(D3D11_BLEND_ONE);
    uint8_t dstBlend = static_cast<uint8_t>(D3D11_BLEND_ZERO);
    uint8_t blendOp = static_cast<uint8_t>(D3D11_BLEND_OP_ADD);
    uint8_t srcBlendAlpha = static_cast<uint8_t>(D3D11_BLEND_ONE);
    uint8_t dstBlendAlpha = static_cast<uint8_t>(D3D11_BLEND_ZERO);
    uint8_t blendOpAlpha = static_cast<uint8_t>(D3D11_BLEND_OP_ADD);
    uint8_t renderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    bool operator==(const GSDx11BlendStateKey &o) const noexcept
    {
        return blendEnable == o.blendEnable &&
               srcBlend == o.srcBlend &&
               dstBlend == o.dstBlend &&
               blendOp == o.blendOp &&
               srcBlendAlpha == o.srcBlendAlpha &&
               dstBlendAlpha == o.dstBlendAlpha &&
               blendOpAlpha == o.blendOpAlpha &&
               renderTargetWriteMask == o.renderTargetWriteMask;
    }

    bool operator!=(const GSDx11BlendStateKey &o) const noexcept
    {
        return !(*this == o);
    }
};

struct GSDx11BlendMapping
{
    bool supported = false;
    bool requiresDualSource = false;
    GSDx11BlendDepthRejectReason rejectReason = GSDx11BlendDepthRejectReason::Accepted;
    GSDx11BlendStateKey stateKey{};
    float blendFactor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
};

// Compact hashable key for ID3D11DepthStencilState cache & batch key.
struct GSDx11DepthStateKey
{
    bool depthEnable = false;
    uint8_t depthWriteMask = static_cast<uint8_t>(D3D11_DEPTH_WRITE_MASK_ZERO);
    uint8_t depthFunc = static_cast<uint8_t>(D3D11_COMPARISON_ALWAYS);
    uint8_t pad0 = 0u;

    bool operator==(const GSDx11DepthStateKey &o) const noexcept
    {
        return depthEnable == o.depthEnable &&
               depthWriteMask == o.depthWriteMask &&
               depthFunc == o.depthFunc;
    }

    bool operator!=(const GSDx11DepthStateKey &o) const noexcept
    {
        return !(*this == o);
    }
};

struct GSDx11DepthMapping
{
    bool supported = false;
    bool bypassAlphaTestDiscard = false; // true for ATE=1, ATST=0(NEVER), AFAIL=1(FB_ONLY)
    GSDx11BlendDepthRejectReason rejectReason = GSDx11BlendDepthRejectReason::Accepted;
    GSDx11DepthStateKey stateKey{};
};

struct GSDx11BlendEvalInput
{
    bool enableHwBlend = false;
    bool usingHwRtPath = false;
    bool supportsDualSourceBlend = false;
    bool sourceAlphaProvenLe128 = false; // true only if all vertex/tex alphas are guaranteed <= 0x80
    GSDrawState state{};
};

struct GSDx11DepthEvalInput
{
    bool enableHwDepth = false;
    bool usingHwRtPath = false;
    bool hasValidDsv = false;
    bool zOverlapsColorTarget = false;
    GSDx11DepthConvention depthConvention = GSDx11DepthConvention::Unnormalized_NotReady;
    GSDrawState state{};
};

// Decoded PS2 TEST_1 / TEST_2 fields (exact bit positions per GS specification).
struct GSDecodedTestFields
{
    bool ate = false;
    uint8_t atst = 0u;
    uint8_t aref = 0u;
    uint8_t afail = 0u;
    bool date = false;
    bool datm = false;
    bool zte = false;
    uint8_t ztst = 0u;
};

// Decoded PS2 ALPHA_1 / ALPHA_2 fields.
struct GSDecodedAlphaFields
{
    uint8_t a = 0u;
    uint8_t b = 0u;
    uint8_t c = 0u;
    uint8_t d = 0u;
    uint8_t fix = 0u;
};

GSDecodedTestFields DecodePs2TestReg(uint64_t testReg) noexcept;
GSDecodedAlphaFields DecodePs2AlphaReg(uint64_t alphaReg) noexcept;

// Checks whether all vertices in the batch have a <= 0x80 (for non-textured primitives).
bool AreBatchVertexAlphasLe128(const GSPrimitiveBatch &batch) noexcept;

// Maps PS2 ALPHA register to D3D11 blend state; rejects any unverified/unmappable combo.
GSDx11BlendMapping MapPs2BlendToD3D11(const GSDx11BlendEvalInput &in) noexcept;

// Maps PS2 ZBUF + TEST depth/alpha-fail interaction to D3D11 depth-stencil state.
GSDx11DepthMapping MapPs2DepthToD3D11(const GSDx11DepthEvalInput &in) noexcept;

// Probes D3D11 dual-source blend capability once at device creation.
bool ProbeDualSourceBlendSupport(ID3D11Device *device) noexcept;

// Converts state keys into D3D11 descriptors.
D3D11_BLEND_DESC BuildD3D11BlendDesc(const GSDx11BlendStateKey &key) noexcept;
D3D11_DEPTH_STENCIL_DESC BuildD3D11DepthStencilDesc(const GSDx11DepthStateKey &key) noexcept;

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

=== FILE: src/lib/gs/dx11/gs_dx11_blend_depth.cpp ===
```cpp
#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "gs_dx11_blend_depth.h"

#include <wrl/client.h>

namespace ps2x::gs::dx11
{
namespace
{

constexpr const char *kBlendDepthReasonNames[] = {
    "Accepted",
    "BlendFeatureDisabled",
    "BlendRequiresHwRtPath",
    "BlendPabeUnsupported",
    "BlendReservedSelector3",
    "BlendDestAlphaFactorUnsupported",
    "BlendFixOver128Unsupported",
    "BlendSourceAlphaOver128Risk",
    "BlendEquationUnmappable",
    "BlendDualSourceUnavailable",
    "DepthFeatureDisabled",
    "DepthRequiresHwRtPath",
    "DepthUnnormalizedNotReady",
    "DepthNoValidDsv",
    "DepthUnsupportedZpsm",
    "DepthOverlapsColorTarget",
    "DepthWriteOrCompareUnsupported",
    "AlphaTestAfailUnsupported",
};

static_assert(
    sizeof(kBlendDepthReasonNames) / sizeof(kBlendDepthReasonNames[0]) ==
        static_cast<size_t>(GSDx11BlendDepthRejectReason::Count),
    "kBlendDepthReasonNames must match GSDx11BlendDepthRejectReason::Count");

inline bool IsSupportedHwZpsm(uint8_t zpsm) noexcept
{
    return zpsm == GS_PSM_Z32 || zpsm == GS_PSM_Z24 || zpsm == GS_PSM_Z16 || zpsm == GS_PSM_Z16S;
}

inline uint8_t ComputeColorWriteMaskFromFbmsk(uint32_t fbmsk, uint8_t fpsm) noexcept
{
    uint8_t mask = 0u;
    if ((fbmsk & 0x000000FFu) == 0u)
        mask |= D3D11_COLOR_WRITE_ENABLE_RED;
    if ((fbmsk & 0x0000FF00u) == 0u)
        mask |= D3D11_COLOR_WRITE_ENABLE_GREEN;
    if ((fbmsk & 0x00FF0000u) == 0u)
        mask |= D3D11_COLOR_WRITE_ENABLE_BLUE;
    if (fpsm != GS_PSM_CT24 && (fbmsk & 0xFF000000u) == 0u)
        mask |= D3D11_COLOR_WRITE_ENABLE_ALPHA;
    return mask;
}

inline bool HasPartialByteFbmsk(uint32_t fbmsk) noexcept
{
    const uint32_t b0 = fbmsk & 0x000000FFu;
    const uint32_t b1 = (fbmsk >> 8u) & 0x000000FFu;
    const uint32_t b2 = (fbmsk >> 16u) & 0x000000FFu;
    const uint32_t b3 = (fbmsk >> 24u) & 0x000000FFu;
    const auto isWhole = [](uint32_t b) noexcept { return b == 0x00u || b == 0xFFu; };
    return !(isWhole(b0) && isWhole(b1) && isWhole(b2) && isWhole(b3));
}

inline D3D11_COMPARISON_FUNC MapDepthFunc(uint8_t ztst, GSDx11DepthConvention conv) noexcept
{
    if (ztst == 0u)
        return D3D11_COMPARISON_NEVER;
    if (ztst == 1u)
        return D3D11_COMPARISON_ALWAYS;

    if (conv == GSDx11DepthConvention::ReversedNormalized_SmallerCloser)
    {
        // Reversed-Z: smaller NDC Z is closer, so PS2 GEQUAL(2) -> LESS_EQUAL, GREATER(3) -> LESS.
        return (ztst == 2u) ? D3D11_COMPARISON_LESS_EQUAL : D3D11_COMPARISON_LESS;
    }

    // DirectNormalized_LargerCloser: larger NDC Z is closer, so PS2 GEQUAL(2) -> GREATER_EQUAL.
    return (ztst == 2u) ? D3D11_COMPARISON_GREATER_EQUAL : D3D11_COMPARISON_GREATER;
}

} // namespace

const char *GetBlendDepthRejectReasonName(GSDx11BlendDepthRejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    if (idx < static_cast<size_t>(GSDx11BlendDepthRejectReason::Count))
        return kBlendDepthReasonNames[idx];
    return "Unknown";
}

GSDecodedTestFields DecodePs2TestReg(uint64_t testReg) noexcept
{
    GSDecodedTestFields out{};
    out.ate = (testReg & 0x1ull) != 0ull;
    out.atst = static_cast<uint8_t>((testReg >> 1u) & 0x7ull);
    out.aref = static_cast<uint8_t>((testReg >> 4u) & 0xFFull);
    out.afail = static_cast<uint8_t>((testReg >> 12u) & 0x3ull);
    out.date = ((testReg >> 14u) & 0x1ull) != 0ull;
    out.datm = ((testReg >> 15u) & 0x1ull) != 0ull;
    out.zte = ((testReg >> 16u) & 0x1ull) != 0ull;
    out.ztst = static_cast<uint8_t>((testReg >> 17u) & 0x3ull);
    return out;
}

GSDecodedAlphaFields DecodePs2AlphaReg(uint64_t alphaReg) noexcept
{
    GSDecodedAlphaFields out{};
    out.a = static_cast<uint8_t>(alphaReg & 0x3ull);
    out.b = static_cast<uint8_t>((alphaReg >> 2u) & 0x3ull);
    out.c = static_cast<uint8_t>((alphaReg >> 4u) & 0x3ull);
    out.d = static_cast<uint8_t>((alphaReg >> 6u) & 0x3ull);
    out.fix = static_cast<uint8_t>((alphaReg >> 32u) & 0xFFull);
    return out;
}

bool AreBatchVertexAlphasLe128(const GSPrimitiveBatch &batch) noexcept
{
    const uint8_t count = (batch.vertexCount <= 3u) ? batch.vertexCount : 3u;
    for (uint8_t i = 0u; i < count; ++i)
    {
        if (batch.vertices[i].a > 0x80u)
            return false;
    }
    return true;
}

GSDx11BlendMapping MapPs2BlendToD3D11(const GSDx11BlendEvalInput &in) noexcept
{
    GSDx11BlendMapping out{};
    const uint8_t writeMask =
        ComputeColorWriteMaskFromFbmsk(in.state.context.frame.fbmsk, in.state.context.frame.psm);
    out.stateKey.renderTargetWriteMask = writeMask;

    if (!in.state.prim.abe)
    {
        out.supported = true;
        out.stateKey.blendEnable = false;
        out.rejectReason = GSDx11BlendDepthRejectReason::Accepted;
        return out;
    }

    if (!in.enableHwBlend)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendFeatureDisabled;
        return out;
    }

    if (!in.usingHwRtPath)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendRequiresHwRtPath;
        return out;
    }

    if (in.state.pabe)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendPabeUnsupported;
        return out;
    }

    if (HasPartialByteFbmsk(in.state.context.frame.fbmsk))
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendEquationUnmappable;
        return out;
    }

    const GSDecodedAlphaFields al = DecodePs2AlphaReg(in.state.context.alpha);
    if (al.a == 3u || al.b == 3u || al.c == 3u || al.d == 3u)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendReservedSelector3;
        return out;
    }

    // C == 1 (Ad, destination alpha as weight) is rejected conservatively.
    if (al.c == 1u)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendDestAlphaFactorUnsupported;
        return out;
    }

    // C == 2 (FIX): values > 0x80 imply weight > 1.0, unrepresentable in D3D11 BLEND_FACTOR.
    if (al.c == 2u && al.fix > 0x80u)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendFixOver128Unsupported;
        return out;
    }

    // C == 0 (As): PS2 As=0x80 maps to 1.0; As > 0x80 implies weight > 1.0.
    // Reject if As <= 0x80 is not proven for this batch.
    if (al.c == 0u && !in.sourceAlphaProvenLe128)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendSourceAlphaOver128Risk;
        return out;
    }

    const bool useFix = (al.c == 2u);
    if (useFix)
    {
        const float f = static_cast<float>(al.fix) * (1.0f / 128.0f);
        out.blendFactor[0] = f;
        out.blendFactor[1] = f;
        out.blendFactor[2] = f;
        out.blendFactor[3] = f;
    }

    // Note: when C == 0 (As), PS2 scales As by 2x (0x80 -> 1.0).
    // Dual-source blend lets PS output SV_Target1 = float4(saturate(As * 2.0), ...),
    // keeping SV_Target0.a intact as the real framebuffer alpha written to RT.
    // Without dual-source blend, C == 0 cannot simultaneously write unscaled As to RT alpha
    // and use 2x-scaled As as RGB blend factor when alpha write is enabled.
    const bool writesAlpha = (writeMask & D3D11_COLOR_WRITE_ENABLE_ALPHA) != 0u;
    const bool needsDualSourceForAs = (al.c == 0u);
    if (needsDualSourceForAs && !in.supportsDualSourceBlend)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::BlendDualSourceUnavailable;
        return out;
    }

    const D3D11_BLEND fFactor = useFix ? D3D11_BLEND_BLEND_FACTOR : D3D11_BLEND_SRC1_ALPHA;
    const D3D11_BLEND invFFactor = useFix ? D3D11_BLEND_INV_BLEND_FACTOR : D3D11_BLEND_INV_SRC1_ALPHA;

    auto accept = [&](D3D11_BLEND src, D3D11_BLEND dst, D3D11_BLEND_OP op, bool dualSrc) noexcept -> GSDx11BlendMapping
    {
        out.supported = true;
        out.requiresDualSource = dualSrc;
        out.rejectReason = GSDx11BlendDepthRejectReason::Accepted;
        out.stateKey.blendEnable = true;
        out.stateKey.srcBlend = static_cast<uint8_t>(src);
        out.stateKey.dstBlend = static_cast<uint8_t>(dst);
        out.stateKey.blendOp = static_cast<uint8_t>(op);
        // PS2 alpha blending writes source alpha directly to destination alpha (when not masked).
        out.stateKey.srcBlendAlpha = static_cast<uint8_t>(D3D11_BLEND_ONE);
        out.stateKey.dstBlendAlpha = static_cast<uint8_t>(D3D11_BLEND_ZERO);
        out.stateKey.blendOpAlpha = static_cast<uint8_t>(D3D11_BLEND_OP_ADD);
        (void)writesAlpha;
        return out;
    };

    // PS2 equation: (A - B) * C + D, where 0=Cs, 1=Cd, 2=0.
    // Degenerate case A == B => output is D.
    if (al.a == al.b)
    {
        if (al.d == 0u)
            return accept(D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, false);
        if (al.d == 1u)
            return accept(D3D11_BLEND_ZERO, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, false);
        return accept(D3D11_BLEND_ZERO, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, false);
    }

    // (Cs - Cd) * C + Cd => Cs * C + Cd * (1 - C)  [Standard alpha / FIX lerp]
    if (al.a == 0u && al.b == 1u && al.d == 1u)
        return accept(fFactor, invFFactor, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // (Cs - 0) * C + Cd => Cs * C + Cd * 1         [Additive with factor]
    if (al.a == 0u && al.b == 2u && al.d == 1u)
        return accept(fFactor, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // (0 - Cs) * C + Cd => Cd * 1 - Cs * C         [Subtractive: REV_SUBTRACT]
    if (al.a == 2u && al.b == 0u && al.d == 1u)
        return accept(fFactor, D3D11_BLEND_ONE, D3D11_BLEND_OP_REV_SUBTRACT, needsDualSourceForAs);

    // (Cd - Cs) * C + Cs => Cs * (1 - C) + Cd * C  [Inverse lerp]
    if (al.a == 1u && al.b == 0u && al.d == 0u)
        return accept(invFFactor, fFactor, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // (Cs - 0) * C + 0 => Cs * C + 0
    if (al.a == 0u && al.b == 2u && al.d == 2u)
        return accept(fFactor, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // (Cd - 0) * C + Cs => Cs * 1 + Cd * C
    if (al.a == 1u && al.b == 2u && al.d == 0u)
        return accept(D3D11_BLEND_ONE, fFactor, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // (0 - Cd) * C + Cs => Cs * 1 - Cd * C         [SUBTRACT]
    if (al.a == 2u && al.b == 1u && al.d == 0u)
        return accept(D3D11_BLEND_ONE, fFactor, D3D11_BLEND_OP_SUBTRACT, needsDualSourceForAs);

    // (Cd - 0) * C + 0 => 0 + Cd * C
    if (al.a == 1u && al.b == 2u && al.d == 2u)
        return accept(D3D11_BLEND_ZERO, fFactor, D3D11_BLEND_OP_ADD, needsDualSourceForAs);

    // All remaining combinations (e.g. (Cs - Cd)*C + Cs, (Cs - Cd)*C + 0) fall back to CPU.
    out.rejectReason = GSDx11BlendDepthRejectReason::BlendEquationUnmappable;
    return out;
}

GSDx11DepthMapping MapPs2DepthToD3D11(const GSDx11DepthEvalInput &in) noexcept
{
    GSDx11DepthMapping out{};
    const GSDecodedTestFields test = DecodePs2TestReg(in.state.context.test);
    const GSZbufReg &zbuf = in.state.context.zbuf;

    // E.14: Follow current repository polarity from gs_dx11_eval.cpp:207:
    //   `if (!gs.zbuf.zmask || test.ztst != 1u) reject`
    // i.e. zbuf.zmask == true means depth writes are MASKED (disabled),
    //      zbuf.zmask == false means depth writes are ENABLED.
    // Must be cross-checked against GSCpuBackend before flipping enableHwDepth ON.
    bool depthWriteEnabled = !zbuf.zmask;

    // Check ATE / ATST / AFAIL interaction first.
    bool bypassAlphaDiscard = false;
    if (test.ate)
    {
        if (test.atst == 0u && test.afail == 1u)
        {
            // PS2 ATE=1, ATST=NEVER(0), AFAIL=FB_ONLY(1):
            // Every pixel fails alpha test -> FB_ONLY suppresses Z write while keeping color write
            // (subject to Z test). Maps cleanly to DepthWriteMask = ZERO.
            depthWriteEnabled = false;
            bypassAlphaDiscard = true;
        }
        else if (test.atst == 1u)
        {
            // ATST=ALWAYS(1): alpha test always passes, no AFAIL side effect.
            bypassAlphaDiscard = true;
        }
        else if (test.afail != 0u)
        {
            // AFAIL=1(FB_ONLY with non-trivial ATST), 2(ZB_ONLY), 3(RGB_ONLY) require per-pixel
            // split masks between color and Z; fall back in-order to CPU.
            out.rejectReason = GSDx11BlendDepthRejectReason::AlphaTestAfailUnsupported;
            return out;
        }
    }

    // Fast path (always safe, matches existing baseline): ZTST=ALWAYS(1) and no depth write.
    if (test.ztst == 1u && !depthWriteEnabled)
    {
        out.supported = true;
        out.bypassAlphaTestDiscard = bypassAlphaDiscard;
        out.rejectReason = GSDx11BlendDepthRejectReason::Accepted;
        out.stateKey.depthEnable = false;
        out.stateKey.depthWriteMask = static_cast<uint8_t>(D3D11_DEPTH_WRITE_MASK_ZERO);
        out.stateKey.depthFunc = static_cast<uint8_t>(D3D11_COMPARISON_ALWAYS);
        return out;
    }

    // Any depth write or depth compare beyond (ZTST=ALWAYS, no write) requires HW depth gate.
    if (!in.enableHwDepth)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthFeatureDisabled;
        return out;
    }

    if (!in.usingHwRtPath)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthRequiresHwRtPath;
        return out;
    }

    // E.13 hard guard: NEVER enable DepthEnable=TRUE without real normalized depth + direction contract.
    if (in.depthConvention == GSDx11DepthConvention::Unnormalized_NotReady)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthUnnormalizedNotReady;
        return out;
    }

    if (!in.hasValidDsv)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthNoValidDsv;
        return out;
    }

    if (!IsSupportedHwZpsm(zbuf.psm))
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthUnsupportedZpsm;
        return out;
    }

    if (in.zOverlapsColorTarget)
    {
        out.rejectReason = GSDx11BlendDepthRejectReason::DepthOverlapsColorTarget;
        return out;
    }

    // ZTST=NEVER(0): never passes; suppress depth write safely.
    if (test.ztst == 0u)
    {
        out.supported = true;
        out.bypassAlphaTestDiscard = bypassAlphaDiscard;
        out.rejectReason = GSDx11BlendDepthRejectReason::Accepted;
        out.stateKey.depthEnable = true;
        out.stateKey.depthWriteMask = static_cast<uint8_t>(D3D11_DEPTH_WRITE_MASK_ZERO);
        out.stateKey.depthFunc = static_cast<uint8_t>(D3D11_COMPARISON_NEVER);
        return out;
    }

    // ZTST=ALWAYS(1) with write-only depth, OR ZTST=GEQUAL(2)/GREATER(3) read-only/read-write depth.
    if (test.ztst == 1u || test.ztst == 2u || test.ztst == 3u)
    {
        out.supported = true;
        out.bypassAlphaTestDiscard = bypassAlphaDiscard;
        out.rejectReason = GSDx11BlendDepthRejectReason::Accepted;
        out.stateKey.depthEnable = true;
        out.stateKey.depthWriteMask = static_cast<uint8_t>(
            depthWriteEnabled ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO);
        out.stateKey.depthFunc = static_cast<uint8_t>(MapDepthFunc(test.ztst, in.depthConvention));
        return out;
    }

    out.rejectReason = GSDx11BlendDepthRejectReason::DepthWriteOrCompareUnsupported;
    return out;
}

bool ProbeDualSourceBlendSupport(ID3D11Device *device) noexcept
{
    if (!device)
        return false;

    D3D11_BLEND_DESC desc{};
    desc.AlphaToCoverageEnable = FALSE;
    desc.IndependentBlendEnable = FALSE;
    desc.RenderTarget[0].BlendEnable = TRUE;
    desc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC1_ALPHA;
    desc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
    desc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    desc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    desc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    desc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    Microsoft::WRL::ComPtr<ID3D11BlendState> probeState;
    const HRESULT hr = device->CreateBlendState(&desc, probeState.GetAddressOf());
    return SUCCEEDED(hr) && probeState != nullptr;
}

D3D11_BLEND_DESC BuildD3D11BlendDesc(const GSDx11BlendStateKey &key) noexcept
{
    D3D11_BLEND_DESC desc{};
    desc.AlphaToCoverageEnable = FALSE;
    desc.IndependentBlendEnable = FALSE;
    desc.RenderTarget[0].BlendEnable = key.blendEnable ? TRUE : FALSE;
    desc.RenderTarget[0].SrcBlend = static_cast<D3D11_BLEND>(key.srcBlend);
    desc.RenderTarget[0].DestBlend = static_cast<D3D11_BLEND>(key.dstBlend);
    desc.RenderTarget[0].BlendOp = static_cast<D3D11_BLEND_OP>(key.blendOp);
    desc.RenderTarget[0].SrcBlendAlpha = static_cast<D3D11_BLEND>(key.srcBlendAlpha);
    desc.RenderTarget[0].DestBlendAlpha = static_cast<D3D11_BLEND>(key.dstBlendAlpha);
    desc.RenderTarget[0].BlendOpAlpha = static_cast<D3D11_BLEND_OP>(key.blendOpAlpha);
    desc.RenderTarget[0].RenderTargetWriteMask = key.renderTargetWriteMask;
    return desc;
}

D3D11_DEPTH_STENCIL_DESC BuildD3D11DepthStencilDesc(const GSDx11DepthStateKey &key) noexcept
{
    D3D11_DEPTH_STENCIL_DESC desc{};
    desc.DepthEnable = key.depthEnable ? TRUE : FALSE;
    desc.DepthWriteMask = static_cast<D3D11_DEPTH_WRITE_MASK>(key.depthWriteMask);
    desc.DepthFunc = static_cast<D3D11_COMPARISON_FUNC>(key.depthFunc);
    desc.StencilEnable = FALSE;
    desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
    desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
    return desc;
}

} // namespace ps2x::gs::dx11

#endif // defined(_WIN32)
```

---

### 现有 DX11 文件的落盘补丁

=== FILE: src/lib/gs/dx11/gs_dx11_shaders.h ===
```cpp
// === 增量补丁：在 GSDx11Shaders 中新增双源混合能力探测、Blend/Depth 状态对象缓存与参数级去重 ===
// 需包含：#include "gs_dx11_blend_depth.h" 与 <vector>

public:
    bool InitializeBlendAndDepthStates(ID3D11Device *device) noexcept;
    void ShutdownBlendAndDepthStates() noexcept;

    bool SupportsDualSourceBlend() const noexcept { return supportsDualSourceBlend_; }

    ID3D11BlendState *GetOrCreateBlendState(ID3D11Device *device,
                                            const ps2x::gs::dx11::GSDx11BlendStateKey &key) noexcept;
    ID3D11DepthStencilState *GetOrCreateDepthState(ID3D11Device *device,
                                                   const ps2x::gs::dx11::GSDx11DepthStateKey &key) noexcept;

    // 参数级去重绑定（E.8）：仅在目标状态指针与 blendFactor 完全一致时跳过 OMSet*。
    bool BindBlendAndDepthState(ID3D11Device *device,
                                ID3D11DeviceContext *ctx,
                                const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
                                const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept;

    // 必须在 UnbindAllPipelineResources / 跨路径切换时调用，防止残留缓存状态跳过绑定。
    void InvalidateBoundBlendDepthCache() noexcept;

private:
    struct BlendCacheEntry
    {
        ps2x::gs::dx11::GSDx11BlendStateKey key{};
        Microsoft::WRL::ComPtr<ID3D11BlendState> state;
    };

    struct DepthCacheEntry
    {
        ps2x::gs::dx11::GSDx11DepthStateKey key{};
        Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
    };

    bool supportsDualSourceBlend_ = false;
    std::vector<BlendCacheEntry> blendStateCache_;
    std::vector<DepthCacheEntry> depthStateCache_;

    ID3D11BlendState *boundBlendState_ = nullptr;
    float boundBlendFactor_[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    ID3D11DepthStencilState *boundDepthState_ = nullptr;
    bool boundOmStatesValid_ = false;
```

=== FILE: src/lib/gs/dx11/gs_dx11_shaders.cpp ===
```cpp
// === 完整落盘函数块：加入 gs_dx11_shaders.cpp ===
// 在既有 GSDx11Shaders::Initialize(device) 中调用 InitializeBlendAndDepthStates(device)，
// 在 Shutdown() 中调用 ShutdownBlendAndDepthStates()。

bool GSDx11Shaders::InitializeBlendAndDepthStates(ID3D11Device *device) noexcept
{
    ShutdownBlendAndDepthStates();
    if (!device)
        return false;

    supportsDualSourceBlend_ = ps2x::gs::dx11::ProbeDualSourceBlendSupport(device);
    blendStateCache_.reserve(16u);
    depthStateCache_.reserve(8u);
    return true;
}

void GSDx11Shaders::ShutdownBlendAndDepthStates() noexcept
{
    InvalidateBoundBlendDepthCache();
    blendStateCache_.clear();
    depthStateCache_.clear();
    supportsDualSourceBlend_ = false;
}

ID3D11BlendState *GSDx11Shaders::GetOrCreateBlendState(
    ID3D11Device *device,
    const ps2x::gs::dx11::GSDx11BlendStateKey &key) noexcept
{
    for (const auto &entry : blendStateCache_)
    {
        if (entry.key == key)
            return entry.state.Get();
    }
    if (!device)
        return nullptr;

    const D3D11_BLEND_DESC desc = ps2x::gs::dx11::BuildD3D11BlendDesc(key);
    Microsoft::WRL::ComPtr<ID3D11BlendState> state;
    if (FAILED(device->CreateBlendState(&desc, state.GetAddressOf())) || !state)
        return nullptr;

    ID3D11BlendState *raw = state.Get();
    blendStateCache_.push_back(BlendCacheEntry{key, std::move(state)});
    return raw;
}

ID3D11DepthStencilState *GSDx11Shaders::GetOrCreateDepthState(
    ID3D11Device *device,
    const ps2x::gs::dx11::GSDx11DepthStateKey &key) noexcept
{
    for (const auto &entry : depthStateCache_)
    {
        if (entry.key == key)
            return entry.state.Get();
    }
    if (!device)
        return nullptr;

    const D3D11_DEPTH_STENCIL_DESC desc = ps2x::gs::dx11::BuildD3D11DepthStencilDesc(key);
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> state;
    if (FAILED(device->CreateDepthStencilState(&desc, state.GetAddressOf())) || !state)
        return nullptr;

    ID3D11DepthStencilState *raw = state.Get();
    depthStateCache_.push_back(DepthCacheEntry{key, std::move(state)});
    return raw;
}

bool GSDx11Shaders::BindBlendAndDepthState(
    ID3D11Device *device,
    ID3D11DeviceContext *ctx,
    const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
    const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept
{
    if (!device || !ctx || !blendMap.supported || !depthMap.supported)
        return false;

    ID3D11BlendState *bs = GetOrCreateBlendState(device, blendMap.stateKey);
    ID3D11DepthStencilState *ds = GetOrCreateDepthState(device, depthMap.stateKey);
    if (!bs || !ds)
        return false;

    const bool factorSame =
        boundBlendFactor_[0] == blendMap.blendFactor[0] &&
        boundBlendFactor_[1] == blendMap.blendFactor[1] &&
        boundBlendFactor_[2] == blendMap.blendFactor[2] &&
        boundBlendFactor_[3] == blendMap.blendFactor[3];

    if (!boundOmStatesValid_ || boundBlendState_ != bs || !factorSame)
    {
        ctx->OMSetBlendState(bs, blendMap.blendFactor, 0xFFFFFFFFu);
        boundBlendState_ = bs;
        boundBlendFactor_[0] = blendMap.blendFactor[0];
        boundBlendFactor_[1] = blendMap.blendFactor[1];
        boundBlendFactor_[2] = blendMap.blendFactor[2];
        boundBlendFactor_[3] = blendMap.blendFactor[3];
    }

    if (!boundOmStatesValid_ || boundDepthState_ != ds)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
        boundDepthState_ = ds;
    }

    boundOmStatesValid_ = true;
    return true;
}

void GSDx11Shaders::InvalidateBoundBlendDepthCache() noexcept
{
    boundBlendState_ = nullptr;
    boundDepthState_ = nullptr;
    boundBlendFactor_[0] = 0.0f;
    boundBlendFactor_[1] = 0.0f;
    boundBlendFactor_[2] = 0.0f;
    boundBlendFactor_[3] = 0.0f;
    boundOmStatesValid_ = false;
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_eval.cpp ===
```cpp
// === 完整替换块 1：替换原第 207 行深度门 `if (!gs.zbuf.zmask || test.ztst != 1u)` ===
{
    ps2x::gs::dx11::GSDx11DepthEvalInput depthIn{};
    depthIn.enableHwDepth = evalCtx.enableHwDepth;
    depthIn.usingHwRtPath = evalCtx.usingHwRtPath;
    depthIn.hasValidDsv = evalCtx.hasValidDsv;
    depthIn.zOverlapsColorTarget = evalCtx.zOverlapsColorTarget;
    depthIn.depthConvention = evalCtx.depthConvention;
    depthIn.state = st;

    const ps2x::gs::dx11::GSDx11DepthMapping depthMap =
        ps2x::gs::dx11::MapPs2DepthToD3D11(depthIn);
    if (evalCtx.diagCounters)
    {
        evalCtx.diagCounters->Record(evalCtx.diagEnabled, depthMap.rejectReason);
    }
    if (!depthMap.supported)
    {
        return Reject(GSDx11RejectReason::ZWriteOrTest);
    }
    result.depthMapping = depthMap;
}

// === 完整替换块 2：替换原第 227-238 行混合准入 ===
{
    ps2x::gs::dx11::GSDx11BlendEvalInput blendIn{};
    blendIn.enableHwBlend = evalCtx.enableHwBlend;
    blendIn.usingHwRtPath = evalCtx.usingHwRtPath;
    blendIn.supportsDualSourceBlend = evalCtx.supportsDualSourceBlend;
    // 无纹理时直接检查批次内顶点的 a <= 0x80；带纹理时在未证明纹素 Alpha <= 0x80 前保守置 false。
    blendIn.sourceAlphaProvenLe128 =
        (!st.prim.tme) && ps2x::gs::dx11::AreBatchVertexAlphasLe128(batch);
    blendIn.state = st;

    const ps2x::gs::dx11::GSDx11BlendMapping blendMap =
        ps2x::gs::dx11::MapPs2BlendToD3D11(blendIn);
    if (evalCtx.diagCounters)
    {
        evalCtx.diagCounters->Record(evalCtx.diagEnabled, blendMap.rejectReason);
    }
    if (!blendMap.supported)
    {
        return Reject(GSDx11RejectReason::AbeUnsupported);
    }
    result.blendMapping = blendMap;
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// === 完整替换块：PrepareEvalContext（替换原第 179 行 `ctx.enableHwBlend = false;`） ===
// 需在 GSDx11Config 中新增默认 OFF 的两项配置：
//   bool enableHwBlend = false; // 环境变量 PS2X_DX11_HW_BLEND=1 开启
//   bool enableHwDepth = false; // 环境变量 PS2X_DX11_HW_DEPTH=1 开启
// 并在 GSDx11Backend 中持有：
//   ps2x::gs::dx11::GSDx11BlendDepthDiagCounters blendDepthDiag_{};
//   ps2x::gs::dx11::GSDx11DepthConvention activeDepthConvention_ =
//       ps2x::gs::dx11::GSDx11DepthConvention::Unnormalized_NotReady;

void GSDx11Backend::PopulateBlendDepthEvalContextLocked(GSDx11EvalContext &ctx,
                                                        bool usingHwRtPath,
                                                        bool hasValidDsv,
                                                        bool zOverlapsColorTarget) noexcept
{
    ctx.usingHwRtPath = usingHwRtPath;
    ctx.hasValidDsv = hasValidDsv;
    ctx.zOverlapsColorTarget = zOverlapsColorTarget;

    // 混合放开走配置 + 能力探测（新路径默认 OFF；双源能力由 Device 实测，不硬假设）。
    ctx.enableHwBlend = cfg_.enableHwBlend && usingHwRtPath;
    ctx.supportsDualSourceBlend = shaders_ ? shaders_->SupportsDualSourceBlend() : false;

    // 深度门放宽走配置 + 真实归一化深度前提（未完成 0..1 归一化与反深度约定前保持 Unnormalized_NotReady）。
    ctx.enableHwDepth = cfg_.enableHwDepth && usingHwRtPath && hasValidDsv;
    ctx.depthConvention = activeDepthConvention_;

    ctx.diagEnabled = cfg_.diagEnabled;
    ctx.diagCounters = cfg_.diagEnabled ? &blendDepthDiag_ : nullptr;
}

// === 在批次 Draw 前调用（HW_RT 路径），将评估得到的 blendMapping / depthMapping 绑定到 OM ===
bool GSDx11Backend::BindBlendAndDepthForBatchLocked(
    const ps2x::gs::dx11::GSDx11BlendMapping &blendMap,
    const ps2x::gs::dx11::GSDx11DepthMapping &depthMap) noexcept
{
    if (!device_ || !device_->Device() || !device_->Context() || !shaders_)
        return false;
    return shaders_->BindBlendAndDepthState(
        device_->Device(), device_->Context(), blendMap, depthMap);
}
```

=== FILE: CMakeLists.txt ===
```cmake
# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_blend_depth.cpp ===
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_blend_depth.cpp
    )
endif()
```

---

### 未验证 / 风险

1. **未实机编译与实测（HD 4400 / MSVC）**：以上代码未在目标仓库实际编译或运行，未验证 `ProbeDualSourceBlendSupport` 在 HD 4400（驱动 `20.19.15.4531`）上的实测返回值，也未验证开启 `PS2X_DX11_HW_BLEND=1` / `PS2X_DX11_HW_DEPTH=1` 后的画面像素一致性与 `guest_flip_hz` p95/p99 变化。
2. **ZMSK 位极性核实（第 E.14，资料中未见 `GSCpuBackend` 原文，需自行验证）**：当前代码按 `gs_dx11_eval.cpp:207` 的现状（`zbuf.zmask == true` 表示屏蔽写深度）实现；上游证据文件记载的位约定与此相反。落地并开启 `enableHwDepth` 前，必须核对 `GSCpuBackend` 对 `GSZbufReg::zmask` 的真实判定，否则深度写开关会完全反相。
3. **反深度前提与着色器 Z 归一化（要求 3 / 第 E.13）**：
   - `activeDepthConvention_` 当前默认保持 `Unnormalized_NotReady`，因此所有需要 `DepthEnable = TRUE` 的组合（含只写深度、`GEQUAL/GREATER`、`ATE=1/ATST=0/AFAIL=1` 配合 `GEQUAL/GREATER`）在 HW_RT 顶点着色器尚未实现真实 0..1 深度归一化并明确采用直向还是反深度（`1.0 - zNorm`）前，均会返回 `DepthUnnormalizedNotReady` 并保序回退 CPU。
   - 一旦 HW_RT 顶点着色器补齐真实 Z 归一化，必须确保顶点着色器的方向与 `activeDepthConvention_` 严格一致（未反深度时用 `DirectNormalized_LargerCloser`，已反深度时用 `ReversedNormalized_SmallerCloser`），否则 `GEQUAL/GREATER` 遮挡方向会完全反转。
4. **双源混合像素着色器输出（`SV_Target1`）**：`MapPs2BlendToD3D11` 在 `C == 0 (As)` 时使用 `D3D11_BLEND_SRC1_ALPHA` / `D3D11_BLEND_INV_SRC1_ALPHA` 以兼顾 PS2 2× Alpha 权重与真实目标 Alpha 写入；落地时需确认 HW_RT 像素着色器同步输出 `float4 blendWeight : SV_Target1`（`a = saturate(srcAlpha * 255.0 / 128.0)`），否则 `SRC1_ALPHA` 会读到未定义值。
5. **仍保序回退 CPU 的组合（设计如此，不硬凑）**：
   - `C == 1 (Ad)`、`C == 2 && FIX > 0x80`、`C == 0` 且带纹理/顶点 `As > 0x80`、选择子为 `3`、`PABE == true`、非整字节 `fbmsk`、以及无法单 Pass 映射的 `(A, B, C, D)` 方程（如 `(Cs - Cd)*C + Cs`）。
   - `ATE == 1` 且 `AFAIL == 2 (ZB_ONLY)` / `3 (RGB_ONLY)` 或 `ATST != 0 && ATST != 1 && AFAIL == 1 (FB_ONLY)`（需逐像素分离颜色与深度掩码）。
   - 深度缓冲与颜色缓冲页重叠（`zOverlapsColorTarget`）。
6. **合批状态键接入（第 E.2，需同步核对修复 #2 的 `GSDx11BatchKey`）**：落地时必须把 `GSDx11BlendStateKey`、`blendFactor`（量化为 `fix`）与 `GSDx11DepthStateKey` 并入 `GSDx11BatchKey` 相等判定，确保同一 Draw 内绝不混入两套 OM 混合或深度状态。
WebChannel 会话已建立并关闭 (SID=HLnVSY...ynLw)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_71e169bbf4904042 responseId=rc_0d90b831cef7d765
生成遥测: 出 11.9K tok · 解码 152.3 t/s (峰值 360) · 端到端 94.9 t/s · 首字 35.3s · 总 120.3s
