生效配置: 模型=4 Neon (pro) [e6fa609c3fa255c0] | effort=max (DEEP_THINK) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] Generating GS DX11 evaluation C++ source files
[Agent 状态] Generating gs_dx11_eval.h and gs_dx11_eval.cpp
[思考] 审查 gs_dx11_eval 文件代码以保证规范完整
模型输出:
### 1. `ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h`

```cpp
// File: ps2xRuntime/include/runtime/gs/dx11/gs_dx11_eval.h
#pragma once

#include "runtime/gs/dx11/gs_dx11_pages.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/gs_types.h"

#include <cstdint>

// 与 D3D11 枚举值 1:1 对齐，避免公有头文件引入 <d3d11.h>/<windows.h> 引发 raylib 符号冲突
enum class GSDx11BlendOp : uint32_t
{
    Add = 1u,         // D3D11_BLEND_OP_ADD
    Subtract = 2u,    // D3D11_BLEND_OP_SUBTRACT
    RevSubtract = 3u, // D3D11_BLEND_OP_REV_SUBTRACT
};

enum class GSDx11BlendFactor : uint32_t
{
    Zero = 1u,           // D3D11_BLEND_ZERO
    One = 2u,            // D3D11_BLEND_ONE
    SrcAlpha = 5u,       // D3D11_BLEND_SRC_ALPHA
    InvSrcAlpha = 6u,    // D3D11_BLEND_INV_SRC_ALPHA
    BlendFactor = 14u,   // D3D11_BLEND_BLEND_FACTOR
    InvBlendFactor = 15u,// D3D11_BLEND_INV_BLEND_FACTOR
    Src1Alpha = 18u,     // D3D11_BLEND_SRC1_ALPHA
    InvSrc1Alpha = 19u,  // D3D11_BLEND_INV_SRC1_ALPHA
};

enum class GSDx11ComparisonFunc : uint32_t
{
    Never = 1u,        // D3D11_COMPARISON_NEVER
    Greater = 5u,      // D3D11_COMPARISON_GREATER
    GreaterEqual = 7u, // D3D11_COMPARISON_GREATER_EQUAL
    Always = 8u,       // D3D11_COMPARISON_ALWAYS
};

enum class GSDx11PathMode : uint8_t
{
    UavM1 = 0,
    HwRtExperimental = 1,
};

enum class GSDx11RejectReason : uint8_t
{
    Ok = 0,
    DeviceUnready,
    PrimType,
    ScissorInvalid,
    FbPsm,
    FbMskNonzero,
    ScanmskActive,
    ZPsm,
    ZWriteOrTest,
    Date,
    Ate,
    AfailNotKeep,
    Pabe,
    Fba,
    Fge,
    Dthe,
    ColclampMask,
    Aa1,
    AbeUnsupported,
    TexPsm,
    TexCfgBad,
    TexHwOwnedOverlap,
    TexBatchOverlap,
    DegenerateOrCulled,
    CapabilityMissing,
    MixedState,
    BboxOverlap,
};

const char *RejectReasonName(GSDx11RejectReason reason) noexcept;

struct GSDx11Bbox
{
    int32_t minX = 0;
    int32_t minY = 0;
    int32_t maxX = -1;
    int32_t maxY = -1;
    bool valid = false;
};

struct GSDx11EvalContext
{
    GSDx11PathMode mode = GSDx11PathMode::UavM1;
    bool dxReady = false;
    bool deviceLost = false;
    bool supportsDualSourceBlend = false;
    bool enableHwBlend = false; // 一期默认 false，待实测风险闭环后再放开
    bool hasZ = false;

    uint32_t fbp = 0;
    uint32_t fbw = 0;
    uint8_t psm = 0;
    uint32_t zbp = 0;
    uint8_t zpsm = 0;
    uint16_t scX0 = 0;
    uint16_t scX1 = 0;
    uint16_t scY0 = 0;
    uint16_t scY1 = 0;

    GSDx11PageSet batchColorPages{};
    GSDx11PageSet batchZPages{};
    GSDx11PageSet gpuColorPages{};
    GSDx11PageSet gpuZPages{};
};

struct GSDx11EvalResult
{
    bool accepted = false;
    GSDx11RejectReason reason = GSDx11RejectReason::Ok;

    const char *ReasonName() const noexcept { return RejectReasonName(reason); }
};

struct GSDx11BlendMapping
{
    bool supported = false;
    GSDx11BlendOp blendOp = GSDx11BlendOp::Add;
    GSDx11BlendFactor srcBlend = GSDx11BlendFactor::SrcAlpha;
    GSDx11BlendFactor destBlend = GSDx11BlendFactor::InvSrcAlpha;
    float blendFactor = 0.0f;
    bool dualSource = false;
};

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept;
bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept;
GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept;
bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept;

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128 = false) noexcept;

// 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept;
```

