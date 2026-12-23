// === 完整辅助函数：将修复 #3（纹理）与修复 #3b（混合/深度）的细分拒绝原因精确映射回既有 GSDx11RejectReason ===
// 保证 eval.cpp 中所有拒绝分支均落入 kReasonNames 28 个枚举槽，且不改变原有拒绝语义。

GSDx11RejectReason MapTexRejectToEvalReason(ps2x::gs::dx11::GSDx11TexRejectCode code) noexcept
{
    switch (code)
    {
    case ps2x::gs::dx11::GSDx11TexRejectCode::FeatureDisabled:
        return GSDx11RejectReason::TextureEnabled;
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedTexPsm:
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClutPsm:
        return GSDx11RejectReason::TexPsm;
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClutStorageMode:
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClampMode:
    case ps2x::gs::dx11::GSDx11TexRejectCode::MipmapUnsupported:
    case ps2x::gs::dx11::GSDx11TexRejectCode::InvalidTexDimensions:
        return GSDx11RejectReason::TexCfgBad;
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsHwOwnedOrActiveBatch:
    case ps2x::gs::dx11::GSDx11TexRejectCode::ClutOverlapsWriteTarget:
        return GSDx11RejectReason::TexHwOwnedOverlap;
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsFramebuffer:
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsDepthBuffer:
        return GSDx11RejectReason::TexBatchOverlap;
    case ps2x::gs::dx11::GSDx11TexRejectCode::Accepted:
    default:
        return GSDx11RejectReason::Ok;
    }
}

GSDx11RejectReason MapBlendDepthRejectToEvalReason(ps2x::gs::dx11::GSDx11BlendDepthRejectReason reason) noexcept
{
    switch (reason)
    {
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendPabeUnsupported:
        return GSDx11RejectReason::Pabe;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendDualSourceUnavailable:
        return GSDx11RejectReason::CapabilityMissing;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendFeatureDisabled:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendRequiresHwRtPath:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendReservedSelector3:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendDestAlphaFactorUnsupported:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendFixOver128Unsupported:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendSourceAlphaOver128Risk:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendEquationUnmappable:
        return GSDx11RejectReason::AbeUnsupported;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthUnsupportedZpsm:
        return GSDx11RejectReason::ZPsm;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::AlphaTestAfailUnsupported:
        return GSDx11RejectReason::AfailNotKeep;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthNoValidDsv:
        return GSDx11RejectReason::CapabilityMissing;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthFeatureDisabled:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthRequiresHwRtPath:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthUnnormalizedNotReady:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthOverlapsColorTarget:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthWriteOrCompareUnsupported:
        return GSDx11RejectReason::ZWriteOrTest;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::Accepted:
    default:
        return GSDx11RejectReason::Ok;
    }
}