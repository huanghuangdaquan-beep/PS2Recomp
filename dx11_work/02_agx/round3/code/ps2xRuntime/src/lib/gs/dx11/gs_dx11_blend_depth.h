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