### 2. `ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp`

```cpp
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
#include "runtime/gs/dx11/gs_dx11_eval.h"

#include <algorithm>
#include <cmath>

namespace
{
bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental)
    {
        return psm == GS_PSM_CT32;
    }
    return psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S;
}

bool IsSupportedZPsm(uint8_t psm) noexcept
{
    return psm == GS_PSM_Z32 || psm == GS_PSM_Z24;
}

bool IsSupportedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_CT24:
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_T8:
    case GS_PSM_T4:
    case GS_PSM_T8H:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

uint32_t EffectiveFbMask(uint8_t psm, uint32_t fbmsk) noexcept
{
    if (psm == GS_PSM_CT24) return fbmsk & 0x00FFFFFFu;
    if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S) return fbmsk & 0x80F8F8F8u;
    return fbmsk;
}

GSDx11PageSet EstimateTexPages(const GSTex0Reg &tex0, uint16_t texW, uint16_t texH) noexcept
{
    const uint32_t baseByte = tex0.tbp0 * 256u;
    const uint32_t stridePx = std::max<uint32_t>(static_cast<uint32_t>(tex0.tbw) * 64u, texW);
    const uint32_t totalPx = stridePx * static_cast<uint32_t>(texH);
    uint32_t sizeBytes = 0u;
    switch (tex0.psm)
    {
    case GS_PSM_T4:
        sizeBytes = (totalPx + 1u) / 2u;
        break;
    case GS_PSM_T8:
        sizeBytes = totalPx;
        break;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
        sizeBytes = totalPx * 2u;
        break;
    default:
        sizeBytes = totalPx * 4u;
        break;
    }
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept
{
    return GSDx11EvalResult{false, r};
}
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    switch (reason)
    {
    case GSDx11RejectReason::Ok: return "OK";
    case GSDx11RejectReason::DeviceUnready: return "DEVICE_UNREADY";
    case GSDx11RejectReason::PrimType: return "PRIM_TYPE";
    case GSDx11RejectReason::ScissorInvalid: return "SCISSOR_INVALID";
    case GSDx11RejectReason::FbPsm: return "FB_PSM";
    case GSDx11RejectReason::FbMskNonzero: return "FBMSK_NONZERO";
    case GSDx11RejectReason::ScanmskActive: return "SCANMSK_ACTIVE";
    case GSDx11RejectReason::ZPsm: return "Z_PSM";
    case GSDx11RejectReason::ZWriteOrTest: return "Z_WRITE_OR_TEST";
    case GSDx11RejectReason::Date: return "DATE";
    case GSDx11RejectReason::Ate: return "ATE";
    case GSDx11RejectReason::AfailNotKeep: return "AFAIL_NOT_KEEP";
    case GSDx11RejectReason::Pabe: return "PABE";
    case GSDx11RejectReason::Fba: return "FBA";
    case GSDx11RejectReason::Fge: return "FGE";
    case GSDx11RejectReason::Dthe: return "DTHE";
    case GSDx11RejectReason::ColclampMask: return "COLCLAMP_MASK";
    case GSDx11RejectReason::Aa1: return "AA1";
    case GSDx11RejectReason::AbeUnsupported: return "ABE_UNSUPPORTED";
    case GSDx11RejectReason::TexPsm: return "TEX_PSM";
    case GSDx11RejectReason::TexCfgBad: return "TEX_CFG_BAD";
    case GSDx11RejectReason::TexHwOwnedOverlap: return "TEX_HW_OWNED_OVERLAP";
    case GSDx11RejectReason::TexBatchOverlap: return "TEX_BATCH_OVERLAP";
    case GSDx11RejectReason::DegenerateOrCulled: return "DEGENERATE_OR_CULLED";
    case GSDx11RejectReason::CapabilityMissing: return "CAPABILITY_MISSING";
    case GSDx11RejectReason::MixedState: return "MIXED_STATE";
    case GSDx11RejectReason::BboxOverlap: return "BBOX_OVERLAP";
    default: return "UNKNOWN";
    }
}

GSDx11Bbox computePrimBbox(const GSPrimitiveBatch &batch) noexcept
{
    GSDx11Bbox box{};
    if (batch.vertexCount < 3u) return box;

    // 【实现待定】核实 gs_frontend 是否已对 GSVertex::x/y 减去 xyoffset
    const auto &v0 = batch.vertices[0];
    const auto &v1 = batch.vertices[1];
    const auto &v2 = batch.vertices[2];
    if (!std::isfinite(v0.x) || !std::isfinite(v0.y) ||
        !std::isfinite(v1.x) || !std::isfinite(v1.y) ||
        !std::isfinite(v2.x) || !std::isfinite(v2.y))
    {
        return box;
    }

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const float fMinX = std::min({v0.x, v1.x, v2.x});
    const float fMaxX = std::max({v0.x, v1.x, v2.x});
    const float fMinY = std::min({v0.y, v1.y, v2.y});
    const float fMaxY = std::max({v0.y, v1.y, v2.y});

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(fMinX)), static_cast<int32_t>(sc.x0));
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(fMaxX)), static_cast<int32_t>(sc.x1));
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(fMinY)), static_cast<int32_t>(sc.y0));
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(fMaxY)), static_cast<int32_t>(sc.y1));
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    if (!a.valid || !b.valid) return false;
    return a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1)
    {
        return false;
    }
    if (a.hasZ != b.hasZ) return false;
    if (a.hasZ && (a.zbp != b.zbp || a.zpsm != b.zpsm)) return false;
    return true;
}

GSDx11BlendMapping mapBlend(const GSPrimReg &prim,
                            const GSDecodedAlphaReg &alpha,
                            bool supportsDualSource,
                            bool alphaMayExceed128) noexcept
{
    GSDx11BlendMapping out{};
    if (!prim.abe)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::One;
        out.destBlend = GSDx11BlendFactor::Zero;
        return out;
    }

    // C==1(Ad) 或任一选择子==3 强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u)
    {
        return out;
    }

    // FIX > 0x80 或 As > 128 强制回退
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 需双源支持方可映射
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        if (!supportsDualSource) return out;
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = GSDx11BlendFactor::Src1Alpha;
        out.destBlend = GSDx11BlendFactor::InvSrc1Alpha;
        out.dualSource = true;
        return out;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        out.supported = true;
        out.blendOp = GSDx11BlendOp::Add;
        out.srcBlend = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;
        out.destBlend = GSDx11BlendFactor::One;
        out.dualSource = supportsDualSource;
        return out;
WebChannel 会话已建立并关闭 (SID=UZ5vmj...ULaQ)
执行阶段: ROUTED -> STREAMING
实际响应模型: Neon
会话坐标: conversationId=c_3f8e1cee3bcf9228 requestId=r_09ea1c3e25821a43 responseId=rc_1f14e95f2852cde7
生成遥测: 出 3.4K tok · 解码 151.0 t/s (峰值 196) · 端到端 65.6 t/s · 首字 24.2s · 总 51.5s
