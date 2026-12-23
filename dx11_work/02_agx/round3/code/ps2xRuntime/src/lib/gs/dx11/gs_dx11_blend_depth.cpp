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