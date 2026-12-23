# 背景与硬约束（每问共用）

## 项目与接口
- C++20，Windows；图形两条路径：WGL / OpenGL 3.3–4.3，以及 Direct3D 11。
- 仓库 GS 后端接口（16 个纯虚方法，逐字以仓库 `ps2xRuntime/include/runtime/gs/gs_backend.h` 为准）：
  - `void Initialize(uint8_t *vram, uint32_t vramSize)`
  - `void Reset()`
  - `void Submit(const GSPrimitiveBatch &batch)`
  - `void LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)`
  - `void BeginTransfer(const GSTransferCommand &command)`
  - `void UploadImage(const uint8_t *data, uint32_t sizeBytes)`
  - `void Flush()`
  - `void TextureFlush()`
  - `void Sync(GSSyncReason reason)`
  - `PresentationFrame Present(const GSPresentationRequest &request)`
  - `bool ClearFramebuffer(const GSContext &context, uint32_t rgba)`
  - `uint32_t ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)`
  - `uint32_t ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const`
  - `void WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)`
  - `void SnapshotVram(std::vector<uint8_t> &out) const`
  - `GSTransferSnapshot GetTransferSnapshot() const`
- GSMem swizzle / PSM 寻址函数在 `ps2xRuntime/src/lib/gs/`（`ps2_gs_memory.cpp`、`ps2_gs_psmct32.h` / `psmct24.h` / `psmct16.h` / `psmct16s.h` / `psmz32.h` / `psmz24.h` 等；`TargetPixelOffset`、`BlockOffset`、`ReadCT32/WriteCT32/ReadCT24/...` 签名以头文件为准）。

## 目标硬件（性能与能力分级口径，禁止脱离此口径给优化）
- CPU：Intel Core i3-4170（Haswell，2C4T，3.70GHz），无 AVX-512；AVX2 仅作 opt-in 探针（CPUID.7 EBX bit5），基线 x86-64-v2。
- 核显：Intel HD Graphics 4400（GL 4.3，驱动 20.19.15.4531）；无独显。
- 内存：12GB DDR3-1333，UMA，显存/系统共享带宽约 20.8GB/s。
- 前端 raylib 5.5。

## 通用性 / 红线
- 禁止游戏名、特定 VRAM 地址、特定图元序列、特定纹理尺寸的特化捷径；任何硬编码只允许是能力探测开关或 CPU 回退路径。
- 必须保留能力探测、CPU 回退、旧路径开关（config 字段/env kill-switch）；新路径默认行为要与现有保守口径一致。
- 已被证伪、不得重做的方向：std140 UBO 替代 glUniform；跨 CLUT 合批；TEXFLUSH 当 no-op；一刀切过滤透明混合；简单复用 TexSubImage2D 当优化；64KiB 批量推 stage；空闲自旋改睡眠；VU1 preserve_none；-O1 PGO；FSR 锐化；FRAME_LATENCY=2。
- 位口径以当前仓库源码为准：ZMSK 极性见 DX11 eval（`if (!gs.zbuf.zmask || test.ztst != 1u) reject`），上游相反证据位约定不得照搬；反深度归一化未完成前，GEQUAL/GREATER 不套用。

## 交付格式要求（严格遵守）
- 给完整文件时：逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，代码块语言标注 `cpp` / `h` / `hlsl` / `c`；不省略头文件 include、成员声明、常量与注释。
- 给函数级补丁时：标明落点（文件、函数、插入/替换位置），给完整函数体或完整替换片段，不要用"其余省略"。
- 每条补丁必须能对照现有接口签名落地；若依赖新配置项，给出字段定义与默认值/env 名。
- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。


# Q1（R6-D1）DX11 compare A_Solid 残差 253：边覆盖 / 重心口径根因与完整修复补丁

## 已核对的自检数字（HEAD 0681ef2，`dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp` 实跑日志）

原始日志行：
```
[gs:prim] idx=0 type=3 tme=0 abe=0 fst=0 ctxt=0 fbp=0 fbw=4 psm=0x0 tex0=(tbp0=0 tbw=0 psm=0x0 tw=0 th=0 tcc=0 tfx=0 cbp=0 cpsm=0x0 csm=0 csa=0) texclut=(cbw=0 cou=0 cov=0) ofx=0 ofy=0 scissor=(0,0)-(255,255) test=0x30000 alpha=0x0 v0=(100,100) uv0=(0,0) stq0=(0,0,1) v1=(140,100) uv1=(0,0) stq1=(0,0,1) v2=(120,140) uv2=(0,0) stq2=(0,0,1) rgba0=(255,60,60,255) rgba1=(255,60,60,255) rgba2=(255,60,60,255)
[dx11-compare] A_Solid: dxActive=1 lost=0 accepted=1 fallback=0 diff=253/65536 firstDiff=(138,102) cpu=0xFF3C3CFF dx=0xFF3C3CFF | cpuOnly=253 dxOnly=0 bothDiffColor=0 bothSame=547 snapMismatch=0 cpuOnlyBbox=[114,102..138,138] -> DIFF
```

- 图元：type=3 三角形，v0=(100,100)、v1=(140,100)、v2=(120,140)，纯色 RGBA(255,60,60,255)，tme=0、abe=0；fbp=0、fbw=4、psm=CT32；zbuf=Z32、zmask=1、ztst=Always；scissor 0..255。
- 结果口径：dxActive=1、accepted=1、fallback=0；diff=253/65536；firstDiff=(138,102)，cpu 与 dx 同色 0xFF3C3CFF（纯覆盖差异，无颜色偏差）；**cpuOnly=253、dxOnly=0、bothDiffColor=0、bothSame=547**；cpuOnlyBbox=[114,102..138,138]；snapMismatch=0。
- 含义：CPU 覆盖而 GPU 未覆盖 253 像素；GPU 覆盖的 547 像素颜色全部一致；无纹理镜像/采样色偏。即 CPU 覆盖 800（547+253）vs GPU 覆盖 547，缺口在三角形边缘带。

## 现状源码（原样贴入，逐字为准；行号以贴入文件为准）


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_eval.cpp
// 版本：v2（来源：第 29 轮结论 r_c5f0a34c1f2f41a6/rc_a37b293a1fad4530，4 Neon；按 B1/B2/B3/B4 落地）
// 相对 v1：
//   B1(A5) 深度门收窄：M1/HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)；
//   B2(A6) M1 UAV 不写深度；写 Z 收窄到二期 HW_RT（PS 输出 SV_Depth=float(zv)/16777216.0）；
//   B3     alphaOver128 初值由 tme 误取改为 false，逐顶点判 a>128；
//   B4     A2 tme 早拒保留；dual-source 单 RTV、ATST 整数比较口径保留。
// v1 来源：reply_08（r_38d48eb1817d208b/rc_75565f37b87333d6）+ reply_26（A2，r_30a72e870a7b4206/rc_f9db10f56011582b）
#include "runtime/gs/dx11/gs_dx11_eval.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace
{
constexpr const char *kReasonNames[] = {
    "OK", "DEVICE_UNREADY", "PRIM_TYPE", "SCISSOR_INVALID", "FB_PSM",
    "FBMSK_NONZERO", "SCANMSK_ACTIVE", "Z_PSM", "Z_WRITE_OR_TEST", "DATE",
    "ATE", "AFAIL_NOT_KEEP", "PABE", "FBA", "FGE", "DTHE", "COLCLAMP_MASK",
    "AA1", "ABE_UNSUPPORTED", "TEX_PSM", "TEX_CFG_BAD", "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP", "DEGENERATE_OR_CULLED", "CAPABILITY_MISSING",
    "MIXED_STATE", "BBOX_OVERLAP", "TEXTURE_ENABLED", "XY_OFFSET",
};

bool IsSupportedFbPsm(uint8_t psm, GSDx11PathMode mode) noexcept
{
    if (mode == GSDx11PathMode::HwRtExperimental) return psm == GS_PSM_CT32;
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
    case GS_PSM_CT32: case GS_PSM_CT24: case GS_PSM_CT16: case GS_PSM_CT16S:
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsIndexedTexPsm(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_T8: case GS_PSM_T4: case GS_PSM_T8H: case GS_PSM_T4HL: case GS_PSM_T4HH:
        return true;
    default:
        return false;
    }
}

bool IsSupportedClutPsm(uint8_t cpsm) noexcept
{
    return cpsm == GS_PSM_CT32 || cpsm == GS_PSM_CT24 ||
           cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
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
    uint32_t sizeBytes = totalPx * 4u;
    if (tex0.psm == GS_PSM_T4) sizeBytes = (totalPx + 1u) / 2u;
    else if (tex0.psm == GS_PSM_T8) sizeBytes = totalPx;
    else if (tex0.psm == GS_PSM_CT16 || tex0.psm == GS_PSM_CT16S) sizeBytes = totalPx * 2u;
    return GSDx11PageSet::pagesForRect(baseByte, sizeBytes);
}

inline GSDx11EvalResult Reject(GSDx11RejectReason r) noexcept { return {false, r}; }
} // namespace

const char *RejectReasonName(GSDx11RejectReason reason) noexcept
{
    const size_t idx = static_cast<size_t>(reason);
    return idx < std::size(kReasonNames) ? kReasonNames[idx] : "UNKNOWN";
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
        !std::isfinite(v2.x) || !std::isfinite(v2.y)) return box;

    const float area2 = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area2 == 0.0f) return box;

    const auto &sc = batch.state.context.scissor;
    box.minX = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.x, v1.x, v2.x}))), sc.x0);
    box.maxX = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.x, v1.x, v2.x}))), sc.x1);
    box.minY = std::max<int32_t>(static_cast<int32_t>(std::floor(std::min({v0.y, v1.y, v2.y}))), sc.y0);
    box.maxY = std::min<int32_t>(static_cast<int32_t>(std::ceil(std::max({v0.y, v1.y, v2.y}))), sc.y1);
    box.valid = (box.minX <= box.maxX) && (box.minY <= box.maxY);
    return box;
}

bool bboxIntersects(const GSDx11Bbox &a, const GSDx11Bbox &b) noexcept
{
    return a.valid && b.valid && a.minX <= b.maxX && a.maxX >= b.minX && a.minY <= b.maxY && a.maxY >= b.minY;
}

bool sameTarget(const GSDx11EvalContext &a, const GSDx11EvalContext &b) noexcept
{
    if (a.fbp != b.fbp || a.fbw != b.fbw || a.psm != b.psm ||
        a.scX0 != b.scX0 || a.scX1 != b.scX1 || a.scY0 != b.scY0 || a.scY1 != b.scY1 || a.hasZ != b.hasZ)
        return false;
    return !a.hasZ || (a.zbp == b.zbp && a.zpsm == b.zpsm);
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

    // C==1(Ad)、选择子==3、FIX>0x80、As>128 均强制回退
    if (alpha.a == 3u || alpha.b == 3u || alpha.c == 3u || alpha.d == 3u || alpha.c == 1u) return out;
    if (alpha.c == 2u && alpha.fix > 0x80u) return out;
    if (alpha.c == 0u && alphaMayExceed128) return out;

    const auto make = [&](GSDx11BlendOp op, GSDx11BlendFactor src, GSDx11BlendFactor dst,
                          float factor, bool dual) noexcept {
        out.supported = true;
        out.blendOp = op;
        out.srcBlend = src;
        out.destBlend = dst;
        out.blendFactor = factor;
        out.dualSource = dual;
        return out;
    };

    const float fixF = static_cast<float>(alpha.fix) / 128.0f;
    const auto srcA = supportsDualSource ? GSDx11BlendFactor::Src1Alpha : GSDx11BlendFactor::SrcAlpha;

    // 待实测风险：INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；(0,1,0,1) 要求双源能力
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        return supportsDualSource
                   ? make(GSDx11BlendOp::Add, GSDx11BlendFactor::Src1Alpha, GSDx11BlendFactor::InvSrc1Alpha, 0.0f, true)
                   : out;
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::Add, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::InvBlendFactor, fixF, false);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, srcA, GSDx11BlendFactor::One, 0.0f, supportsDualSource);
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 2u && alpha.d == 1u)
        return make(GSDx11BlendOp::RevSubtract, GSDx11BlendFactor::BlendFactor, GSDx11BlendFactor::One, fixF, false);
    return out;
}

GSDx11ComparisonFunc mapDepthFunc(uint8_t ztst) noexcept
{
    // 强依赖反深度前提（PS2 Z 越大越近）；HW_RT 未完成 0..1 归一化与反深度翻转前不得套用
    switch (ztst)
    {
    case 0u: return GSDx11ComparisonFunc::Never;
    case 1u: return GSDx11ComparisonFunc::Always;
    case 2u: return GSDx11ComparisonFunc::GreaterEqual;
    case 3u: return GSDx11ComparisonFunc::Greater;
    default: return GSDx11ComparisonFunc::Always; // 非法 ztst 保守回落 Always
    }
}

GSDx11EvalResult hwEvaluate(const GSPrimitiveBatch &batch, const GSDx11EvalContext &ctx) noexcept
{
    if (!ctx.dxReady || ctx.deviceLost) return Reject(GSDx11RejectReason::DeviceUnready);

    const auto &st = batch.state;
    const auto &gs = st.context;
    // P0-2：准入只放 3 顶点三角族；STRIP/FAN/POINT/LINE/SPRITE 回退 CPU，
    // 避免 TRIANGLELIST 拓扑下把非三角图元当三角发射产生杂散三角形。
    if (batch.vertexCount != 3u || st.prim.type != GS_PRIM_TRIANGLE)
        return Reject(GSDx11RejectReason::PrimType);

    // R2-4：纹理采样只读副本路径未解锁（enableTextureSample=false）时，带纹理图元早拒并完整
    // 回退 GSCpuBackend，避免采样黑块；下方纹理 PSM/配置/页重叠检查保留为路径放开时的判定。
    if (st.prim.tme && !ctx.enableTextureSample)
        return Reject(GSDx11RejectReason::TextureEnabled);
    // P1-1：CLUT 索引采样未解锁（enableClutSample=false）时，T8/T4 继续回退 CPU。
    if (st.prim.tme && !ctx.enableClutSample && IsIndexedTexPsm(gs.tex0.psm))
        return Reject(GSDx11RejectReason::TextureEnabled);

    if (gs.scissor.x0 > gs.scissor.x1 || gs.scissor.y0 > gs.scissor.y1 ||
        gs.scissor.x1 >= 2048u || gs.scissor.y1 >= 2048u)
        return Reject(GSDx11RejectReason::ScissorInvalid);

    // agx round5 复核（P0-1）：xyoffset 须在变换层按减号扣减；该扣减未实现前，
    // 非零 xyoffset 图元回退 CPU，避免顶点未平移导致出 NDC / 越界污染。
    if (gs.xyoffset.ofx != 0u || gs.xyoffset.ofy != 0u)
        return Reject(GSDx11RejectReason::XyOffset);

    if (gs.frame.fbw == 0u || !IsSupportedFbPsm(gs.frame.psm, ctx.mode)) return Reject(GSDx11RejectReason::FbPsm);
    if (EffectiveFbMask(gs.frame.psm, gs.frame.fbmsk) != 0u) return Reject(GSDx11RejectReason::FbMskNonzero);
    if (DecodeScanmskReg(st.scanmsk) != 0u) return Reject(GSDx11RejectReason::ScanmskActive);

    // B1(A5) 深度门收窄：一期 M1 UAV 与二期 HW_RT 均仅放行 ZMSK=1 且 ZTST==1(Always)，
    // 其余（只读 Z 测试 / ztst=0 / ztst=2,3）一律回退 CPU。
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    if (!IsSupportedZPsm(gs.zbuf.psm)) return Reject(GSDx11RejectReason::ZPsm);
    if (!gs.zbuf.zmask || test.ztst != 1u)
    {
        return Reject(GSDx11RejectReason::ZWriteOrTest);
    }
    // B2(A6)：M1 UAV 路径不写深度（PS 只写颜色 UAV）。写 Z 仅在二期 HW_RT 开放：
    //   PS 必须输出 SV_Depth = float(zv)/16777216.0；VS bbox 四边形 z 不得取 0.0，
    //   否则整批像素被系统性错拒。整数 Z 归一化 / 反深度翻转在 HW_RT 未完成前，
    //   mapDepthFunc 不套用深度比较。

    if (test.date) return Reject(GSDx11RejectReason::Date);
    if (test.ate) return Reject(test.afail != 0u ? GSDx11RejectReason::AfailNotKeep : GSDx11RejectReason::Ate);
    if (test.afail != 0u) return Reject(GSDx11RejectReason::AfailNotKeep);
    if (st.pabe) return Reject(GSDx11RejectReason::Pabe);
    if (DecodeFbaReg(gs.fba)) return Reject(GSDx11RejectReason::Fba);
    if (st.prim.fge) return Reject(GSDx11RejectReason::Fge);
    if (DecodeDtheReg(st.dthe)) return Reject(GSDx11RejectReason::Dthe);
    if (!DecodeColclampReg(st.colclamp)) return Reject(GSDx11RejectReason::ColclampMask);
    if (st.prim.aa1) return Reject(GSDx11RejectReason::Aa1);

    bool needDualSource = false;
    if (st.prim.abe)
    {
        if (!ctx.enableHwBlend) return Reject(GSDx11RejectReason::AbeUnsupported);
        bool alphaOver128 = false; // B3：初值不取 tme；逐顶点判 a>128
        for (uint8_t i = 0u; i < 3u; ++i)
        {
            if (batch.vertices[i].a > 128u) alphaOver128 = true;
        }
        const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
        needDualSource = (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u && !alphaOver128);
        const GSDx11BlendMapping bm = mapBlend(st.prim, alpha, ctx.supportsDualSourceBlend, alphaOver128);
        if (!bm.supported && !needDualSource) return Reject(GSDx11RejectReason::AbeUnsupported);
    }

    if (st.prim.tme)
    {
        if (!IsSupportedTexPsm(gs.tex0.psm)) return Reject(GSDx11RejectReason::TexPsm);
        const GSDecodedTex1Reg tex1 = DecodeTex1Reg(gs.tex1);
        // 待实测风险：TEX1.mmin、HIGHLIGHT(tfx>=2) 归一化、VS 齐次除法
        if (gs.tex0.tbw == 0u || st.textureWidth == 0u || st.textureHeight == 0u ||
            (st.linearFilter && tex1.mmin >= 2u) || gs.tex0.tfx >= 2u)
            return Reject(GSDx11RejectReason::TexCfgBad);

        // Q2 CLUT 准入：校验 CPSM 合法性与 CSM2 开关；CSM2 且 cbw==0 拒绝回退 CPU
        if (IsIndexedTexPsm(gs.tex0.psm))
        {
            if (!IsSupportedClutPsm(gs.tex0.cpsm))
                return Reject(GSDx11RejectReason::TexPsm);
            if (gs.tex0.csm != 0u)
            {
                if (!ctx.enableCsm2Clut || st.texclut.cbw == 0u)
                    return Reject(GSDx11RejectReason::TexCfgBad);
            }
            if (st.textureWidth > 1024u || st.textureHeight > 1024u)
                return Reject(GSDx11RejectReason::TexCfgBad);
        }

        const GSDx11PageSet texPages = EstimateTexPages(gs.tex0, st.textureWidth, st.textureHeight);
        if (texPages.intersects(ctx.gpuColorPages.unionWith(ctx.gpuZPages)))
            return Reject(GSDx11RejectReason::TexHwOwnedOverlap);
        if (texPages.intersects(ctx.batchColorPages.unionWith(ctx.batchZPages)))
            return Reject(GSDx11RejectReason::TexBatchOverlap);
    }

    if (!computePrimBbox(batch).valid) return Reject(GSDx11RejectReason::DegenerateOrCulled);
    if (needDualSource && !ctx.supportsDualSourceBlend) return Reject(GSDx11RejectReason::CapabilityMissing);
    return {true, GSDx11RejectReason::Ok};
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_ps.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon；回执阶段 STREAMING，正文自检完整，待编译验证）
// Target: ps_5_0, Entry: psMain（纯 UAV 写回 Pass 无 RTV 绑定，SM5.0 入口返回 void）
// 已由 C++ hwEvaluate 回退 CPU，本着色器不处理：
//   DATE / ATE / AFAIL!=KEEP / PABE / FBA / FGE / DTHE / COLCLAMP=MASK / FBMSK / 线点精灵
// 【待实测风险】：
//   1) INV_SRC_ALPHA 与翻倍 alpha 非线性偏差；2) ZTST 反深度前提；
//   3) TEX1.mmin 过滤口径；4) HIGHLIGHT(tfx>=2) 归一化；
//   5) 深度管线缺口（VS z=0.0 / PS 不写 SV_Depth / 整数 Z 比较口径）

#include "gs_uav_common.hlsl"

bool IsIndexedTexPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T8 || psm == PSM_T8H || psm == PSM_T4HL || psm == PSM_T4HH;
}

bool IsT4FamilyPsm(uint psm)
{
    return psm == PSM_T4 || psm == PSM_T4HL || psm == PSM_T4HH;
}

uint4 FetchIndexedTexel(uint2 tc)
{
    uint psm = g_texInfo.z;
    uint cpsm = g_texClut.y;
    uint csa = g_texClut.w;
    bool isCsm2 = (g_flags.z & CLUT_FLAG_CSM2) != 0u;
    bool useIdxTex = (g_flags.z & CLUT_FLAG_USE_IDXTEX) != 0u;

    // 从 t2(R8_UINT) 精确读取 C++ GSMem 解码后的索引，无浮点舍入误差
    uint rawIdx = useIdxTex
                      ? g_idxTex.Load(int3(int(tc.x), int(tc.y), 0))
                      : uint(clamp(g_texTex.Load(int3(int(tc.x), int(tc.y), 0)).r * 255.0f + 0.5f, 0.0f, 255.0f));

    bool isT4 = IsT4FamilyPsm(psm);
    bool isClut16 = (cpsm == PSM_CT16 || cpsm == PSM_CT16S);
    uint idx = isT4 ? (rawIdx & 0xFu) : (rawIdx & 0xFFu);

    if (!isCsm2)
    {
        // CSM1：16-bit CLUT 为 512 项（csa 为 5-bit 0..31），32-bit CLUT 为 256 项
        if (isClut16)
        {
            idx = (idx + ((csa & 0x1Fu) * 16u)) & 0x1FFu;
        }
        else if (isT4)
        {
            idx = (idx + ((csa & 0xFu) * 16u)) & 0xFFu;
        }
        else
        {
            idx = idx & 0xFFu;
        }
    }
    // CSM2：C++ 侧已按 cbw/cou/cov 提取到当前槽 [0..count-1]，直接用 idx 查表

    uint packed = g_clutTex.Load(int3(int(idx), int(g_flags.y), 0));
    uint4 col = uint4(packed & 0xFFu,
                      (packed >> 8u) & 0xFFu,
                      (packed >> 16u) & 0xFFu,
                      (packed >> 24u) & 0xFFu);

    // 按当前 TEXA(ta0/ta1/aem) 实时展开 16-bit / 24-bit CLUT Alpha
    if (isClut16)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (col.a != 0u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    else if (cpsm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (col.r == 0u && col.g == 0u && col.b == 0u);
        col.a = (aem && rgbZero) ? 0u : ta0;
    }
    return col;
}

uint4 SampleTex(float uCoord, float vCoord)
{
    uint2 dim = max(g_texSize.xy, uint2(1u, 1u));
    uint psm = g_texInfo.z;
    // 线性过滤仅在 FLAG_LINEAR 开启且 TEX1.mmin 非 min 档时启用
    bool useLinear = ((g_flags.x & FLAG_LINEAR) != 0u) && (g_texClamp.w < 2u);

    if (IsIndexedTexPsm(psm))
    {
        if (!useLinear)
        {
            uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
            return FetchIndexedTexel(tc);
        }
        float fx = uCoord - 0.5f;
        float fy = vCoord - 0.5f;
        int x0 = int(floor(fx));
        int y0 = int(floor(fy));
        float ax = frac(fx);
        float ay = frac(fy);
        float4 c00 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0), dim)));
        float4 c10 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0), dim)));
        float4 c01 = float4(FetchIndexedTexel(ClampWrap(int2(x0, y0 + 1), dim)));
        float4 c11 = float4(FetchIndexedTexel(ClampWrap(int2(x0 + 1, y0 + 1), dim)));
        float4 res = lerp(lerp(c00, c10, ax), lerp(c01, c11, ax), ay);
        return uint4(clamp(res + 0.5f, 0.0f, 255.0f));
    }

    uint2 tc = ClampWrap(int2(int(floor(uCoord)), int(floor(vCoord))), dim);
    float2 uvNorm = (float2(tc) + 0.5f) / float2(dim);
    float4 sampled = useLinear
                         ? g_texTex.SampleLevel(g_sampLinear, uvNorm, 0.0f)
                         : g_texTex.SampleLevel(g_sampPoint, uvNorm, 0.0f);
    uint4 outCol = uint4(clamp(sampled * 255.0f + 0.5f, 0.0f, 255.0f));
    if (psm == PSM_CT24)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (aem && rgbZero) ? 0u : ta0;
    }
    else if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint ta0 = g_alphaState.z & 0xFFu;
        uint ta1 = (g_alphaState.z >> 8u) & 0xFFu;
        bool aem = (g_flags.x & FLAG_AEM) != 0u;
        bool rgbZero = (outCol.r == 0u && outCol.g == 0u && outCol.b == 0u);
        outCol.a = (outCol.a >= 0x80u) ? ta1 : ((aem && rgbZero) ? 0u : ta0);
    }
    return outCol;
}

void psMain(GsvIn pin)
{
    // 1. Scissor 裁剪
    uint px = uint(pin.position.x);
    uint py = uint(pin.position.y);
    if (px < g_scissor.x || px > g_scissor.z || py < g_scissor.y || py > g_scissor.w) discard;

    // 像素中心重心坐标
    float2 p = float2(float(px) + 0.5f, float(py) + 0.5f);
    float2 v0 = g_vPos[0].xy;
    float2 v1 = g_vPos[1].xy;
    float2 v2 = g_vPos[2].xy;
    float area = (v1.x - v0.x) * (v2.y - v0.y) - (v1.y - v0.y) * (v2.x - v0.x);
    if (area == 0.0f) discard;

    float w1 = ((v2.x - v0.x) * (p.y - v0.y) - (v2.y - v0.y) * (p.x - v0.x)) / (-area);
    float w2 = ((v1.x - v0.x) * (p.y - v0.y) - (v1.y - v0.y) * (p.x - v0.x)) / area;
    float w0 = 1.0f - w1 - w2;
    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) discard;

    // 双单精度 Z 重心插值 + 整数 Z 测试
    float2 z0 = dsFromDoubles(g_vZBits[0].x, g_vZBits[0].y);
    float2 z1 = dsFromDoubles(g_vZBits[1].x, g_vZBits[1].y);
    float2 z2 = dsFromDoubles(g_vZBits[2].x, g_vZBits[2].y);
    float2 zd = dsAdd(z0, dsAdd(dsMul(dsSub(z1, z0), float2(w1, 0.0f)),
                                dsMul(dsSub(z2, z0), float2(w2, 0.0f))));
    uint zv = uint(max(0.0f, (zd.x + zd.y) + 0.5f));

    uint zPsm = g_zInfo.y;
    uint zBpp = IsPsm16(zPsm) ? 2u : 4u;
    uint zAddr = AddrLinearBytes(g_zInfo.x, g_fbInfo.y, px, py, zBpp);
    uint zWord = g_vram[zAddr >> 2u];
    uint zOld = (zBpp == 2u) ? ((zWord >> ((zAddr & 2u) * 8u)) & 0xFFFFu)
                             : ((zPsm == PSM_Z24) ? (zWord & 0x00FFFFFFu) : zWord);
    uint zMaskVal = (zBpp == 2u) ? 0xFFFFu : ((zPsm == PSM_Z24) ? 0x00FFFFFFu : 0xFFFFFFFFu);
    zv &= zMaskVal;

    uint ztst = g_zInfo.z;
    bool zPassed = (ztst == 1u) || (ztst == 2u && zv >= zOld) || (ztst == 3u && zv > zOld);
    if (!zPassed) discard;

    // 2-3. 顶点颜色插值 + 纹理取样与合成
    float4 cVert = ((g_flags.x & FLAG_IIP) != 0u)
                       ? (g_vCol[0] * w0 + g_vCol[1] * w1 + g_vCol[2] * w2)
                       : g_vCol[2];
    uint4 src = uint4(clamp(cVert + 0.5f, 0.0f, 255.0f));

    if ((g_flags.x & FLAG_TME) != 0u)
    {
        float uC = 0.0f;
        float vC = 0.0f;
        if ((g_flags.x & FLAG_FST) != 0u)
        {
            float2 uv = g_vTex[0].zw * w0 + g_vTex[1].zw * w1 + g_vTex[2].zw * w2;
            uC = uv.x / 16.0f;
            vC = uv.y / 16.0f;
        }
        else
        {
            float2 st = g_vTex[0].xy * w0 + g_vTex[1].xy * w1 + g_vTex[2].xy * w2;
            float qVal = max(g_vPos[0].z * w0 + g_vPos[1].z * w1 + g_vPos[2].z * w2, 1e-6f);
            uC = (st.x / qVal) * float(g_texSize.x);
            vC = (st.y / qVal) * float(g_texSize.y);
        }
        uint4 texel = SampleTex(uC, vC);
        bool tcc = (g_alphaState.w != 0u);
        if (g_texInfo.w == 0u) // MODULATE
        {
            src.rgb = min((src.rgb * texel.rgb) >> 7u, uint3(255u, 255u, 255u));
            if (tcc) src.a = min((src.a * texel.a) >> 7u, 255u);
        }
        else // DECAL（tfx>=2 HIGHLIGHT 已由 C++ 侧回退）
        {
            src.rgb = texel.rgb;
            if (tcc) src.a = texel.a;
        }
    }

    // 【待实测】FGE 雾化一期由 C++ 准入层回退；pin.fog 仅保留透传占位

    // 4. 混合（Cs/Cd/0/FIX；不支持组合已在准入层回退，此处保守默认）
    uint fbPsm = g_fbInfo.z;
    uint fbBpp = IsPsm16(fbPsm) ? 2u : 4u;
    uint fbAddr = (fbPsm == PSM_CT16 || fbPsm == PSM_CT16S)
                      ? AddrLinearBytes(g_fbInfo.x, g_fbInfo.y, px, py, fbBpp)
                      : AddrC32Swizzle(g_fbInfo.x, g_fbInfo.y, px, py);
    uint fbWord = g_vram[fbAddr >> 2u];
    uint rawDst = (fbBpp == 2u) ? ((fbWord >> ((fbAddr & 2u) * 8u)) & 0xFFFFu) : fbWord;
    uint4 dst = UnpackPsmColor(rawDst, fbPsm);

    uint4 outCol = src;
    if ((g_flags.x & FLAG_ABE) != 0u)
    {
        uint aSel = g_alphaState.x & 3u;
        uint bSel = (g_alphaState.x >> 2u) & 3u;
        uint cSel = (g_alphaState.x >> 4u) & 3u;
        uint dSel = (g_alphaState.x >> 6u) & 3u;
        int3 ca = (aSel == 0u) ? int3(src.rgb) : ((aSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cb = (bSel == 0u) ? int3(src.rgb) : ((bSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int3 cd = (dSel == 0u) ? int3(src.rgb) : ((dSel == 1u) ? int3(dst.rgb) : int3(0, 0, 0));
        int cf = (cSel == 0u) ? int(src.a) : int(g_alphaState.y);
        outCol.rgb = uint3(clamp(((ca - cb) * cf) / 128 + cd, 0, 255));
    }

    // 5. 写回 VRAM（FBMSK 已在准入层拦截；32-bit 单图元无竞争直写，16-bit 原子 RMW）
    uint packed = PackPsmColor(outCol, fbPsm);
    if (fbBpp == 2u)
    {
        WriteVram16Atomic(fbAddr, packed);
    }
    else
    {
        g_vram[fbAddr >> 2u] = (fbPsm == PSM_CT24)
                                   ? ((fbWord & 0xFF000000u) | (packed & 0x00FFFFFFu))
                                   : packed;
    }

    // 写回深度（g_zInfo.w == 0 即 zmask==false 时写入）
    if (g_zInfo.w == 0u)
    {
        if (zBpp == 2u) WriteVram16Atomic(zAddr, zv);
        else g_vram[zAddr >> 2u] = (zPsm == PSM_Z24) ? ((zWord & 0xFF000000u) | (zv & 0x00FFFFFFu)) : zv;
    }
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_common.hlsl
// 来源：reply_14（r_5cb8f14a4dfdf1f6/rc_20850cfdd5fa1644，4 Neon，COMPLETED 整文件）
// SM5.0 M1 UAV 公共头：禁用 fp64、禁用 fragment interlock、cbuffer 严格 16B 对齐

static const uint PSM_CT32  = 0u;
static const uint PSM_CT24  = 1u;
static const uint PSM_CT16  = 2u;
static const uint PSM_CT16S = 10u;
static const uint PSM_T8    = 19u;
static const uint PSM_T4    = 20u;
static const uint PSM_T8H   = 27u;
static const uint PSM_T4HL  = 36u;
static const uint PSM_T4HH  = 44u;
static const uint PSM_Z32   = 48u;
static const uint PSM_Z24   = 49u;
static const uint PSM_Z16   = 50u;
static const uint PSM_Z16S  = 58u;

static const uint FLAG_ABE       = 1u << 0u;
static const uint FLAG_IIP       = 1u << 1u;
static const uint FLAG_TME       = 1u << 2u;
static const uint FLAG_FGE       = 1u << 3u;
static const uint FLAG_AEM       = 1u << 4u;
static const uint FLAG_LINEAR    = 1u << 5u;
static const uint FLAG_FST       = 1u << 6u;

// g_flags.z 子标志
static const uint CLUT_FLAG_CSM2       = 1u << 0u;
static const uint CLUT_FLAG_USE_IDXTEX = 1u << 1u;

cbuffer GsDrawCB : register(b0)
{
    uint4  g_fbInfo;      // x=fbp(块号), y=fbw(64px单位), z=fbPsm, w=fbmsk
    uint4  g_zInfo;       // x=zbp(块号), y=zPsm, z=ztst(0..3), w=zmask(0写/1禁写)
    uint4  g_scissor;     // x=x0, y=y0, z=x1, w=y1
    uint4  g_texInfo;     // x=tbp0(字节), y=tex0.tbw, z=tex0.psm, w=tex0.tfx
    uint4  g_texSize;     // x=textureWidth, y=textureHeight, z=tex0.tw, w=tex0.th
    uint4  g_texClut;     // x=cbp, y=cpsm, z=cou, w=csa
    uint4  g_texClamp;    // x=wms|(wmt<<2), y=minu|(maxu<<16), z=minv|(maxv<<16), w=tex1.mmin
    uint4  g_alphaState;  // x=a|(b<<2)|(c<<4)|(d<<6), y=fix, z=ta0|(ta1<<8), w=tcc
    uint4  g_flags;       // x=FLAG_* 打包位, y=clutRow, z=CLUT_FLAG_*, w=0
    uint4  g_bbox;        // x=minX, y=minY, z=maxX, w=maxY
    uint4  g_mask[4];     // 16B 步长对齐掩码数组（禁止 uint[16]）
    float4 g_vPos[3];     // xy=屏幕坐标, z=q, w=fog
    float4 g_vCol[3];     // rgba (0..255)
    float4 g_vTex[3];     // xy=st, zw=uv
    uint4  g_vZBits[3];   // x=double lo32, y=double hi32, zw=0
};

RWStructuredBuffer<uint> g_vram : register(u0);
Texture2D<uint>          g_clutTex : register(t0); // 512 x clutSlots R32_UINT 环形 CLUT
Texture2D                g_texTex  : register(t1); // 非索引纹理 SRV
Texture2D<uint>          g_idxTex  : register(t2); // 索引纹理 R8_UINT（C++ 经 GSMem 解 swizzle）
SamplerState             g_sampPoint  : register(s0);
SamplerState             g_sampLinear : register(s1);

struct VsInput
{
    float2 pos   : POSITION;
    float4 color : COLOR;
    float2 tex   : TEXCOORD0;
    float  q     : TEXCOORD1;
    uint2  uv    : TEXCOORD2;
    float  fog   : TEXCOORD3;
    float2 zDs   : TEXCOORD4; // 双单精度 Z (hi, lo)
};

struct GsvIn
{
    float4 position : SV_Position;
    float4 color    : COLOR;
    float2 tex      : TEXCOORD0;
    float  q        : TEXCOORD1;
    float2 uv       : TEXCOORD2;
    float  fog      : TEXCOORD3;
    float2 zDs      : TEXCOORD4;
};

// --- Double-Single (48-bit 有效尾数，替代 Haswell 缺失的 fp64 shader ops) ---
// 【待实测】整数 Z 比较口径、深度管线缺口（VS z=0.0 / PS 不写 SV_Depth）
float2 dsTwoSum(float a, float b)
{
    float s = a + b;
    float v = s - a;
    float e = (a - (s - v)) + (b - v);
    return float2(s, e);
}

float2 dsAdd(float2 a, float2 b)
{
    float2 s = dsTwoSum(a.x, b.x);
    float2 t = dsTwoSum(a.y, b.y);
    s.y += t.x;
    s = dsTwoSum(s.x, s.y);
    s.y += t.y;
    return dsTwoSum(s.x, s.y);
}

float2 dsSub(float2 a, float2 b)
{
    return dsAdd(a, float2(-b.x, -b.y));
}

float2 dsTwoProd(float a, float b)
{
    float p = a * b;
    float split = 4097.0f;
    float ca = split * a;
    float ah = ca - (ca - a);
    float al = a - ah;
    float cb = split * b;
    float bh = cb - (cb - b);
    float bl = b - bh;
    float err = ((ah * bh - p) + ah * bl + al * bh) + al * bl;
    return float2(p, err);
}

float2 dsMul(float2 a, float2 b)
{
    float2 p = dsTwoProd(a.x, b.x);
    p.y += a.x * b.y + a.y * b.x;
    return dsTwoSum(p.x, p.y);
}

// IEEE-754 fp64 (loBits, hiBits) -> double-single float2(hi, lo)
float2 dsFromDoubles(uint loBits, uint hiBits)
{
    int exp64 = int((hiBits >> 20u) & 0x7FFu) - 1023;
    if (exp64 < -120 || exp64 > 120) return float2(0.0f, 0.0f);
    float sgn = ((hiBits & 0x80000000u) != 0u) ? -1.0f : 1.0f;
    uint mantHi = (hiBits & 0x000FFFFFu) | 0x00100000u;
    uint top24 = (mantHi << 3u) | (loBits >> 29u);
    uint bot24 = (loBits >> 5u) & 0x00FFFFFFu;
    float hiVal = sgn * float(top24) * ldexp(1.0f, exp64 - 23);
    float loVal = sgn * float(bot24) * ldexp(1.0f, exp64 - 47);
    return dsAdd(float2(hiVal, 0.0f), float2(loVal, 0.0f));
}

// --- 纹理寻址：0=REPEAT, 1=CLAMP, 2=REGION_CLAMP, 3=REGION_REPEAT ---
uint ClampWrapAxis(int coord, uint dim, uint mode, uint minVal, uint maxVal)
{
    if (dim == 0u) return 0u;
    if (mode == 1u) return uint(clamp(coord, 0, int(dim) - 1));
    if (mode == 2u) return uint(clamp(coord, int(minVal), int(maxVal))) % dim;
    if (mode == 3u) return ((uint(coord) & minVal) | maxVal) % dim;
    return uint(coord) % dim;
}

uint2 ClampWrap(int2 coord, uint2 dim)
{
    uint wms = g_texClamp.x & 3u;
    uint wmt = (g_texClamp.x >> 2u) & 3u;
    uint minu = g_texClamp.y & 0xFFFFu;
    uint maxu = (g_texClamp.y >> 16u) & 0xFFFFu;
    uint minv = g_texClamp.z & 0xFFFFu;
    uint maxv = (g_texClamp.z >> 16u) & 0xFFFFu;
    return uint2(ClampWrapAxis(coord.x, dim.x, wms, minu, maxu),
                 ClampWrapAxis(coord.y, dim.y, wmt, minv, maxv));
}

// --- PSM 通道布局与 VRAM 地址辅助 ---
bool IsPsm16(uint psm)
{
    return psm == PSM_CT16 || psm == PSM_CT16S || psm == PSM_Z16 || psm == PSM_Z16S;
}

uint4 PsmChannelMask(uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S) return uint4(0x1Fu, 0x1Fu, 0x1Fu, 0x1u);
    if (psm == PSM_CT24) return uint4(0xFFu, 0xFFu, 0xFFu, 0x0u);
    return uint4(0xFFu, 0xFFu, 0xFFu, 0xFFu);
}

uint PackPsmColor(uint4 rgba, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint r5 = (rgba.r >> 3u) & 0x1Fu;
        uint g5 = (rgba.g >> 3u) & 0x1Fu;
        uint b5 = (rgba.b >> 3u) & 0x1Fu;
        uint a1 = (rgba.a >= 0x80u) ? 1u : 0u;
        return r5 | (g5 << 5u) | (b5 << 10u) | (a1 << 15u);
    }
    return (rgba.r & 0xFFu) | ((rgba.g & 0xFFu) << 8u) |
           ((rgba.b & 0xFFu) << 16u) | ((rgba.a & 0xFFu) << 24u);
}

uint4 UnpackPsmColor(uint raw, uint psm)
{
    if (psm == PSM_CT16 || psm == PSM_CT16S)
    {
        uint a = ((raw >> 15u) & 1u) != 0u ? ((g_alphaState.z >> 8u) & 0xFFu) : (g_alphaState.z & 0xFFu);
        return uint4((raw & 0x1Fu) << 3u, ((raw >> 5u) & 0x1Fu) << 3u, ((raw >> 10u) & 0x1Fu) << 3u, a);
    }
    uint a = (psm == PSM_CT24) ? (g_alphaState.z & 0xFFu) : ((raw >> 24u) & 0xFFu);
    return uint4(raw & 0xFFu, (raw >> 8u) & 0xFFu, (raw >> 16u) & 0xFFu, a);
}

uint AddrLinearBytes(uint baseBlocks, uint bw64, uint x, uint y, uint bpp)
{
    // 【实现待定】线性地址占位；完整 PS2 页/块 swizzle 映射待与 GSCpuBackend 对齐
    uint stride = max(bw64, 1u) * 64u;
    return (baseBlocks * 256u + (y * stride + x) * bpp) & 0x3FFFFFu;
}

// R7-4：CT32/CT24 PS2 页/块/列 swizzle 地址，与 PixelStorageTraits<C32>::Address 对齐。
// 表值取自 GSMem::BlockTableC32 / ColumnTable32（ps2_gs_memory.cpp）。
static const uint kC32BlockTable[4][8] =
{
    {  0u,  1u,  4u,  5u, 16u, 17u, 20u, 21u },
    {  2u,  3u,  6u,  7u, 18u, 19u, 22u, 23u },
    {  8u,  9u, 12u, 13u, 24u, 25u, 28u, 29u },
    { 10u, 11u, 14u, 15u, 26u, 27u, 30u, 31u }
};
static const uint kC32ColTable[8][8] =
{
    {  0u,  1u,  4u,  5u,  8u,  9u, 12u, 13u },
    {  2u,  3u,  6u,  7u, 10u, 11u, 14u, 15u },
    { 16u, 17u, 20u, 21u, 24u, 25u, 28u, 29u },
    { 18u, 19u, 22u, 23u, 26u, 27u, 30u, 31u },
    { 32u, 33u, 36u, 37u, 40u, 41u, 44u, 45u },
    { 34u, 35u, 38u, 39u, 42u, 43u, 46u, 47u },
    { 48u, 49u, 52u, 53u, 56u, 57u, 60u, 61u },
    { 50u, 51u, 54u, 55u, 58u, 59u, 62u, 63u }
};

uint AddrC32Swizzle(uint baseBlocks, uint bw64, uint x, uint y)
{
    uint basePage = baseBlocks / 32u;
    uint row = (y / 32u) * max(bw64, 1u);
    uint col = x / 64u;
    uint page = basePage + row + col;

    uint block0 = baseBlocks % 32u;
    uint px = x % 64u;
    uint py = y % 32u;
    uint yBlock = (py / 8u) % 4u;
    uint xBlock = px / 8u;
    uint blockId = kC32BlockTable[yBlock][xBlock];
    uint colId = kC32ColTable[py % 8u][px % 8u];

    uint slot = (block0 + blockId) * 64u + colId;
    uint pixelAddr = page * 2048u + slot;
    return (pixelAddr * 4u) & 0x3FFFFFu;
}

// 16-bit 原子半字 RMW（带 out 原值参数）
void WriteVram16Atomic(uint byteAddr, uint val16)
{
    uint wordIdx = byteAddr >> 2u;
    uint shift = (byteAddr & 2u) * 8u;
    uint clearMask = ~(0xFFFFu << shift);
    uint prevVal = 0u;
    InterlockedAnd(g_vram[wordIdx], clearMask, prevVal);
    InterlockedOr(g_vram[wordIdx], (val16 & 0xFFFFu) << shift, prevVal);
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl -----
// File: ps2xRuntime/src/lib/gs/dx11/shaders/gs_uav_vs.hlsl
// 来源：reply_15（r_01345860203e581d/rc_3b425eec3a8e4ac2，4 Neon）
// Target: vs_5_0, Entry: vsMain
// 单图元 Draw(4, 1) TRIANGLESTRIP：按 SV_VertexID 展开 g_bbox 四边形，NDC Y = 1 - y/1024
// 顶点主数据源为 GsDrawCB 中 g_vPos/g_vCol/g_vTex/g_vZBits[3]（供 PS 精确重心插值）；
// VsInput 保留用于与 C++ 环缓冲输入布局对齐并透传参考属性，VS 阶段不做插值裁剪。

#include "gs_uav_common.hlsl"

GsvIn vsMain(VsInput vin, uint vid : SV_VertexID)
{
    float bx = ((vid & 1u) != 0u) ? float(g_bbox.z + 1u) : float(g_bbox.x);
    float by = ((vid & 2u) != 0u) ? float(g_bbox.w + 1u) : float(g_bbox.y);

    // 【待实测】VS 是否需齐次除法；当前按 2048x2048 GS 屏幕坐标直映 NDC，z=0.0
    float ndcX = (bx / 1024.0f) - 1.0f;
    float ndcY = 1.0f - (by / 1024.0f);

    GsvIn o;
    o.position = float4(ndcX, ndcY, 0.0f, 1.0f);
    o.color    = vin.color;
    o.tex      = vin.tex;
    o.q        = vin.q;
    o.uv       = float2(vin.uv);
    o.fog      = vin.fog;
    o.zDs      = vin.zDs;
    return o;
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp -----
// File: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp
// 来源：reply_17（r_faec27f7eac6785c/rc_4938017e8c48cb9d，段 1）
//       reply_18（r_2f12e359454646ea/rc_d653f635c36a915f，段 2）
//       reply_19（r_1f1c83d7da94c84a/rc_daff58ffdc8463e0，段 3，COMPLETED）
#include "runtime/gs/dx11/gs_dx11_backend.h"

#include "gs_dx11_device.h"
#include "gs_dx11_ring.h"
#include "gs_dx11_shaders.h"
#include "gs_dx11_vram.h"
#include "gs_dx11_clut_state.h"
#include "runtime/gs/dx11/gs_dx11_regs.h"
#include "runtime/gs/dx11/gs_dx11_pages_estimate.h"
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"

#include <bit>
#include <cstdio>
#include <cstring>

namespace
{
struct VsInputCpu
{
    float pos[2];
    float color[4];
    float tex[2];
    float q;
    uint32_t uv[2];
    float fog;
    float zDs[2];
};
static_assert(sizeof(VsInputCpu) == 56u, "VsInputCpu must match HLSL VsInput");

struct alignas(16) GsDrawCbCpu
{
    uint32_t fbInfo[4];
    uint32_t zInfo[4];
    uint32_t scissor[4];
    uint32_t texInfo[4];
    uint32_t texSize[4];
    uint32_t texClut[4];
    uint32_t texClamp[4];
    uint32_t alphaState[4];
    uint32_t flags[4];
    uint32_t bbox[4];
    uint32_t mask[4][4];
    float vPos[3][4];
    float vCol[3][4];
    float vTex[3][4];
    uint32_t vZBits[3][4];
};
static_assert(sizeof(GsDrawCbCpu) == 416u, "GsDrawCbCpu must match HLSL GsDrawCB (16B aligned)");
static_assert(sizeof(GsDrawCbCpu) % 16u == 0u, "GsDrawCbCpu cbuffer size must be 16B aligned");

bool IsIndexedTexPsmBackend(uint8_t psm) noexcept
{
    return psm == GS_PSM_T8 || psm == GS_PSM_T4 || psm == GS_PSM_T8H ||
           psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
}

// 脏页估计两套实现见 gs_dx11_pages_estimate.h（Precise 逐像素 swizzle；Fast 页步长保守上界）。

// P1-5：由 display1/2 与 dispfb1/2 计算显示矩形覆盖的 VRAM 页集（swizzle 地址口径）。
GSDx11PageSet ComputeDisplayPages(const GSRegisters *regs) noexcept
{
    GSDx11PageSet out{};
    if (regs == nullptr) return out;
    for (int slot = 0; slot < 2; ++slot)
    {
        const uint64_t dispfb = slot == 0 ? regs->dispfb1 : regs->dispfb2;
        const uint64_t display = slot == 0 ? regs->display1 : regs->display2;
        const uint32_t fbp = static_cast<uint32_t>(dispfb & 0x1FFu);
        const uint32_t fbw = static_cast<uint32_t>((dispfb >> 9) & 0x3Fu);
        const uint32_t psm = static_cast<uint32_t>((dispfb >> 15) & 0x1Fu);
        if (fbw == 0u) continue;
        const uint32_t dw = static_cast<uint32_t>((display >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display >> 23) & 0x0Fu);
        const uint32_t width = (dw + 1u) / (magh + 1u);
        const uint32_t height = dh + 1u;
        const GSMem::PixelOffsetFn offset = GSMem::TargetPixelOffset(psm);
        for (uint32_t y = 0u; y < height && y < 1024u; ++y)
        {
            for (uint32_t x = 0u; x < width && x < 2048u; ++x)
            {
                uint32_t byteOff;
                if (offset != nullptr)
                    byteOff = offset(fbp, fbw, x, y);
                else
                    byteOff = fbp * 256u + y * fbw * 64u * 4u + x * 4u;
                out.set(GSDx11PageSet::pageOfOffset(byteOff));
            }
        }
    }
    return out;
}

// R2-3：合批状态签名。连续图元该签名一致才合并进一次 Draw；任一 OM/纹理/混合状态
// 不同即拆批（避免把两套 OM 状态混在一次 Draw 里）。
// round2-fix P1-3：字段表与 FillCbFromBatch 实际打入 CB 的字段对齐，避免两份口径漂移。
struct DrawStateSig
{
    // 帧缓冲 / 深度目标
    uint32_t fbp = 0, fbw = 0, psm = 0, fbmsk = 0, zbp = 0, zpsm = 0;
    // 纹理基址/尺寸/CLUT 族
    uint32_t tex0Tbp0 = 0, tex0Tbw = 0, tex0Psm = 0, tex0Tw = 0, tex0Th = 0, tex0Csa = 0;
    uint32_t tex0Tfx = 0, tex0Tcc = 0, tex0Cbp = 0, tex0Cpsm = 0, tex0Cou = 0, tex0Cld = 0, tex0Csm = 0;
    // Q2：补齐 CSM2 的 cbw/cov 与 CLUT 槽号/失效序号，彻底阻断跨 CLUT 合批
    uint32_t texClutCbw = 0, texClutCov = 0, clutSlot = 0, clutEpoch = 0;
    // 纹理寻址 clamp
    uint64_t clampPack = 0; // wms|(wmt<<2)|(minu<<8)|(maxu<<24)|(minv<<40)|(maxv<<56) 打包比较
    // texa / tex1
    uint32_t texaPack = 0;  // ta0|(ta1<<8)
    uint32_t tex1Mmin = 0;
    // 混合 / prim 标志
    uint32_t alphaWord = 0, primWord = 0, flagsWord = 0;
    uint16_t scX0 = 0, scY0 = 0, scX1 = 0, scY1 = 0;
    uint8_t ztst = 0, zmask = 0, ate = 0, atst = 0, afail = 0;
    // 测试/状态族：date/pabe/fba/dthe/fge/aa1/scanmsk
    uint8_t date = 0, pabe = 0, fba = 0, dthe = 0, fge = 0, aa1 = 0, scanmsk = 0;
    // round3 B4：补齐此前漏入键的字段（与 CB 打包字段表共用同一真值，避免漂移）
    uint8_t aref = 0, datm = 0, aem = 0, colclamp = 0;
    uint16_t xyOffX = 0, xyOffY = 0;
    uint32_t tex1Pack = 0; // lcm|mxl<<1|mmag<<4|mtba<<5|l<<6|k<<8（k 为有符号 12 位打包）
    uint32_t fogPack = 0;  // fogR|fogG<<8|fogB<<16
    uint64_t dimx = 0;     // round6 R6-4：DIMX 完整 64 位（16 个 4-bit 槽），不再截断为 32 位
    uint32_t ctxt = 0;
    bool operator==(const DrawStateSig &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm && fbmsk == o.fbmsk && zbp == o.zbp && zpsm == o.zpsm &&
               tex0Tbp0 == o.tex0Tbp0 && tex0Tbw == o.tex0Tbw && tex0Psm == o.tex0Psm &&
               tex0Tw == o.tex0Tw && tex0Th == o.tex0Th && tex0Csa == o.tex0Csa &&
               tex0Tfx == o.tex0Tfx && tex0Tcc == o.tex0Tcc && tex0Cbp == o.tex0Cbp && tex0Cpsm == o.tex0Cpsm &&
               tex0Cou == o.tex0Cou && tex0Cld == o.tex0Cld && tex0Csm == o.tex0Csm &&
               texClutCbw == o.texClutCbw && texClutCov == o.texClutCov &&
               clutSlot == o.clutSlot && clutEpoch == o.clutEpoch &&
               clampPack == o.clampPack && texaPack == o.texaPack && tex1Mmin == o.tex1Mmin &&
               alphaWord == o.alphaWord && primWord == o.primWord && flagsWord == o.flagsWord &&
               scX0 == o.scX0 && scY0 == o.scY0 && scX1 == o.scX1 && scY1 == o.scY1 &&
               ztst == o.ztst && zmask == o.zmask && ate == o.ate && atst == o.atst && afail == o.afail &&
               date == o.date && pabe == o.pabe && fba == o.fba && dthe == o.dthe && fge == o.fge &&
               aa1 == o.aa1 && scanmsk == o.scanmsk &&
               aref == o.aref && datm == o.datm && aem == o.aem && colclamp == o.colclamp &&
               xyOffX == o.xyOffX && xyOffY == o.xyOffY && tex1Pack == o.tex1Pack &&
               fogPack == o.fogPack && dimx == o.dimx && ctxt == o.ctxt;
    }
};

DrawStateSig MakeDrawStateSig(const GSPrimitiveBatch &batch, uint32_t clutSlot, uint32_t clutEpoch) noexcept
{
    const auto &gs = batch.state.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);
    DrawStateSig s{};
    s.fbp = gs.frame.fbp; s.fbw = gs.frame.fbw; s.psm = gs.frame.psm; s.fbmsk = gs.frame.fbmsk;
    s.zbp = gs.zbuf.zbp; s.zpsm = gs.zbuf.psm;
    s.tex0Tbp0 = gs.tex0.tbp0; s.tex0Tbw = gs.tex0.tbw; s.tex0Psm = gs.tex0.psm;
    s.tex0Tw = gs.tex0.tw; s.tex0Th = gs.tex0.th; s.tex0Csa = gs.tex0.csa;
    s.tex0Tfx = gs.tex0.tfx; s.tex0Tcc = gs.tex0.tcc;
    s.tex0Cbp = gs.tex0.cbp; s.tex0Cpsm = gs.tex0.cpsm; s.tex0Cou = batch.state.texclut.cou;
    s.tex0Cld = gs.tex0.cld; s.tex0Csm = gs.tex0.csm;
    s.texClutCbw = batch.state.texclut.cbw;
    s.texClutCov = batch.state.texclut.cov;
    s.clutSlot = clutSlot;
    s.clutEpoch = clutEpoch;
    s.clampPack = static_cast<uint64_t>(cl.wms) | (static_cast<uint64_t>(cl.wmt) << 2u) |
                  (static_cast<uint64_t>(cl.minu) << 8u) | (static_cast<uint64_t>(cl.maxu) << 24u) |
                  (static_cast<uint64_t>(cl.minv) << 40u) | (static_cast<uint64_t>(cl.maxv) << 56u);
    s.texaPack = static_cast<uint32_t>(batch.state.texa.ta0 | (batch.state.texa.ta1 << 8u));
    s.tex1Mmin = t1.mmin;
    s.alphaWord = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u) | (alpha.fix << 8u));
    const auto &pr = batch.state.prim;
    s.primWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) | ((pr.fst ? 1u : 0u) << 5));
    s.flagsWord = static_cast<uint32_t>((pr.abe ? 1u : 0u) | ((pr.iip ? 1u : 0u) << 1) | ((pr.tme ? 1u : 0u) << 2) |
                                       ((pr.fge ? 1u : 0u) << 3) | ((batch.state.texa.aem ? 1u : 0u) << 4) |
                                       ((batch.state.linearFilter ? 1u : 0u) << 5) | ((pr.fst ? 1u : 0u) << 6));
    s.scX0 = gs.scissor.x0; s.scY0 = gs.scissor.y0; s.scX1 = gs.scissor.x1; s.scY1 = gs.scissor.y1;
    s.ztst = test.ztst; s.zmask = gs.zbuf.zmask ? 1u : 0u;
    s.ate = test.ate ? 1u : 0u; s.atst = test.atst; s.afail = test.afail;
    s.date = test.date ? 1u : 0u;
    s.pabe = batch.state.pabe ? 1u : 0u;
    s.fba = DecodeFbaReg(gs.fba) ? 1u : 0u;
    s.dthe = DecodeDtheReg(batch.state.dthe) ? 1u : 0u;
    s.fge = pr.fge ? 1u : 0u;
    s.aa1 = pr.aa1 ? 1u : 0u;
    s.scanmsk = DecodeScanmskReg(batch.state.scanmsk);
    // round3 B4：补齐漏键字段
    s.aref = test.aref;
    s.datm = test.datm ? 1u : 0u;
    s.aem = batch.state.texa.aem ? 1u : 0u;
    s.colclamp = DecodeColclampReg(batch.state.colclamp) ? 1u : 0u;
    s.xyOffX = gs.xyoffset.ofx;
    s.xyOffY = gs.xyoffset.ofy;
    // round6 R6-4：mxl/l/k 显式掩码，避免上游脏高位污染相邻位；mmin 已单独存 tex1Mmin 入键比较。
    s.tex1Pack = static_cast<uint32_t>(t1.lcm ? 1u : 0u) |
                  (static_cast<uint32_t>(t1.mxl & 0x7u) << 1u) |
                  (static_cast<uint32_t>(t1.mmag ? 1u : 0u) << 4u) |
                  (static_cast<uint32_t>(t1.mtba ? 1u : 0u) << 5u) |
                  (static_cast<uint32_t>(t1.l & 0x3u) << 6u) |
                  (static_cast<uint32_t>(static_cast<uint16_t>(t1.k & 0xFFFu)) << 8u);
    s.fogPack = static_cast<uint32_t>(batch.state.fogR) |
                (static_cast<uint32_t>(batch.state.fogG) << 8u) |
                (static_cast<uint32_t>(batch.state.fogB) << 16u);
    s.dimx = batch.state.dimx;
    s.ctxt = pr.ctxt ? 1u : 0u;
    return s;
}

// 复用的 CB / 顶点填充：逐图元路径与合批路径共用，避免两份状态打包口径漂移。
void FillCbFromBatch(GsDrawCbCpu &cb, const GSPrimitiveBatch &b, const GSDx11Bbox &box,
                     uint32_t clutSlot, bool useIdxTex) noexcept
{
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u);
    cb.flags[1] = clutSlot;
    // g_flags.z：bit0=CSM2 标志，bit1=索引纹理走 t2(g_idxTex) 标志；不改变 sizeof(GsDrawCbCpu)==416u
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (useIdxTex ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(box.minX);
    cb.bbox[1] = static_cast<uint32_t>(box.minY);
    cb.bbox[2] = static_cast<uint32_t>(box.maxX);
    cb.bbox[3] = static_cast<uint32_t>(box.maxY);

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
}

void FillVertsFromBatch(VsInputCpu *verts, const GSPrimitiveBatch &b) noexcept
{
    // P0-2：TRIANGLELIST 拓扑，每图元 3 顶点（v0,v1,v2），图元间不插入连接点。
    for (uint32_t k = 0u; k < 3u; ++k)
    {
        const auto &sv = b.vertices[k];
        verts[k] = VsInputCpu{{sv.x, sv.y}, {float(sv.r), float(sv.g), float(sv.b), float(sv.a)},
                              {sv.s, sv.t}, sv.q, {sv.u, sv.v}, float(sv.fog), {float(sv.z), 0.0f}};
    }
}
} // namespace

GSDx11Backend::GSDx11Backend(const GSDx11Config &config) noexcept
    : config_(config), cpu_(std::make_unique<GSCpuBackend>())
{
    lastError_[0] = '\0';
}

GSDx11Backend::~GSDx11Backend()
{
    FlushPending();
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->Shutdown();
}

void GSDx11Backend::SetDisplayRegisters(const GSRegisters *regs) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    displayRegs_ = regs;
    if (cpu_) cpu_->SetDisplayRegisters(regs);
}

void GSDx11Backend::SetCpuRasterThreads(uint32_t participants) noexcept
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (cpu_) cpu_->SetRasterThreads(participants);
}

bool GSDx11Backend::TryInitializeDevice(uint8_t *vram, uint32_t vramSize) noexcept
{
    // v2：设备默认构造 + Initialize(cfg)；状态机由 device 内部维护，就绪态不读 env
    device_ = std::make_unique<GSDx11Device>();
    if (!device_->Initialize(config_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Device: %s", device_->LastError());
        return false;
    }
    vram_ = std::make_unique<GSDx11Vram>();
    if (!vram_->Initialize(vram, vramSize, *device_))
    {
        std::snprintf(lastError_, sizeof(lastError_), "Vram: Initialize failed");
        return false;
    }
    shaders_ = std::make_unique<GSDx11Shaders>(*device_, config_);
    if (!shaders_->Initialize())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Shaders: %s", shaders_->LastError());
        return false;
    }
    vertexRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_VERTEX_BUFFER, static_cast<uint32_t>(sizeof(VsInputCpu)), 256u, "gs_vring");
    constRing_ = std::make_unique<GSDx11RingBuffer>(*device_, config_, D3D11_BIND_CONSTANT_BUFFER, static_cast<uint32_t>(sizeof(GsDrawCbCpu)), 64u, "gs_cring");
    if (!vertexRing_->EnsureCreated() || !constRing_->EnsureCreated())
    {
        std::snprintf(lastError_, sizeof(lastError_), "Ring: %s / %s", vertexRing_->LastError(), constRing_->LastError());
        return false;
    }

    // Q2：仅开启 CLUT 开关时初始化；失败时仅粘性关闭 CLUT，不影响非索引 DX11 路径
    clutState_ = std::make_unique<GSDx11ClutState>();
    if (config_.enableClutSample)
    {
        (void)clutState_->Initialize(*device_, vram, vramSize, config_.clutSlots);
    }
    return true;
}

void GSDx11Backend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!cpu_) cpu_ = std::make_unique<GSCpuBackend>();
    cpu_->SetAsync(config_.enableCpuAsync);
    if (displayRegs_ != nullptr) cpu_->SetDisplayRegisters(displayRegs_);
    cpu_->Initialize(vram, vramSize);

    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    deviceLost_ = false;

    if (TryInitializeDevice(vram, vramSize))
    {
        dxReady_ = true;
    }
    else
    {
        dxReady_ = false;
        if (constRing_) constRing_->Shutdown();
        if (vertexRing_) vertexRing_->Shutdown();
        if (shaders_) shaders_->Shutdown();
        if (vram_) vram_->Shutdown();
        if (device_) device_->Shutdown();
    }
}

void GSDx11Backend::Reset()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    clutMemoValid_ = false;
    ++vramWriteEpoch_;
    if (cpu_) cpu_->Reset();

    // 粘性 deviceLost_ 口径：设备已丢失时不在此处强行复活，维持 CPU 接管
    if (dxReady_ && !deviceLost_)
    {
        if (clutState_) clutState_->Reset();
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
        if (vram_) vram_->Reset();
    }
}

void GSDx11Backend::PrepareEvalContext(GSDx11EvalContext &ctx, const GSPrimitiveBatch &batch) const noexcept
{
    const auto &gs = batch.state.context;
    ctx.mode = config_.enableHwRt ? GSDx11PathMode::HwRtExperimental : GSDx11PathMode::UavM1;
    ctx.dxReady = dxReady_;
    ctx.deviceLost = deviceLost_;
    ctx.supportsDualSourceBlend = device_ ? device_->Caps().supportsDualSourceBlend : false;
    // R2-4：混合/纹理门默认仍关（未验风险回退 CPU）；env PS2X_DX11_HW_BLEND /
    // PS2X_DX11_TEXTURE_SAMPLE=1 时放开，走已有 mapBlend 与纹理 PSM/重叠判定。
    ctx.enableHwBlend = config_.hwBlendOpen;
    ctx.enableTextureSample = config_.enableTextureSampling;
    // Q2：配置开启且 clutState_ 就绪（未粘性回退）才放行索引纹理
    ctx.enableClutSample = config_.enableClutSample && (clutState_ && clutState_->Ready());
    ctx.enableCsm2Clut = config_.enableCsm2Clut;
    // v2/A5：hasZ 与 eval 放行条件一致——ZMSK=1 且 ZTST==1(Always) 才算使用深度
    const GSDecodedTestReg ctxTest = DecodeTestReg(gs.test);
    ctx.hasZ = gs.zbuf.zmask && ctxTest.ztst == 1u;
    ctx.fbp = gs.frame.fbp;
    ctx.fbw = gs.frame.fbw;
    ctx.psm = gs.frame.psm;
    ctx.zbp = gs.zbuf.zbp;
    ctx.zpsm = gs.zbuf.psm;
    ctx.scX0 = gs.scissor.x0;
    ctx.scX1 = gs.scissor.x1;
    ctx.scY0 = gs.scissor.y0;
    ctx.scY1 = gs.scissor.y1;
    ctx.batchColorPages = batchColorPages_;
    ctx.batchZPages = batchZPages_;
    if (vram_)
    {
        ctx.gpuColorPages = vram_->GpuColorPages();
        ctx.gpuZPages = vram_->GpuZPages();
    }
}

void GSDx11Backend::Submit(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (!dxReady_ || deviceLost_)
    {
        ++fallbackCount_;
        if (cpu_) cpu_->Submit(batch);
        return;
    }

    // P1-4 合批层级：累积由 sameStateBatching 独立控制（enableBatching 为总开关）。
    // 两个开关都关时才每图元先冲刷挂起图元、保证严格保序；任一开启即累积进 pending_。
    if (!config_.enableBatching && !config_.sameStateBatching && !pending_.empty()) FlushPending();

    GSDx11EvalContext evalCtx{};
    PrepareEvalContext(evalCtx, batch);
    const GSDx11EvalResult res = hwEvaluate(batch, evalCtx);
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
        return;
    }

    uint32_t drawClutSlot = clutSlotCursor_;
    uint32_t drawClutEpoch = clutEpoch_;

    // Q2：索引纹理入队前完成 CSM2 槽更新与 R8_UINT 索引纹理就绪校验；
    // 若资源创建失败则仅粘性关闭 CLUT 并回退本图元至 CPU，不触发整卡 OnDeviceLost。
    const auto &st = batch.state;
    const auto &gs = st.context;
    if (st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm))
    {
        bool clutOk = (clutState_ && clutState_->Ready());
        if (clutOk && gs.tex0.csm != 0u)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CSM2 预检回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit csm2 precheck device lost");
            clutOk = clutState_->EnsureCsm2ForDraw(
                gs.tex0, st.texclut, static_cast<uint32_t>(vramWriteEpoch_), drawClutSlot, drawClutEpoch);
            if (clutOk)
            {
                clutSlotCursor_ = drawClutSlot;
                clutEpoch_ = drawClutEpoch;
            }
        }
        else if (clutOk && gs.tex0.csm == 0u)
        {
            // R7-3：CSM1 绑定取 CLUT 模块自跟踪的 CSM1 槽/代次，不沿用可能被 CSM2 污染的游标。
            drawClutSlot = clutState_->Csm1Slot();
            drawClutEpoch = clutState_->Csm1Epoch();
            clutSlotCursor_ = drawClutSlot;
            clutEpoch_ = drawClutEpoch;
        }
        if (clutOk)
        {
            // R7-7：索引纹理读取前，若存在在途异步槽，先排干避免读到未回收旧 hostVram_。
            if (vram_ && vram_->HasInFlightPull())
            {
                FlushPending();
                vram_->PullGpu();
                if (device_ && !device_->Ready()) OnDeviceLost("Submit index-tex drain device lost");
            }
            clutOk = (clutState_->EnsureIndexedTexSrv(
                          gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_)) != nullptr);
        }
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            clutMemoValid_ = false;
            if (clutState_) clutState_->InvalidateVramCache();
            return;
        }
    }

    const GSDx11Bbox box = computePrimBbox(batch);
    const GSDx11BlendMapping bm = mapBlend(
        batch.state.prim, DecodeAlphaReg(batch.state.context.alpha), evalCtx.supportsDualSourceBlend, false);
    pending_.push_back(PendingBatch{batch, bm, box, drawClutSlot, drawClutEpoch});

    auto estimateColorPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：frame.fbp 为页单位，estimate 第一参数按块单位（256B/块）解释，先 <<5 换算。
        const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(fbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.frame.psm, b);
        return EstimateTargetPagesFast(fbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.frame.psm, b);
    };
    auto estimateZPages = [&](const GSDx11Bbox &b) {
        // round6 R6-1：zbuf.zbp 为页单位，同样 <<5 转块单位再入 estimate。
        const uint32_t zbpBlocks = batch.state.context.zbuf.zbp << 5u;
        if (config_.preciseDirtyPages)
            return EstimateTargetPagesPrecise(zbpBlocks, batch.state.context.frame.fbw,
                                              batch.state.context.zbuf.psm, b);
        return EstimateTargetPagesFast(zbpBlocks, batch.state.context.frame.fbw,
                                        batch.state.context.zbuf.psm, b);
    };
    batchColorPages_.orWith(estimateColorPages(box));
    // v2/A5：放行图元 zmask=1，深度页随 zmask 跟踪（只读 Z 测试已在 eval 门拒回 CPU）
    if (batch.state.context.zbuf.zmask)
    {
        batchZPages_.orWith(estimateZPages(box));
    }
    ++acceptedCount_;
}

void GSDx11Backend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // v2/A7：CLUT 备忘录追加比较纹理基址/宽度/PSM，避免 tbp0/tbw/psm 变化时误判同 CLUT
    const bool sameClut = clutMemoValid_ && clutMemoEpoch_ == vramWriteEpoch_ &&
                          lastClutTex0_.tbp0 == tex0.tbp0 && lastClutTex0_.tbw == tex0.tbw &&
                          lastClutTex0_.psm == tex0.psm &&
                          lastClutTex0_.cbp == tex0.cbp && lastClutTex0_.cpsm == tex0.cpsm &&
                          lastClutTex0_.csm == tex0.csm && lastClutTex0_.csa == tex0.csa &&
                          lastClutTex0_.cld == tex0.cld && lastClutReg_.cbw == texclut.cbw &&
                          lastClutReg_.cou == texclut.cou && lastClutReg_.cov == texclut.cov;
    if (sameClut)
    {
        ++clutSkipCount_;
        return;
    }

    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }
    if (cpu_) cpu_->LoadClut(tex0, texclut);

    if (dxReady_ && !deviceLost_ && config_.enableClutSample && clutState_ && clutState_->Ready())
    {
        uint32_t newSlot = clutSlotCursor_;
        uint32_t newEpoch = clutEpoch_;
        if (clutState_->LoadClut(tex0, texclut, static_cast<uint32_t>(vramWriteEpoch_), newSlot, newEpoch))
        {
            clutSlotCursor_ = newSlot;
            clutEpoch_ = newEpoch;
        }
    }
    else
    {
        clutSlotCursor_ = (clutSlotCursor_ + 1u) % config_.clutSlots;
        ++clutEpoch_;
    }
    lastClutTex0_ = tex0;
    lastClutReg_ = texclut;
    clutMemoEpoch_ = vramWriteEpoch_;
    clutMemoValid_ = true;
}

void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽与残留 GPU 脏页，
        // 否则随后 PushGpu 会用旧 hostVram_ 覆写并剔除未收割的显示页/离屏脏页。
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}

void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽与残留 GPU 脏页，避免旧 hostVram_ 覆写在途显示页。
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}

void GSDx11Backend::Flush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (cpu_) cpu_->Flush();
    if (device_ && dxReady_ && !deviceLost_)
    {
        device_->NoteFlush();
        if (device_->CheckDeviceRemoved()) OnDeviceLost(device_->LastError());
    }
}

void GSDx11Backend::TextureFlush()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (cpu_) cpu_->TextureFlush();
    // 同步 CPU 侧最新纹理上传至 GPU VRAM 副本
    if (vram_ && dxReady_ && !deviceLost_) vram_->PushGpu();
}

void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1：只要存在在途异步槽或残留 GPU 脏页，Sync 都必须排干；不能只看 gpuWroteSinceSync_，
        // 否则 Present 异步回读后未收割的槽与离屏脏页会被后续 Sync 跳过。
        const bool needPull = gpuWroteSinceSync_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            // 仅在排干确认无在途槽且无残留脏页时才清标记；异步路径可能仍有在途槽，保留标记。
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
                gpuWroteSinceSync_ = false;
        }
    }
    if (cpu_) cpu_->Sync(reason);
}

PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // 一期呈现边界：GPU 脏页 PullGpu 回拷 host 后由 CPU Present 产出 PresentationFrame 交 raylib；
    // 二期再议独立 IDXGISwapChain1。设备丢失时跳过 GPU 步骤直接返回 CPU 帧。
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        // P1-5：显示区域（display1/2 矩形）∩ GPU 脏页集再回拷；无 GPU 写（脏页空）则跳过。
        // regionPresentPull=false 时回退整块脏页回拷（旧行为）。
        if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
            // R7-1：异步回读或保留离屏脏页时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页才清标记。
            if (!useAsyncPull && !config_.regionPresentPull &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty())
            {
                gpuWroteSinceSync_ = false;
            }
        }
        if (vertexRing_) vertexRing_->EndFrame();
        if (constRing_) constRing_->EndFrame();
    }
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}

bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // v2/A4：先 PullGpu 回拷 GPU 脏页，再走 cpu_ 的 PS2 swizzle 地址解析（vram_ 内线性偏移仅为占位）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("ReadVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径同样经 cpu_ swizzle 落到 host VRAM，再整页标脏待 PushGpu
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend*>(this)->FlushPending();
    // 一期 host VRAM 为权威：先 PullGpu 回拷 GPU 脏页，再交给 CPU 侧快照，避免拿到 GPU 副本偏差
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend*>(this)->OnDeviceLost("SnapshotVram device lost");
        gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}

GSTransferSnapshot GSDx11Backend::GetTransferSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return cpu_ ? cpu_->GetTransferSnapshot() : GSTransferSnapshot{};
}

bool GSDx11Backend::BindAndDrawBatch(const PendingBatch &item) noexcept
{
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    // R2-1：新行为不在每图元 Flush/Sync/PushGpu；CPU 排干与 PushGpu 只在批边界
    // （FlushPending 进入绘制循环前）做一次。旧的每图元排空由
    // PS2X_DX11_BATCH_DRAIN=0 恢复（旧代码保留在下面分支）。
    if (!config_.batchFlushDrain)
    {
        // 旧路径：每图元先排空 CPU 侧，避免 GPU 读到半写入的 4MiB VRAM。
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        vram_->PushGpu();
    }
    vram_->UnbindUav();

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(3u, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    const auto &b = item.batch;
    const auto &st = b.state;
    const auto &gs = st.context;
    const GSDecodedTestReg test = DecodeTestReg(gs.test);
    const GSDecodedAlphaReg alpha = DecodeAlphaReg(gs.alpha);
    const GSDecodedClampReg cl = DecodeClampReg(gs.clamp);
    const GSDecodedTex1Reg t1 = DecodeTex1Reg(gs.tex1);

    const bool isIndexed = st.prim.tme && IsIndexedTexPsmBackend(gs.tex0.psm);
    ID3D11ShaderResourceView *clutSrv = nullptr;
    ID3D11ShaderResourceView *idxSrv = nullptr;
    if (isIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        clutSrv = clutState_->ClutSrv();
        idxSrv = clutState_->EnsureIndexedTexSrv(gs.tex0, st.textureWidth, st.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (clutSrv == nullptr || idxSrv == nullptr) return false;
    }

    GsDrawCbCpu cb{};
    cb.fbInfo[0] = gs.frame.fbp; cb.fbInfo[1] = gs.frame.fbw; cb.fbInfo[2] = gs.frame.psm; cb.fbInfo[3] = gs.frame.fbmsk;
    cb.zInfo[0] = gs.zbuf.zbp; cb.zInfo[1] = gs.zbuf.psm; cb.zInfo[2] = test.ztst; cb.zInfo[3] = gs.zbuf.zmask ? 1u : 0u;
    cb.scissor[0] = gs.scissor.x0; cb.scissor[1] = gs.scissor.y0; cb.scissor[2] = gs.scissor.x1; cb.scissor[3] = gs.scissor.y1;
    cb.texInfo[0] = gs.tex0.tbp0 * 256u; cb.texInfo[1] = gs.tex0.tbw; cb.texInfo[2] = gs.tex0.psm; cb.texInfo[3] = gs.tex0.tfx;
    cb.texSize[0] = st.textureWidth; cb.texSize[1] = st.textureHeight; cb.texSize[2] = gs.tex0.tw; cb.texSize[3] = gs.tex0.th;
    cb.texClut[0] = gs.tex0.cbp; cb.texClut[1] = gs.tex0.cpsm; cb.texClut[2] = st.texclut.cou; cb.texClut[3] = gs.tex0.csa;
    cb.texClamp[0] = static_cast<uint32_t>(cl.wms | (cl.wmt << 2u));
    cb.texClamp[1] = static_cast<uint32_t>(cl.minu | (cl.maxu << 16u));
    cb.texClamp[2] = static_cast<uint32_t>(cl.minv | (cl.maxv << 16u));
    cb.texClamp[3] = t1.mmin;
    cb.alphaState[0] = static_cast<uint32_t>(alpha.a | (alpha.b << 2u) | (alpha.c << 4u) | (alpha.d << 6u));
    cb.alphaState[1] = alpha.fix;
    cb.alphaState[2] = static_cast<uint32_t>(st.texa.ta0 | (st.texa.ta1 << 8u));
    cb.alphaState[3] = gs.tex0.tcc;
    cb.flags[0] = (st.prim.abe ? 1u : 0u) | (st.prim.iip ? 2u : 0u) | (st.prim.tme ? 4u : 0u) |
                  (st.prim.fge ? 8u : 0u) | (st.texa.aem ? 16u : 0u) | (st.linearFilter ? 32u : 0u) |
                  (st.prim.fst ? 64u : 0u);
    cb.flags[1] = item.clutSlot;
    cb.flags[2] = (gs.tex0.csm != 0u ? 1u : 0u) | (isIndexed ? 2u : 0u);
    cb.flags[3] = 0u;
    cb.bbox[0] = static_cast<uint32_t>(item.bbox.minX);
    cb.bbox[1] = static_cast<uint32_t>(item.bbox.minY);
    cb.bbox[2] = static_cast<uint32_t>(item.bbox.maxX);
    cb.bbox[3] = static_cast<uint32_t>(item.bbox.maxY);
    // cb.mask[4][4] 已零初始化，保留 16B 步长掩码槽供后续扩展

    for (uint32_t i = 0u; i < 3u; ++i)
    {
        const auto &v = b.vertices[i];
        cb.vPos[i][0] = v.x; cb.vPos[i][1] = v.y; cb.vPos[i][2] = v.q; cb.vPos[i][3] = static_cast<float>(v.fog);
        cb.vCol[i][0] = v.r; cb.vCol[i][1] = v.g; cb.vCol[i][2] = v.b; cb.vCol[i][3] = v.a;
        cb.vTex[i][0] = v.s; cb.vTex[i][1] = v.t; cb.vTex[i][2] = v.u; cb.vTex[i][3] = v.v;
        const uint64_t zBits = std::bit_cast<uint64_t>(v.z);
        cb.vZBits[i][0] = static_cast<uint32_t>(zBits & 0xFFFFFFFFull);
        cb.vZBits[i][1] = static_cast<uint32_t>(zBits >> 32u);
    }
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    FillVertsFromBatch(verts, b);

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    // 绑定 t0(512xclutSlots R32_UINT)、t1(非索引纹理)、t2(索引纹理 R8_UINT)
    ID3D11ShaderResourceView *srvs[4] = {
        clutSrv,
        (config_.enableTextureSampling && !isIndexed) ? vram_->TexSrv() : nullptr,
        idxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(item.blend); bs != nullptr)
    {
        const float bf[4] = {item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor, item.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !gs.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    // D3D11 PS UAV 通过 OMSetRenderTargetsAndUnorderedAccessViews 绑至 u0
    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(3u, 0u); // 单图元 3 顶点三角（TRIANGLELIST）

    // 绘制结束显式解绑 UAV 与 t0..t3 SRV，防止驱动状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

bool GSDx11Backend::BindAndDrawGroup(const std::vector<PendingBatch> &items, size_t start, size_t count) noexcept
{
    if (count == 0u) return true;
    if (!device_ || !device_->Ready() || !shaders_ || !shaders_->Ready() || !vram_ || !vram_->Ready())
        return false;
    ID3D11DeviceContext *ctx = device_->Context();
    if (ctx == nullptr) return false;

    const PendingBatch &first = items[start];
    const uint32_t vertCount = 3u * static_cast<uint32_t>(count);

    const auto &gSt = first.batch.state;
    const auto &gGs = gSt.context;
    const bool gIsIndexed = gSt.prim.tme && IsIndexedTexPsmBackend(gGs.tex0.psm);
    ID3D11ShaderResourceView *gClutSrv = nullptr;
    ID3D11ShaderResourceView *gIdxSrv = nullptr;
    if (gIsIndexed)
    {
        if (!clutState_ || !clutState_->Ready()) return false;
        gClutSrv = clutState_->ClutSrv();
        gIdxSrv = clutState_->EnsureIndexedTexSrv(gGs.tex0, gSt.textureWidth, gSt.textureHeight, static_cast<uint32_t>(vramWriteEpoch_));
        if (gClutSrv == nullptr || gIdxSrv == nullptr) return false;
    }

    GSDx11RingSlice vSlice{}, cSlice{};
    if (!vertexRing_->Alloc(vertCount, vSlice)) return false;
    if (!constRing_->Alloc(1u, cSlice))
    {
        vertexRing_->UnmapSlice(vSlice);
        return false;
    }

    GsDrawCbCpu cb{};
    FillCbFromBatch(cb, first.batch, first.bbox, first.clutSlot, gIsIndexed);
    std::memcpy(cSlice.mapped, &cb, sizeof(cb));

    auto *verts = static_cast<VsInputCpu *>(vSlice.mapped);
    for (size_t i = 0u; i < count; ++i)
        FillVertsFromBatch(verts + 3u * i, items[start + i].batch);

    // D3D11 要求 Draw 前解除动态缓冲映射
    vertexRing_->UnmapSlice(vSlice);
    constRing_->UnmapSlice(cSlice);

    const D3D11_VIEWPORT vp{0.0f, 0.0f, 2048.0f, 2048.0f, 0.0f, 1.0f};
    ctx->RSSetViewports(1u, &vp);
    ctx->IASetInputLayout(shaders_->Layout());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    const UINT stride = sizeof(VsInputCpu);
    const UINT offset = vSlice.offset;
    ctx->IASetVertexBuffers(0u, 1u, &vSlice.buffer, &stride, &offset);

    ctx->VSSetShader(shaders_->Vs(), nullptr, 0u);
    ctx->PSSetShader(shaders_->Ps(), nullptr, 0u);
    ctx->VSSetConstantBuffers(0u, 1u, &cSlice.buffer);
    ctx->PSSetConstantBuffers(0u, 1u, &cSlice.buffer);

    ID3D11SamplerState *pointSamp = shaders_->PointSampler();
    ID3D11SamplerState *linSamp = shaders_->LinearSampler();
    ctx->PSSetSamplers(0u, 1u, &pointSamp);
    ctx->PSSetSamplers(1u, 1u, &linSamp);

    ID3D11ShaderResourceView *srvs[4] = {
        gClutSrv,
        (config_.enableTextureSampling && !gIsIndexed) ? vram_->TexSrv() : nullptr,
        gIdxSrv,
        nullptr,
    };
    ctx->PSSetShaderResources(0u, 4u, srvs);

    if (ID3D11BlendState *bs = shaders_->GetBlendState(first.blend); bs != nullptr)
    {
        const float bf[4] = {first.blend.blendFactor, first.blend.blendFactor,
                             first.blend.blendFactor, first.blend.blendFactor};
        ctx->OMSetBlendState(bs, bf, 0xFFFFFFFFu);
    }
    const GSDecodedTestReg test = DecodeTestReg(first.batch.state.context.test);
    if (ID3D11DepthStencilState *ds = shaders_->GetDepthState(mapDepthFunc(test.ztst), !first.batch.state.context.zbuf.zmask); ds != nullptr)
    {
        ctx->OMSetDepthStencilState(ds, 0u);
    }

    ID3D11UnorderedAccessView *uav = vram_->Uav();
    ctx->OMSetRenderTargetsAndUnorderedAccessViews(0u, nullptr, nullptr, 0u, 1u, &uav, nullptr);
    vram_->MarkUavBound(true);

    ctx->Draw(vertCount, 0u);

    // 绘制结束解绑 UAV 与 t0..t3 SRV，防止状态粘连到下一批次
    vram_->UnbindUav();
    ID3D11ShaderResourceView *nullSrvs[4] = {nullptr, nullptr, nullptr, nullptr};
    ctx->PSSetShaderResources(0u, 4u, nullSrvs);
    return true;
}

void GSDx11Backend::FlushPending() noexcept
{
    if (pending_.empty()) return;
    if (!dxReady_ || deviceLost_)
    {
        for (const auto &item : pending_)
        {
            if (cpu_) cpu_->Submit(item.batch);
        }
        pending_.clear();
        batchColorPages_.clearAll();
        batchZPages_.clearAll();
        return;
    }

    // R2-1：批边界排空一次（新行为）。旧逐图元排空保留在 BindAndDrawBatch 内，由
    // PS2X_DX11_BATCH_DRAIN=0 启用。
    if (config_.batchFlushDrain)
    {
        if (cpu_) { cpu_->Flush(); cpu_->Sync(GSSyncReason::Finish); }
        if (vram_)
        {
            vram_->PushGpu();
            vram_->CopyTextureMirror(); // P1-1：flush 边界同步只读纹理镜像
        }
    }

    bool drewOk = true;
    if (config_.sameStateBatching)
    {
        // R2-3：同状态签名连续图元合批进一次 Draw(3*n)（TRIANGLELIST），状态/重叠才拆批。
        size_t i = 0u;
        while (i < pending_.size())
        {
            const DrawStateSig key = MakeDrawStateSig(pending_[i].batch, pending_[i].clutSlot, pending_[i].clutEpoch);
            size_t e = i + 1u;
            while (e < pending_.size())
            {
                if (MakeDrawStateSig(pending_[e].batch, pending_[e].clutSlot, pending_[e].clutEpoch) != key) break;
                // P0-3：仅 HW_RT（ROP/Early-Z 保序）允许跨重叠图元合批；UAV 软路径
                // 新图元与当前批内任一已入队图元 bbox 相交即拆批（agx round5 复核：
                // 仅判相邻会漏拆 A-C 跨接，必须与批内全部已有图元比较），保证后提交
                // 图元覆盖前者的写序。
                if (!config_.enableHwRt)
                {
                    bool conflict = false;
                    for (size_t j = i; j < e; ++j)
                    {
                        if (bboxIntersects(pending_[j].bbox, pending_[e].bbox)) { conflict = true; break; }
                    }
                    if (conflict) break;
                }
                ++e;
            }
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                OnDeviceLost("BindAndDrawGroup failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
            i = e;
        }
    }
    else
    {
        // 旧路径：逐图元发射，失败即标记设备丢失并按序回退剩余图元至 CPU。
        for (size_t i = 0u; i < pending_.size(); ++i)
        {
            if (!BindAndDrawBatch(pending_[i]))
            {
                OnDeviceLost("BindAndDrawBatch failed");
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                }
                drewOk = false;
                break;
            }
        }
    }
    if (drewOk && !deviceLost_ && vram_)
    {
        vram_->GpuColorPages().orWith(batchColorPages_);
        vram_->GpuZPages().orWith(batchZPages_);
        gpuWroteSinceSync_ = true;
    }
    pending_.clear();
    batchColorPages_.clearAll();
    batchZPages_.clearAll();
    MaybeLogStats();
}

void GSDx11Backend::MaybeLogStats() noexcept
{
    if (!config_.statsLogging) return;
    static uint32_t counter = 0u;
    const uint32_t interval = config_.diagIntervalFrames == 0u ? 60u : config_.diagIntervalFrames;
    if (++counter < interval) return;
    counter = 0u;
    std::fprintf(stderr, "[dx11-stats] accepted=%llu fallback=%llu clutSkip=%llu\n",
                 static_cast<unsigned long long>(acceptedCount_),
                 static_cast<unsigned long long>(fallbackCount_),
                 static_cast<unsigned long long>(clutSkipCount_));
    for (size_t i = 0u; i < rejectCounts_.size(); ++i)
    {
        if (rejectCounts_[i] != 0u)
            std::fprintf(stderr, "  reject[%s]=%llu\n",
                         RejectReasonName(static_cast<GSDx11RejectReason>(i)),
                         static_cast<unsigned long long>(rejectCounts_[i]));
    }
}

void GSDx11Backend::OnDeviceLost(const char *reason) noexcept
{
    deviceLost_ = true;
    dxReady_ = false;
    std::snprintf(lastError_, sizeof(lastError_), "DeviceLost: %s", reason != nullptr ? reason : "unknown");
    if (clutState_) clutState_->Shutdown();
    if (constRing_) constRing_->Shutdown();
    if (vertexRing_) vertexRing_->Shutdown();
    if (shaders_) shaders_->Shutdown();
    if (vram_) vram_->Shutdown();
    if (device_) device_->MarkLost(true, reason, 0);
}

std::unique_ptr<GSRasterBackend> CreateGSDx11Backend(const GSDx11Config &config)
{
    return std::make_unique<GSDx11Backend>(config);
}

std::unique_ptr<GSRasterBackend> CreateGSRasterBackendFromEnv(const GSRegisters *displayRegs)
{
    const GSDx11Config &cfg = LoadGSDx11ConfigFromEnv();
    if (cfg.backend == GSDx11BackendChoice::Dx11)
    {
        auto dx = std::make_unique<GSDx11Backend>(cfg);
        if (displayRegs != nullptr) dx->SetDisplayRegisters(displayRegs);
        return dx;
    }
    auto cpu = std::make_unique<GSCpuBackend>();
    if (displayRegs != nullptr) cpu->SetDisplayRegisters(displayRegs);
    return cpu;
}

----- END FILE -----


----- FILE: ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp -----
#include "runtime/gs/gs_cpu_backend.h"
#include "ThreadNaming.h"
#include "runtime/gs/ps2_gs_common.h"
#include "runtime/gs/ps2_gs_psmct16.h"
#include "runtime/gs/ps2_gs_psmct32.h"
#include "runtime/gs/ps2_gs_psmt4.h"
#include "runtime/gs/ps2_gs_psmt8.h"
#include "runtime/gs/ps2_gs_memory.h"
#include "runtime/ps2_memory.h"
#include "ps2_log.h"
#include "gs_cpu_dirty_present.h"
#include "gs_cpu_opt_helpers.h"
#include <atomic>
#include <algorithm>
#include <chrono>
#include <string>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
#include <condition_variable>
#include <functional>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace GSInternal;

namespace
{
    // PS2X_GS_STATS=1 prints where GS time goes every 5 s. Rasterizer bands add their counters once per
    // pass, so leaving this compiled in costs a predictable branch per primitive.
    bool gsStatsEnabled()
    {
        static const bool enabled = std::getenv("PS2X_GS_STATS") != nullptr;
        return enabled;
    }

    enum GSTimeCategory : uint32_t
    {
        kTimeTracked,
        kTimeUntracked,
        kTimeSerialBatch,
        kTimeAlone,
        kTimeClut,
        kTimeTransfer,
        kTimeUpload,
        kTimeCapture,
        kTimeClear,
        kTimeSubmitOther,
        kTimeOther,
        kTimeIdle,
        kTimeCount,
    };
    const char *const kTimeNames[kTimeCount] = {"tracked", "untracked", "serialBatch", "alone", "clut", "transfer",
                                                "upload", "capture", "clear", "submitOther", "other", "idle"};
    const char *const kFlushNames[] = {"full", "targetChange", "targetOverlap", "readsPendingWrites", "writesPendingReads",
                                       "trackMismatch", "drawAlone", "clut", "transfer", "textureFlush", "capture", "idle",
                                       "readback", "other"};

    struct GSStatCounters
    {
        std::atomic<uint64_t> prims[8]{};
        std::atomic<uint64_t> texturedPrims{};
        std::atomic<uint64_t> batches[3]{};      // tracked, untracked parallel, serial
        std::atomic<uint64_t> batchPrims[3]{};
        std::atomic<uint64_t> batchPixels[3]{};
        std::atomic<uint64_t> alonePrims{};
        std::atomic<uint64_t> trackStart[2]{}; // a primitive sampling its own target, or a page queued ones draw
        std::atomic<uint32_t> trackSample[7]{};
        std::atomic<uint64_t> flushes[16]{};
        std::atomic<uint64_t> undoEntries{};
        std::atomic<uint64_t> boxPixels{};
        std::atomic<uint64_t> insidePixels{};
        std::atomic<uint64_t> writtenPixels{};
        std::atomic<uint64_t> texSamples{};
        std::atomic<uint64_t> bigBoxPixels{};
        std::atomic<uint64_t> bigInsidePixels{};
        std::atomic<uint64_t> timeNs[kTimeCount]{};
        std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
    };

    GSStatCounters &gsStats()
    {
        static GSStatCounters counters;
        return counters;
    }

    uint64_t take(std::atomic<uint64_t> &counter)
    {
        return counter.exchange(0u, std::memory_order_relaxed);
    }

    void printGsStatsIfDue()
    {
        GSStatCounters &s = gsStats();
        const auto now = std::chrono::steady_clock::now();
        const double seconds = std::chrono::duration<double>(now - s.last).count();
        if (seconds < 5.0)
            return;
        s.last = now;
        const double perSec = 1.0 / seconds;
        std::fprintf(stderr, "[gsstats] prims/s point=%.0f line=%.0f tri=%.0f tristrip=%.0f trifan=%.0f sprite=%.0f textured=%.0f alone=%.0f\n",
                     take(s.prims[0]) * perSec, (take(s.prims[1]) + take(s.prims[2])) * perSec, take(s.prims[3]) * perSec,
                     take(s.prims[4]) * perSec, take(s.prims[5]) * perSec, take(s.prims[6]) * perSec, take(s.texturedPrims) * perSec,
                     take(s.alonePrims) * perSec);
        const char *batchNames[3] = {"tracked", "untracked", "serial"};
        for (int i = 0; i < 3; ++i)
        {
            const uint64_t batches = take(s.batches[i]);
            const uint64_t prims = take(s.batchPrims[i]);
            const uint64_t pixels = take(s.batchPixels[i]);
            std::fprintf(stderr, "[gsstats] batches %s/s=%.1f prims/batch=%.1f boxpx/batch=%.0f\n", batchNames[i], batches * perSec,
                         batches ? double(prims) / batches : 0.0, batches ? double(pixels) / batches : 0.0);
        }
        std::string flushes;
        for (size_t i = 0; i < sizeof(kFlushNames) / sizeof(kFlushNames[0]); ++i)
        {
            const uint64_t count = take(s.flushes[i]);
            if (count)
                flushes += " " + std::string(kFlushNames[i]) + "=" + std::to_string(static_cast<uint64_t>(count * perSec));
        }
        std::fprintf(stderr, "[gsstats] flushes/s%s\n", flushes.c_str());
        std::fprintf(stderr, "[gsstats] tracked starts/s self=%.1f cross=%.1f; last: fbp=%u fpsm=0x%x zbp=%u zpsm=0x%x tbp0=%u tpsm=0x%x prim=%u\n",
                     take(s.trackStart[0]) * perSec, take(s.trackStart[1]) * perSec, s.trackSample[0].load(), s.trackSample[1].load(),
                     s.trackSample[2].load(), s.trackSample[3].load(), s.trackSample[4].load(), s.trackSample[5].load(), s.trackSample[6].load());
        std::fprintf(stderr, "[gsstats] Mpx/s box=%.2f inside=%.2f written=%.2f texsamples=%.2f bigbox=%.2f biginside=%.2f undo=%.2f\n",
                     take(s.boxPixels) * perSec * 1e-6, take(s.insidePixels) * perSec * 1e-6, take(s.writtenPixels) * perSec * 1e-6,
                     take(s.texSamples) * perSec * 1e-6, take(s.bigBoxPixels) * perSec * 1e-6, take(s.bigInsidePixels) * perSec * 1e-6,
                     take(s.undoEntries) * perSec * 1e-6);
        std::string times;
        for (uint32_t i = 0; i < kTimeCount; ++i)
        {
            char item[64];
            std::snprintf(item, sizeof(item), " %s=%.1f%%", kTimeNames[i], take(s.timeNs[i]) * 1e-9 * perSec * 100.0);
            times += item;
        }
        std::fprintf(stderr, "[gsstats] gs-thread time%s\n", times.c_str());
    }

    // Adds wall time to one category while in scope, excluding nested timers so categories sum to the total.
    thread_local uint64_t t_nestedNs = 0u;
    class GSStatTimer
    {
    public:
        explicit GSStatTimer(uint32_t category)
            : m_category(category), m_enabled(gsStatsEnabled())
        {
            if (!m_enabled)
                return;
            m_outerNested = t_nestedNs;
            t_nestedNs = 0u;
            m_start = std::chrono::steady_clock::now();
        }
        ~GSStatTimer()
        {
            if (!m_enabled)
                return;
            const uint64_t elapsed = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - m_start).count());
            gsStats().timeNs[m_category].fetch_add(elapsed - std::min(elapsed, t_nestedNs), std::memory_order_relaxed);
            t_nestedNs = m_outerNested + elapsed;
        }

    private:
        uint32_t m_category;
        bool m_enabled;
        uint64_t m_outerNested = 0u;
        std::chrono::steady_clock::time_point m_start;
    };

    float fabsQ(float q)
    {
        return (std::fabs(q) > 1.0e-8f) ? q : 1.0f;
    }

    u16 Rgba8888ToRgba5551(u32 c)
    {
        uint32_t r = ((c >> 0) & 0xFF) >> 3;
        uint32_t g = ((c >> 8) & 0xFF) >> 3;
        uint32_t b = ((c >> 16) & 0xFF) >> 3;
        uint32_t a = ((c >> 24) & 0xFF) >> 7;

        return (r | (g << 5) | (b << 10) | (a << 15));
    }

    u32 Rgba5551ToRgba8888(u16 c)
    {
        u32 r = ((c >> 0) & 0x1F) << 3;
        u32 g = ((c >> 5) & 0x1F) << 3;
        u32 b = ((c >> 10) & 0x1F) << 3;
        u32 a = ((c >> 15) & 0x01) << 7;

        return (r | (g << 8) | (b << 16) | (a << 24));
    }

    u32 pack32(u8 r, u8 g, u8 b, u8 a)
    {
        return static_cast<u32>(r) | (g << 8) | (b << 16) | (a << 24);
    }

    uint32_t applyTexa(const GSTexaReg &texa, uint8_t psm, uint32_t texel)
    {
        if (psm == GS_PSM_CT32)
            return texel;

        const uint8_t r = static_cast<uint8_t>(texel & 0xFFu);
        const uint8_t g = static_cast<uint8_t>((texel >> 8) & 0xFFu);
        const uint8_t b = static_cast<uint8_t>((texel >> 16) & 0xFFu);
        const bool rgbZero = r == 0u && g == 0u && b == 0u;
        uint8_t a = static_cast<uint8_t>((texel >> 24) & 0xFFu);

        switch (psm)
        {
        case GS_PSM_CT24:
            a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            if ((a & 0x80u) != 0u)
                a = texa.ta1;
            else
                a = (texa.aem && rgbZero) ? 0u : texa.ta0;
            break;
        default:
            break;
        }

        return (texel & 0x00FFFFFFu) | (static_cast<uint32_t>(a) << 24);
    }

    uint32_t addrPSMCT16Family(uint32_t basePtr, uint32_t width, uint8_t psm, uint32_t x, uint32_t y)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
            return GSPSMCT16::addrPSMCT16(basePtr, width, x, y);
        case GS_PSM_CT16S:
            return GSPSMCT16::addrPSMCT16S(basePtr, width, x, y);
        case GS_PSM_Z16:
            return GSPSMCT16::addrPSMZ16(basePtr, width, x, y);
        case GS_PSM_Z16S:
            return GSPSMCT16::addrPSMZ16S(basePtr, width, x, y);
        default:
            return 0u;
        }
    }


    // Conservative VRAM page sets, used to decide when the texture page cache must snapshot a page.
    constexpr uint32_t kVramPageCount = GSMem::MEMORY_SIZE / GSMem::TexturePageCache::kPageSize;

    struct PageSpan
    {
        uint32_t first = 0;
        uint32_t count = 0;
    };

    void psmPageShift(uint32_t psm, uint32_t &widthShift, uint32_t &heightShift)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
            widthShift = 6u;
            heightShift = 6u;
            break;
        case GS_PSM_T8:
            widthShift = 7u;
            heightShift = 6u;
            break;
        case GS_PSM_T4:
            widthShift = 7u;
            heightShift = 7u;
            break;
        default:
            widthShift = 6u;
            heightShift = 5u;
            break;
        }
    }

    // Pages a buffer can touch for pixels in [x, maxX] x [y, maxY]. A base block that is not page aligned
    // spills its swizzled blocks into the following page, so that page is included too.
    PageSpan pageSpan(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x, uint32_t y, uint32_t maxX, uint32_t maxY)
    {
        uint32_t widthShift = 6u;
        uint32_t heightShift = 5u;
        psmPageShift(psm, widthShift, heightShift);
        const uint64_t stride = (bw * 64u) >> widthShift;
        const uint64_t first = baseBlock / 32u + (y >> heightShift) * stride + (x >> widthShift);
        const uint64_t last = baseBlock / 32u + (maxY >> heightShift) * stride + (maxX >> widthShift) + ((baseBlock % 32u) != 0u ? 1u : 0u);
        PageSpan span{};
        span.first = static_cast<uint32_t>(first % kVramPageCount);
        span.count = static_cast<uint32_t>(std::min<uint64_t>(last - first + 1u, kVramPageCount));
        return span;
    }

    bool spanHasPage(const PageSpan &span, uint32_t page)
    {
        return ((page + kVramPageCount - span.first) % kVramPageCount) < span.count;
    }

    bool spansOverlap(const PageSpan &a, const PageSpan &b)
    {
        if (a.count == 0u || b.count == 0u)
            return false;
        return a.count + b.count > kVramPageCount || spanHasPage(a, b.first) || spanHasPage(b, a.first);
    }


    // Palette versions are unique across backends: expanded palettes are cached per thread, and a new
    // backend can reuse a destroyed one's address.
    uint64_t nextClutGeneration()
    {
        static std::atomic<uint64_t> generation{0};
        return generation.fetch_add(1u, std::memory_order_relaxed) + 1u;
    }

    std::atomic<uint32_t> s_debugPrimitiveCount{0};
    std::atomic<uint32_t> s_debugPixelCount{0};
    std::atomic<uint32_t> s_debugContext1PrimitiveCount{0};
    std::atomic<uint32_t> s_debugFbp150PixelCount{0};

    int wrapTextureCoordinate(int coordinate,
                              int textureSize,
                              uint8_t mode,
                              uint16_t regionMin,
                              uint16_t regionMax)
    {
        switch (mode & 0x3u)
        {
        case 0: // REPEAT
            return static_cast<int>(static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(textureSize - 1));
        case 1: // CLAMP
            return clampInt(coordinate, 0, textureSize - 1);
        case 2: // REGION_CLAMP
            return std::min(std::max(coordinate, static_cast<int>(regionMin)), static_cast<int>(regionMax));
        case 3: // REGION_REPEAT
            return static_cast<int>((static_cast<uint32_t>(coordinate) & static_cast<uint32_t>(regionMin)) | static_cast<uint32_t>(regionMax));
        default:
            return coordinate;
        }
    }

    PS2_FORCE_INLINE bool passesAlphaTest(uint64_t testReg, uint8_t alpha)
    {
        if ((testReg & 0x1u) == 0u)
            return true;

        const uint8_t atst = static_cast<uint8_t>((testReg >> 1) & 0x7u);
        const uint8_t aref = static_cast<uint8_t>((testReg >> 4) & 0xFFu);

        switch (atst)
        {
        case 0:
            return false;
        case 1:
            return true;
        case 2:
            return alpha < aref;
        case 3:
            return alpha <= aref;
        case 4:
            return alpha == aref;
        case 5:
            return alpha >= aref;
        case 6:
            return alpha > aref;
        case 7:
            return alpha != aref;
        default:
            return true;
        }
    }

    struct PixelWriteMask
    {
        bool writeRgb = true;
        bool writeAlpha = true;
        bool writeDepth = true;

        bool writesFramebuffer() const
        {
            return writeRgb || writeAlpha;
        }

        bool writesAnything() const
        {
            return writesFramebuffer() || writeDepth;
        }
    };

    // Runs for every pixel; as a call it showed up on its own in raster profiles.
    PS2_FORCE_INLINE PixelWriteMask classifyAlphaTest(uint64_t testReg, uint8_t alpha, uint8_t framePsm)
    {
        const bool pass = passesAlphaTest(testReg, alpha);
        if (pass)
            return {};

        // TEST.AFAIL controls what happens when the alpha comparison fails.
        switch (static_cast<uint8_t>((testReg >> 12) & 0x3u))
        {
        case 1: // FB_ONLY
            return {true, true, false};
        case 2: // ZB_ONLY
            return {false, false, true};
        case 3: // RGB_ONLY
            // RGB_ONLY is only distinct for RGBA32. The GS treats it as
            // FB_ONLY for RGB24 and RGBA16 framebuffers.
            if (framePsm == GS_PSM_CT32)
                return {true, false, false};
            return {true, true, false};
        case 0: // KEEP
        default:
            return {false, false, false};
        }
    }

    bool passesDestinationAlphaTest(uint64_t testReg, uint8_t framePsm, uint32_t rawFramebufferPixel)
    {
        const bool date = ((testReg >> 14) & 0x1u) != 0u;
        if (!date)
            return true;

        const bool datm = ((testReg >> 15) & 0x1u) != 0u;
        switch (framePsm)
        {
        case GS_PSM_CT32:
            return (((rawFramebufferPixel >> 31) & 0x1u) != 0u) == datm;
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
            return (((rawFramebufferPixel >> 15) & 0x1u) != 0u) == datm;
        case GS_PSM_CT24:
            // RGB24 has no destination alpha, so DATE always passes.
            return true;
        default:
            return true;
        }
    }

    struct TextureCombineResult
    {
        uint8_t r;
        uint8_t g;
        uint8_t b;
        uint8_t a;
    };

    TextureCombineResult combineTexture(const GSTex0Reg &tex,
                                        uint8_t vr,
                                        uint8_t vg,
                                        uint8_t vb,
                                        uint8_t va,
                                        uint8_t tr,
                                        uint8_t tg,
                                        uint8_t tb,
                                        uint8_t ta)
    {
        const bool textureHasAlpha = tex.tcc != 0u;
        TextureCombineResult out{tr, tg, tb, textureHasAlpha ? ta : va};

        switch (tex.tfx)
        {
        case 0: // MODULATE
            out.r = clampU8((tr * vr) >> 7);
            out.g = clampU8((tg * vg) >> 7);
            out.b = clampU8((tb * vb) >> 7);
            out.a = textureHasAlpha ? clampU8((ta * va) >> 7) : va;
            break;
        case 1: // DECAL
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        case 2: // HIGHLIGHT
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? clampU8(ta + va) : va;
            break;
        case 3: // HIGHLIGHT2
            out.r = clampU8(((tr * vr) >> 7) + va);
            out.g = clampU8(((tg * vg) >> 7) + va);
            out.b = clampU8(((tb * vb) >> 7) + va);
            out.a = textureHasAlpha ? ta : va;
            break;
        default:
            out.r = tr;
            out.g = tg;
            out.b = tb;
            out.a = textureHasAlpha ? ta : va;
            break;
        }

        return out;
    }

    uint32_t swizzleClutIndexCSM1(uint32_t index)
    {
        // CSM1 swaps address bits 3 and 4. Preserve the remaining bits:
        // 16-bit CLUTs expose a ninth address bit through CSA[4].
        return (index & ~0x18u) | ((index & 0x08u) << 1u) | ((index & 0x10u) >> 1u);
    }

    bool isFourBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T4 || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool isEightBitIndexedPsm(uint8_t psm)
    {
        return psm == GS_PSM_T8 || psm == GS_PSM_T8H;
    }

    uint8_t lerpChannel(uint8_t c00, uint8_t c10, uint8_t c01, uint8_t c11, float fx, float fy)
    {
        const float top = static_cast<float>(c00) + (static_cast<float>(c10) - static_cast<float>(c00)) * fx;
        const float bottom = static_cast<float>(c01) + (static_cast<float>(c11) - static_cast<float>(c01)) * fx;
        return clampU8(static_cast<int>(std::lround(top + (bottom - top) * fy)));
    }

    // lerpChannel for all four channels at once. Only for weights in [0, 1], where every intermediate stays
    // within the channels' range and the vector rounding (fused multiply-adds, then round half away from
    // zero) gives what the scalar code computes.
    uint32_t lerpTexels(uint32_t c00, uint32_t c10, uint32_t c01, uint32_t c11, float fx, float fy)
    {
#if defined(__ARM_NEON)
        auto channels = [](uint32_t texel)
        {
            const uint8x8_t bytes = vreinterpret_u8_u32(vdup_n_u32(texel));
            return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
        };
        const float32x4_t f00 = channels(c00);
        const float32x4_t f10 = channels(c10);
        const float32x4_t f01 = channels(c01);
        const float32x4_t f11 = channels(c11);
        const float32x4_t top = vfmaq_n_f32(f00, vsubq_f32(f10, f00), fx);
        const float32x4_t bottom = vfmaq_n_f32(f01, vsubq_f32(f11, f01), fx);
        const uint32x4_t rounded = vreinterpretq_u32_s32(vcvtaq_s32_f32(vfmaq_n_f32(top, vsubq_f32(bottom, top), fy)));
        const uint8x8_t packed = vmovn_u16(vcombine_u16(vmovn_u32(rounded), vdup_n_u16(0)));
        return vget_lane_u32(vreinterpret_u32_u8(packed), 0);
#else
        uint32_t out = 0u;
        for (uint32_t shift = 0; shift < 32u; shift += 8u)
            out |= static_cast<uint32_t>(lerpChannel(static_cast<uint8_t>(c00 >> shift), static_cast<uint8_t>(c10 >> shift),
                                                     static_cast<uint8_t>(c01 >> shift), static_cast<uint8_t>(c11 >> shift), fx, fy))
                   << shift;
        return out;
#endif
    }
}

namespace
{
    static constexpr uint32_t kDefaultDisplayWidth = 640u;
    static constexpr uint32_t kDefaultDisplayHeight = 448u;
    static constexpr uint32_t kHostFrameWidth = 640u;
    static constexpr uint32_t kHostFrameHeight = 512u;

    uint16_t encodeFramePixelPSMCT16(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
    {
        return static_cast<uint16_t>(((r >> 3) & 0x1Fu) |
                                     (((g >> 3) & 0x1Fu) << 5) |
                                     (((b >> 3) & 0x1Fu) << 10) |
                                     ((a >= 0x40u) ? 0x8000u : 0u));
    }

    void decodeDisplaySize(uint64_t display64, uint32_t &outWidth, uint32_t &outHeight)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);

        outWidth = (dw + 1u) / (magh + 1u);
        outHeight = dh + 1u;
        if (outWidth < 64u || outHeight < 64u)
        {
            outWidth = kDefaultDisplayWidth;
            outHeight = kDefaultDisplayHeight;
        }
        outWidth = std::min<uint32_t>(outWidth, kHostFrameWidth);
        outHeight = std::min<uint32_t>(outHeight, kHostFrameHeight);
    }

    GSFrameReg decodeDisplayFrame(uint64_t dispfb64)
    {
        GSFrameReg frame{};
        frame.fbp = static_cast<uint32_t>(dispfb64 & 0x1FFu);
        frame.fbw = static_cast<uint32_t>((dispfb64 >> 9) & 0x3Fu);
        frame.psm = static_cast<uint8_t>((dispfb64 >> 15) & 0x1Fu);
        return frame;
    }

    struct GSDisplayReadOrigin
    {
        uint32_t x = 0u;
        uint32_t y = 0u;
    };

    GSDisplayReadOrigin decodeDisplayReadOrigin(uint64_t dispfb64)
    {
        return {
            static_cast<uint32_t>((dispfb64 >> 32) & 0x7FFu),
            static_cast<uint32_t>((dispfb64 >> 43) & 0x7FFu)};
    }

    bool hasDisplaySetup(uint64_t display64, const GSFrameReg &frame)
    {
        const uint32_t dw = static_cast<uint32_t>((display64 >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display64 >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display64 >> 23) & 0x0Fu);
        return frame.fbw != 0u || dw != 0u || dh != 0u || magh != 0u;
    }

    struct GSPmodeState
    {
        bool enableCrt1 = false;
        bool enableCrt2 = false;
        bool mmod = false;
        bool amod = false;
        bool slbg = false;
        uint8_t alp = 0u;
    };

    GSPmodeState decodePmode(uint64_t pmode64)
    {
        return {
            (pmode64 & 0x1ull) != 0ull,
            (pmode64 & 0x2ull) != 0ull,
            ((pmode64 >> 5) & 0x1ull) != 0ull,
            ((pmode64 >> 6) & 0x1ull) != 0ull,
            ((pmode64 >> 7) & 0x1ull) != 0ull,
            static_cast<uint8_t>((pmode64 >> 8) & 0xFFu)};
    }

    struct GSSmode2State
    {
        bool interlaced = false;
        bool frameMode = true;
    };

    GSSmode2State decodeSMode2(uint64_t smode2)
    {
        return {(smode2 & 0x1ull) != 0ull, ((smode2 >> 1) & 0x1ull) != 0ull};
    }

    void normalizePresentationAlpha(std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        for (uint32_t y = 0; y < height; ++y)
        {
            uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
                row[x * 4u + 3u] = 255u;
        }
    }

    uint8_t blendPresentationChannel(uint8_t src, uint8_t dst, uint32_t factor)
    {
        const int delta = static_cast<int>(src) - static_cast<int>(dst);
        return GSInternal::clampU8(static_cast<int>(dst) + ((delta * static_cast<int>(factor)) / 255));
    }

    uint32_t countNonBlackPixels(const std::vector<uint8_t> &pixels, uint32_t width, uint32_t height)
    {
        uint32_t count = 0u;
        for (uint32_t y = 0; y < height; ++y)
        {
            const uint8_t *row = pixels.data() + y * kHostFrameWidth * 4u;
            for (uint32_t x = 0; x < width; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                    ++count;
            }
        }
        return count;
    }
}

GSCpuBackend::GSCpuBackend()
{
    using namespace GSMem;
    static std::once_flag lookupTablesOnce;
    std::call_once(lookupTablesOnce, []()
                   { InitLookupTables(); });
    for (size_t i = 0; i < kPsmHandlerCount; ++i)
    {
        switch (i)
        {
        case GS_PSM_CT32:
            m_readVramFuncs[i] = ReadCT32;
            m_writeVramFuncs[i] = WriteCT32;
            break;
        case GS_PSM_CT24:
            m_readVramFuncs[i] = ReadCT24;
            m_writeVramFuncs[i] = WriteCT24;
            break;
        case GS_PSM_CT16:
            m_readVramFuncs[i] = ReadCT16;
            m_writeVramFuncs[i] = WriteCT16;
            break;
        case GS_PSM_CT16S:
            m_readVramFuncs[i] = ReadCT16S;
            m_writeVramFuncs[i] = WriteCT16S;
            break;
        case GS_PSM_T8:
            m_readVramFuncs[i] = ReadP8;
            m_writeVramFuncs[i] = WriteP8;
            break;
        case GS_PSM_T8H:
            m_readVramFuncs[i] = ReadP8H;
            m_writeVramFuncs[i] = WriteP8H;
            break;
        case GS_PSM_T4:
            m_readVramFuncs[i] = ReadP4;
            m_writeVramFuncs[i] = WriteP4;
            break;
        case GS_PSM_T4HH:
            m_readVramFuncs[i] = ReadP4HH;
            m_writeVramFuncs[i] = WriteP4HH;
            break;
        case GS_PSM_T4HL:
            m_readVramFuncs[i] = ReadP4HL;
            m_writeVramFuncs[i] = WriteP4HL;
            break;
        case GS_PSM_Z32:
            m_readVramFuncs[i] = ReadZ32;
            m_writeVramFuncs[i] = WriteZ32;
            break;
        case GS_PSM_Z24:
            m_readVramFuncs[i] = ReadZ24;
            m_writeVramFuncs[i] = WriteZ24;
            break;
        case GS_PSM_Z16:
            m_readVramFuncs[i] = ReadZ16;
            m_writeVramFuncs[i] = WriteZ16;
            break;
        case GS_PSM_Z16S:
            m_readVramFuncs[i] = ReadZ16S;
            m_writeVramFuncs[i] = WriteZ16S;
            break;
        default:
            m_readVramFuncs[i] = ReadNull;
            m_writeVramFuncs[i] = WriteNull;
            break;
        }
    }
    Reset();
}



class GSCpuBackend::RasterWorkers
{
public:
    explicit RasterWorkers(uint32_t participants)
        : m_participants(participants)
    {
        for (uint32_t index = 1; index < participants; ++index)
            m_threads.emplace_back([this, index]() { loop(index); });
    }

    ~RasterWorkers()
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_stop = true;
        }
        m_start.notify_all();
        for (std::thread &thread : m_threads)
            thread.join();
    }

    uint32_t participants() const { return m_participants; }

    // Starts job on the worker threads only; the caller joins it with finish(), which also runs it on the
    // calling thread so the caller helps with whatever is left instead of waiting.
    void start(const std::function<void(uint32_t)> *job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
    }

    void finish()
    {
        (*m_job)(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

    // Runs band(i) for i in [0, bands), each once, with every participant taking the next band as it
    // finishes one, so a band that was estimated low does not leave the others waiting.
    void runBands(uint32_t bands, const std::function<void(uint32_t)> &band)
    {
        std::atomic<uint32_t> next{0u};
        const std::function<void(uint32_t)> job = [&](uint32_t)
        {
            for (uint32_t i = next.fetch_add(1u, std::memory_order_relaxed); i < bands; i = next.fetch_add(1u, std::memory_order_relaxed))
                band(i);
        };
        run(job);
    }

    // Runs job(i) for every participant; the caller is participant 0.
    void run(const std::function<void(uint32_t)> &job)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_job = &job;
            m_remaining = m_participants - 1u;
            ++m_generation;
        }
        m_start.notify_all();
        job(0u);
        std::unique_lock<std::mutex> lock(m_mutex);
        m_done.wait(lock, [this]() { return m_remaining == 0u; });
        m_job = nullptr;
    }

private:
    void loop(uint32_t index)
    {
        uint64_t seen = 0;
        for (;;)
        {
            const std::function<void(uint32_t)> *job = nullptr;
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                m_start.wait(lock, [&]() { return m_stop || m_generation != seen; });
                if (m_stop)
                    return;
                seen = m_generation;
                job = m_job;
            }
            (*job)(index);
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (--m_remaining == 0u)
                    m_done.notify_one();
            }
        }
    }

    uint32_t m_participants = 1;
    std::vector<std::thread> m_threads;
    std::mutex m_mutex;
    std::condition_variable m_start;
    std::condition_variable m_done;
    const std::function<void(uint32_t)> *m_job = nullptr;
    uint64_t m_generation = 0;
    uint32_t m_remaining = 0;
    bool m_stop = false;
};

namespace
{
    uint32_t defaultRasterParticipants()
    {
        static const uint32_t participants = []()
        {
            if (const char *value = std::getenv("PS2X_GS_THREADS"))
                return static_cast<uint32_t>(std::clamp(std::atoi(value), 1, 16));
            // The EE game thread and the host window each need a core; 3D scenes are fill-rate bound and
            // keep scaling with every raster thread up to that (20 -> 27 vblanks/s on 8 cores going 4 -> 6).
            const uint32_t cores = std::max(1u, std::thread::hardware_concurrency());
            return std::clamp(cores > 2u ? cores - 2u : 1u, 1u, 8u);
        }();
        return participants;
    }

    constexpr size_t kMaxPendingPrimitives = 8192u;
    // Row ranges per participant: pixel estimates are only bounding boxes, and a participant can run on a
    // slow core or be preempted, so ranges down to single 8-row groups taken on demand keep every participant
    // busy until the batch ends (4 per participant left workers 16% idle in 3D scenes).
    constexpr uint32_t kBandsPerWorker = 32u;
    constexpr uint64_t kMaxPendingPixels = 1u << 22u;
    // Below this, waking the workers costs more than drawing the batch on the calling thread.
    constexpr uint64_t kMinParallelPixels = 16384u;

    // T8H/T4HL/T4HH texels are the top byte of 32-bit words, which RGB24/Z24 writes never change, so such a
    // texture can share pages with a 24-bit colour or depth buffer without depending on what is drawn.
    bool readsTopByteOnly(uint32_t psm)
    {
        return psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH;
    }

    bool keepsTopByte(uint32_t psm)
    {
        return psm == GS_PSM_CT24 || psm == GS_PSM_Z24;
    }

    // The pages of a span as a mask. Queueing tests and marks several spans of a whole frame per primitive,
    // which bit by bit cost the GS thread more than 5% of its time in 3D scenes.
    std::bitset<512> spanMask(const PageSpan &span)
    {
        std::bitset<512> mask;
        if (span.count == 0u)
            return mask;
        if (span.count >= 512u)
            return mask.set();
        mask.set();
        mask >>= 512u - span.count;
        if (span.first + span.count <= 512u)
            return mask << span.first;
        return (mask << span.first) | (mask >> (512u - span.first));
    }

    void markPages(std::bitset<512> &pages, const PageSpan &span)
    {
        pages |= spanMask(span);
    }

    bool anyPage(const std::bitset<512> &pages, const PageSpan &span)
    {
        return (pages & spanMask(span)).any();
    }

    struct PixelBounds
    {
        int x0 = 0;
        int y0 = 0;
        int x1 = -1;
        int y1 = -1;

        bool empty() const { return x1 < x0 || y1 < y0; }
        uint64_t area() const { return empty() ? 0u : static_cast<uint64_t>(x1 - x0 + 1) * static_cast<uint64_t>(y1 - y0 + 1); }
    };

    // Pixels a primitive can draw: its vertex box (rounded outwards, as every rasterizer stays inside it)
    // within the scissor.
    PixelBounds primitiveBounds(const GSPrimitiveBatch &batch)
    {
        const auto &ctx = batch.state.context;
        float minX = batch.vertices[0].x, maxX = minX, minY = batch.vertices[0].y, maxY = minY;
        for (uint32_t i = 1; i < std::min<uint32_t>(batch.vertexCount, 3u); ++i)
        {
            minX = std::min(minX, batch.vertices[i].x);
            maxX = std::max(maxX, batch.vertices[i].x);
            minY = std::min(minY, batch.vertices[i].y);
            maxY = std::max(maxY, batch.vertices[i].y);
        }
        auto toPixel = [](double value, int offset, int lo, int hi)
        {
            const double pixel = value - static_cast<double>(offset);
            if (!(pixel >= static_cast<double>(lo)))
                return lo;
            if (pixel > static_cast<double>(hi))
                return hi;
            return static_cast<int>(pixel);
        };
        const int ofx = static_cast<int>(ctx.xyoffset.ofx >> 4);
        const int ofy = static_cast<int>(ctx.xyoffset.ofy >> 4);
        const int sx0 = static_cast<int>(ctx.scissor.x0), sx1 = static_cast<int>(ctx.scissor.x1);
        const int sy0 = static_cast<int>(ctx.scissor.y0), sy1 = static_cast<int>(ctx.scissor.y1);
        PixelBounds bounds;
        if (std::isnan(minX) || std::isnan(maxX) || std::isnan(minY) || std::isnan(maxY))
            return {sx0, sy0, sx1, sy1};
        if (maxX - ofx < sx0 || minX - ofx > sx1 + 1 || maxY - ofy < sy0 || minY - ofy > sy1 + 1)
            return bounds;
        bounds.x0 = toPixel(std::floor(static_cast<double>(minX)), ofx, sx0, sx1);
        bounds.x1 = toPixel(std::ceil(static_cast<double>(maxX)), ofx, sx0, sx1);
        bounds.y0 = toPixel(std::floor(static_cast<double>(minY)), ofy, sy0, sy1);
        bounds.y1 = toPixel(std::ceil(static_cast<double>(maxY)), ofy, sy0, sy1);
        return bounds;
    }

    // Each row also costs some setup besides its pixels.
    constexpr uint64_t kRowCost = 8u;

    void addRowWeights(std::array<uint64_t, 256> &weights, const PixelBounds &bounds)
    {
        if (bounds.empty())
            return;
        const uint64_t width = static_cast<uint64_t>(bounds.x1 - bounds.x0 + 1) + kRowCost;
        for (int group = bounds.y0 >> 3; group <= (bounds.y1 >> 3) && group < 256; ++group)
        {
            const int rows = std::min(bounds.y1, group * 8 + 7) - std::max(bounds.y0, group * 8) + 1;
            weights[static_cast<size_t>(group)] += width * static_cast<uint64_t>(rows);
        }
    }
}

void GSCpuBackend::BalanceRows(const RowWeights &weights, uint32_t participants, std::vector<RowRange> &ranges)
{
    // Contiguous ranges keep each band's writes together; cuts fall between 8-row groups, which no
    // swizzled block straddles.
    ranges.assign(participants, RowRange{});
    uint64_t total = 0u;
    for (uint64_t weight : weights)
        total += weight;
    uint64_t sum = 0u;
    uint32_t band = 0u;
    int begin = std::numeric_limits<int>::min();
    for (uint32_t group = 0; group < kRowGroups && band + 1u < participants; ++group)
    {
        sum += weights[group];
        while (band + 1u < participants && sum * participants >= total * (band + 1u))
        {
            const int end = static_cast<int>((group + 1u) * 8u);
            ranges[band] = {begin, end};
            begin = end;
            ++band;
        }
    }
    ranges[band] = {begin, std::numeric_limits<int>::max()};
}

void GSCpuBackend::OrderBands(const RowWeights &weights, const std::vector<RowRange> &ranges, std::vector<uint32_t> &order)
{
    // Heaviest first: a heavy band taken last keeps every other participant waiting for it at the end of
    // the batch.
    std::vector<uint64_t> load(ranges.size(), 0u);
    for (size_t i = 0; i < ranges.size(); ++i)
    {
        const int64_t begin = std::max<int64_t>(ranges[i].begin, 0);
        const int64_t end = std::min<int64_t>(ranges[i].end, static_cast<int64_t>(kRowGroups) * 8);
        for (int64_t group = begin / 8; group < (end + 7) / 8; ++group)
            load[i] += weights[static_cast<size_t>(group)];
    }
    order.resize(ranges.size());
    for (uint32_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return load[a] > load[b]; });
}

GSCpuBackend::~GSCpuBackend()
{
    SetAsync(false);
    // Workers must not outlive the batch they draw, nor the batch the backend that owns it.
    std::lock_guard<std::mutex> lock(m_mutex);
    WaitInFlightUnlocked();
}

void GSCpuBackend::SetRasterThreads(uint32_t participants)
{
    WaitForQueue();
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Other);
    m_rasterParticipants = participants;
}

uint32_t GSCpuBackend::RasterParticipants() const
{
    return m_rasterParticipants != 0u ? m_rasterParticipants : defaultRasterParticipants();
}

void GSCpuBackend::QueuePrimitive(const GSPrimitiveBatch &batch)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);
    PageSpan texture{};
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
    }
    // T8H/T4HL/T4HH sample only the top byte of 32-bit words, which RGB24/Z24 writes leave alone, so
    // such reads do not depend on the order of those writes.
    const bool topReader = texture.count != 0u && readsTopByteOnly(ctx.tex0.psm);
    const PageSpan frameTop = keepsTopByte(ctx.frame.psm) ? PageSpan{} : frame;
    const PageSpan depthTop = keepsTopByte(ctx.zbuf.psm) ? PageSpan{} : depth;
    auto readsChanged = [&](const PageSpan &written, const PageSpan &writtenTop)
    {
        return topReader ? spansOverlap(texture, writtenTop) : spansOverlap(texture, written);
    };

    // A pixel's colour and depth must not share memory, and the primitive must not sample anything its
    // own writes change; otherwise it is drawn alone, in order.
    if (spansOverlap(frame, depth) || (texture.count != 0u && (readsChanged(frame, frameTop) || readsChanged(depth, depthTop))))
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }
    const bool selfAlias = texture.count != 0u && (spansOverlap(texture, frame) || spansOverlap(texture, depth));
    // Tracked batches log overwritten words through direct target addressing, and rely on every
    // primitive reading a texel before writing a pixel and on all of them writing the same pages.
    const bool samplesEveryPixel = state.prim.type == GS_PRIM_SPRITE || state.prim.type == GS_PRIM_TRIANGLE ||
                                   state.prim.type == GS_PRIM_TRISTRIP || state.prim.type == GS_PRIM_TRIFAN;
    const bool trackable = state.prim.tme && samplesEveryPixel && GSMem::TargetPixelOffset(ctx.frame.psm) && GSMem::TargetPixelOffset(ctx.zbuf.psm);
    if (selfAlias && !trackable)
    {
        FlushPendingUnlocked(FlushReason::DrawAlone);
        GSStatTimer timer(kTimeAlone);
        if (gsStatsEnabled())
            gsStats().alonePrims.fetch_add(1u, std::memory_order_relaxed);
        DrawPrimitive(batch);
        return;
    }

    // Every queued primitive must address colour and depth the same way, so a pixel's bytes stay on the
    // row range that owns the pixel.
    const uint64_t targetKey = (static_cast<uint64_t>(ctx.frame.fbp) << 0u) ^ (static_cast<uint64_t>(fbw) << 12u) ^
                               (static_cast<uint64_t>(ctx.frame.psm) << 20u) ^ (static_cast<uint64_t>(ctx.zbuf.zbp) << 28u) ^
                               (static_cast<uint64_t>(ctx.zbuf.psm) << 40u) ^ (1ull << 63u);
    const uint64_t spanKey = (static_cast<uint64_t>(frame.first) << 0u) | (static_cast<uint64_t>(frame.count) << 16u) |
                             (static_cast<uint64_t>(depth.first) << 32u) | (static_cast<uint64_t>(depth.count) << 48u);
    auto aliasesPending = [&]()
    {
        return selfAlias || anyPage(m_pendingWritePages, texture) || anyPage(m_pendingTexturePages, frame) ||
               anyPage(m_pendingTexturePages, depth);
    };
    if (!m_pending.empty())
    {
        const bool readsPendingWrites = topReader ? anyPage(m_pendingTopWritePages, texture) : anyPage(m_pendingWritePages, texture);
        const bool writesPendingReads = anyPage(m_pendingFullTexturePages, frame) || anyPage(m_pendingFullTexturePages, depth) ||
                                        anyPage(m_pendingTexturePages, frameTop) || anyPage(m_pendingTexturePages, depthTop);
        const bool tracked = m_pendingTracked || aliasesPending();
        // An untracked batch that already let a palette load read VRAM cannot become tracked (see LoadClutNow).
        const bool canTrack = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey &&
                              (m_pendingTracked || m_pendingClutReadIndex == 0u);
        FlushReason reason = FlushReason::Count;
        if (targetKey != m_pendingTargetKey)
            reason = FlushReason::TargetChange;
        else if (anyPage(m_pendingDepthPages, frame) || anyPage(m_pendingFramePages, depth))
            reason = FlushReason::TargetOverlap;
        else if (readsPendingWrites)
            reason = FlushReason::ReadsPendingWrites;
        else if (writesPendingReads)
            reason = FlushReason::WritesPendingReads;
        else if (tracked && !canTrack)
            reason = FlushReason::TrackMismatch;
        if (reason != FlushReason::Count)
            FlushPendingAsyncUnlocked(reason);
    }
    if (m_pending.empty())
    {
        m_pendingSpanKey = spanKey;
        m_pendingTrackable = trackable;
    }
    m_pendingTrackable = m_pendingTrackable && trackable && spanKey == m_pendingSpanKey;
    if (!m_pendingTracked && aliasesPending())
    {
        m_pendingTracked = true;
        if (gsStatsEnabled())
        {
            GSStatCounters &stats = gsStats();
            stats.trackStart[selfAlias ? 0 : 1].fetch_add(1u, std::memory_order_relaxed);
            stats.trackSample[0] = ctx.frame.fbp;
            stats.trackSample[1] = ctx.frame.psm;
            stats.trackSample[2] = ctx.zbuf.zbp;
            stats.trackSample[3] = ctx.zbuf.psm;
            stats.trackSample[4] = ctx.tex0.tbp0;
            stats.trackSample[5] = ctx.tex0.psm;
            stats.trackSample[6] = state.prim.type;
        }
    }

    m_pendingTargetKey = targetKey;
    markPages(m_pendingWritePages, frame);
    markPages(m_pendingWritePages, depth);
    markPages(m_pendingFramePages, frame);
    markPages(m_pendingDepthPages, depth);
    markPages(m_pendingTopWritePages, frameTop);
    markPages(m_pendingTopWritePages, depthTop);
    markPages(m_pendingTexturePages, texture);
    if (!topReader)
        markPages(m_pendingFullTexturePages, texture);
    int32_t clutIndex = -1;
    if (state.prim.tme && (isFourBitIndexedPsm(ctx.tex0.psm) || isEightBitIndexedPsm(ctx.tex0.psm)))
    {
        const uint64_t clutKey = (static_cast<uint64_t>(ctx.tex0.cpsm) << 0u) | (static_cast<uint64_t>(ctx.tex0.csm) << 8u) |
                                 (static_cast<uint64_t>(ctx.tex0.csa) << 16u) | (static_cast<uint64_t>(ctx.tex0.psm) << 24u) |
                                 (static_cast<uint64_t>(state.texa.ta0) << 32u) | (static_cast<uint64_t>(state.texa.ta1) << 40u) |
                                 (static_cast<uint64_t>(state.texa.aem ? 1u : 0u) << 48u);
        if (m_pendingCluts.empty() || m_pendingClutGeneration != m_clutGeneration || m_pendingClutKey != clutKey)
        {
            m_pendingCluts.emplace_back();
            ExpandClut(state, m_pendingCluts.back().data());
            m_pendingClutGeneration = m_clutGeneration;
            m_pendingClutKey = clutKey;
        }
        clutIndex = static_cast<int32_t>(m_pendingCluts.size() - 1u);
    }
    m_pendingClutIndex.push_back(clutIndex);
    m_pending.push_back(batch);
    const PixelBounds bounds = primitiveBounds(batch);
    // A row of slack on each side: bands only use this to skip primitives that cannot reach them.
    m_pendingRows.push_back(bounds.empty() ? RowRange{0, -1} : RowRange{bounds.y0 - 1, bounds.y1 + 1});
    addRowWeights(m_pendingRowWeights, bounds);
    m_pendingPixels += bounds.area();
    if (m_pending.size() >= kMaxPendingPrimitives || m_pendingPixels >= kMaxPendingPixels)
        FlushPendingAsyncUnlocked(FlushReason::Full);
}

void GSCpuBackend::ClearPendingUnlocked()
{
    m_pending.clear();
    m_pendingCluts.clear();
    m_pendingClutIndex.clear();
    m_pendingRows.clear();
    m_pendingClutGeneration = UINT64_MAX;
    m_pendingClutReadIndex = 0u;
    m_pendingWritePages.reset();
    m_pendingTexturePages.reset();
    m_pendingFramePages.reset();
    m_pendingDepthPages.reset();
    m_pendingFullTexturePages.reset();
    m_pendingTopWritePages.reset();
    m_pendingTracked = false;
    m_pendingTrackable = true;
    m_pendingPixels = 0u;
    m_pendingRowWeights.fill(0u);
}

void GSCpuBackend::AddRasterStats(const RasterStats &stats)
{
    GSStatCounters &s = gsStats();
    s.boxPixels.fetch_add(stats.boxPixels, std::memory_order_relaxed);
    s.insidePixels.fetch_add(stats.insidePixels, std::memory_order_relaxed);
    s.writtenPixels.fetch_add(stats.writtenPixels, std::memory_order_relaxed);
    s.texSamples.fetch_add(stats.texSamples, std::memory_order_relaxed);
    s.bigBoxPixels.fetch_add(stats.bigBoxPixels, std::memory_order_relaxed);
    s.bigInsidePixels.fetch_add(stats.bigInsidePixels, std::memory_order_relaxed);
}

void GSCpuBackend::FlushPendingUnlocked(FlushReason reason)
{
    FlushPendingAsyncUnlocked(reason);
    WaitInFlightUnlocked();
}

void GSCpuBackend::WaitInFlightUnlocked()
{
    if (!m_inflight.active)
        return;
    InFlight &f = m_inflight;
    if (!f.inlineBand)
    {
        GSStatTimer timer(f.tracked ? kTimeTracked : kTimeUntracked);
        m_workers->finish();
    }
    f.active = false;
    for (uint32_t i = 0; i < f.bandStats.size(); ++i)
    {
        AddRasterStats(f.bandStats[i]);
        if (f.tracked)
            gsStats().undoEntries.fetch_add(m_undoLogs[i].size(), std::memory_order_relaxed);
    }
    if (f.tracked)
        FinishTracked();
    else
        FinishUntracked();
}

void GSCpuBackend::FlushPendingAsyncUnlocked(FlushReason reason)
{
    // One batch in flight at a time: the next one may sample what this one draws.
    WaitInFlightUnlocked();
    if (m_pending.empty())
        return;
    const bool statsEnabled = gsStatsEnabled();
    if (statsEnabled)
        gsStats().flushes[static_cast<size_t>(reason)].fetch_add(1u, std::memory_order_relaxed);

    bool parallel = m_pendingPixels >= kMinParallelPixels && RasterParticipants() > 1u;
    // A tracked batch too small to wake the workers is still drawn as a band, on this thread: drawn serially
    // it would get palette loads queued in between wrong (see LoadClutNow).
    bool inlineBand = false;
    uint32_t livePage = 0u;
    if (m_pendingTracked && m_texturePageCache.MatchesVram(m_vram))
    {
        // Bands read pages in place; the serial cache state is rebuilt afterwards from VRAM.
        inlineBand = !parallel;
        parallel = true;
    }
    else if (parallel && m_pendingTracked)
    {
        parallel = false;
    }
    else if (parallel && !m_texturePageCache.LivePage(livePage) && m_texturePageCache.CachedPage(livePage))
    {
        // Workers read pages in place, which matches a copied page only if VRAM still holds the same bytes.
        if (!m_texturePageCache.MatchesVram(m_vram))
            parallel = false;
        else
            m_texturePageCache.MakeLive();
    }

    const int kind = parallel ? (m_pendingTracked ? 0 : 1) : 2;
    if (statsEnabled)
    {
        GSStatCounters &stats = gsStats();
        stats.batches[kind].fetch_add(1u, std::memory_order_relaxed);
        stats.batchPrims[kind].fetch_add(m_pending.size(), std::memory_order_relaxed);
        stats.batchPixels[kind].fetch_add(m_pendingPixels, std::memory_order_relaxed);
    }
    GSStatTimer timer(kind == 0 ? kTimeTracked : kind == 1 ? kTimeUntracked : kTimeSerialBatch);
    if (parallel)
    {
        LaunchInFlight(m_pendingTracked, inlineBand);
    }
    else
    {
        for (size_t i = 0; i < m_pending.size(); ++i)
        {
            const int32_t clutIndex = m_pendingClutIndex[i];
            DrawPrimitive(m_pending[i], clutIndex >= 0 ? m_pendingCluts[static_cast<size_t>(clutIndex)].data() : nullptr);
        }
    }
    ClearPendingUnlocked();
}

void GSCpuBackend::LaunchInFlight(bool tracked, bool inlineBand)
{
    InFlight &f = m_inflight;
    // The page cached before the batch keeps whatever a sequential draw would leave in it: a page about to
    // be drawn over is snapshotted first, exactly as PrepareTexturePageCache does for the first writer.
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        m_pendingWritePages.test((livePage / GSMem::TexturePageCache::kPageSize) % 512u))
        m_texturePageCache.Snapshot(m_vram);
    f.cachedBefore = UINT32_MAX;
    m_texturePageCache.CachedPage(f.cachedBefore);

    if (!inlineBand && (!m_workers || m_workers->participants() != RasterParticipants()))
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t bands = inlineBand ? 1u : m_workers->participants() * kBandsPerWorker;
    BalanceRows(m_pendingRowWeights, bands, f.bands);
    OrderBands(m_pendingRowWeights, f.bands, f.order);
    f.tracked = tracked;
    f.kept = m_pendingTexturePages & m_pendingWritePages;
    // Grown only: one-band batches alternate with full ones, and each cache holds an 8 KB page.
    if (m_bandCaches.size() < bands)
        m_bandCaches.resize(bands);
    for (uint32_t i = 0; i < bands; ++i)
        m_bandCaches[i].ResetForBand(tracked);
    if (tracked)
    {
        if (m_undoLogs.size() < bands)
            m_undoLogs.resize(bands);
        for (std::vector<UndoEntry> &log : m_undoLogs)
            log.clear();
    }
    else
    {
        f.traces.assign(bands, RasterTrace{});
    }
    f.bandStats.assign(gsStatsEnabled() ? bands : 0u, RasterStats{});
    // The batch leaves the pending state, which the caller refills while the workers draw this one.
    f.prims.swap(m_pending);
    f.cluts.swap(m_pendingCluts);
    f.clutIndex.swap(m_pendingClutIndex);
    f.primRows.swap(m_pendingRows);
    f.clutReadIndex = m_pendingClutReadIndex;
    f.next.store(0u, std::memory_order_relaxed);
    f.job = [this, bands](uint32_t)
    {
        for (uint32_t i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed); i < bands;
             i = m_inflight.next.fetch_add(1u, std::memory_order_relaxed))
            RasterizeInFlightBand(m_inflight.order[i]);
    };
    f.active = true;
    f.inlineBand = inlineBand;
    if (inlineBand)
        RasterizeInFlightBand(0u);
    else
        m_workers->start(&f.job);
}

void GSCpuBackend::RasterizeInFlightBand(uint32_t index)
{
    const InFlight &f = m_inflight;
    RasterContext raster{};
    raster.rowBegin = f.bands[index].begin;
    raster.rowEnd = f.bands[index].end;
    raster.cache = &m_bandCaches[index];
    raster.batched = true;
    if (f.tracked)
    {
        raster.trackReads = true;
        raster.undo = &m_undoLogs[index];
        raster.undoPages = &f.kept;
    }
    else
    {
        raster.trace = const_cast<RasterTrace *>(&f.traces[index]);
    }
    raster.stats = f.bandStats.empty() ? nullptr : const_cast<RasterStats *>(&f.bandStats[index]);
    for (size_t i = 0; i < f.prims.size(); ++i)
    {
        // Most primitives miss a given band; skipping them here avoids each one's setup per band.
        if (f.primRows[i].end < raster.rowBegin || f.primRows[i].begin >= raster.rowEnd)
            continue;
        raster.primitive = static_cast<uint32_t>(i);
        const int32_t clutIndex = f.clutIndex[i];
        raster.clut = clutIndex >= 0 ? f.cluts[static_cast<size_t>(clutIndex)].data() : nullptr;
        DrawPrimitiveRows(f.prims[i], raster);
    }
}

void GSCpuBackend::FinishTracked()
{
    // Every primitive samples only top bytes of the pages the batch draws into with RGB24/Z24, so every
    // pixel comes out the same drawn in any order. What a serial draw also leaves behind is the texture
    // cache: it copies a drawn-over page when loading it, so the page it ends on can hold words as they
    // were mid-batch.
    const InFlight &f = m_inflight;
    const std::vector<GSMem::TexturePageCache> &caches = m_bandCaches;
    const uint32_t bands = static_cast<uint32_t>(f.bands.size());
    const std::bitset<512> &kept = f.kept;
    const uint32_t cachedBefore = f.cachedBefore;

    // The page of the last texel read in serial order is where the cache ends.
    GSMem::TexturePageCache::ReadPosition lastRead{};
    uint32_t lastPage = UINT32_MAX;
    for (uint32_t i = 0; i < bands; ++i)
    {
        if (caches[i].Track().last.after(lastRead))
        {
            lastRead = caches[i].Track().last;
            lastPage = caches[i].Track().lastPage;
        }
    }
    // A palette load from VRAM between queued primitives also read through the cache (a page the batch
    // does not write); it ran before the batch was drawn and left the cache where it ends if nothing
    // after it samples.
    GSMem::TexturePageCache::ReadPosition clutRead{};
    if (f.clutReadIndex > 0u)
        clutRead = {static_cast<uint32_t>(f.clutReadIndex), std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 0u, true};
    if (!lastRead.after(clutRead))
        return;
    if (!kept.test(lastPage / GSMem::TexturePageCache::kPageSize))
    {
        // Not drawn over: the serial cache reads it in place.
        m_texturePageCache.SetLivePage(lastPage);
        return;
    }

    // The serial cache copied lastPage when it read it right after its latest read of any other page.
    GSMem::TexturePageCache::ReadPosition switchRead{};
    bool switchInsidePixel = false;
    for (uint32_t i = 0; i < bands; ++i)
    {
        const auto &track = caches[i].Track();
        if (!track.last.valid)
            continue;
        // A band ending on another page read that page last; one ending on lastPage read others before.
        const GSMem::TexturePageCache::ReadPosition candidate = track.lastPage != lastPage ? track.last : track.other;
        if (candidate.after(switchRead))
        {
            switchRead = candidate;
            switchInsidePixel = track.lastPage == lastPage && track.switchedInsidePixel;
        }
    }
    if (clutRead.after(switchRead))
    {
        switchRead = clutRead;
        switchInsidePixel = false;
    }
    // With no switch in the batch, a cache already holding the page keeps its copy (snapshotted above if
    // it was read in place); otherwise the page was copied on the batch's first read, before any write.
    if (!switchRead.valid && cachedBefore == lastPage)
        return;

    // Take what VRAM holds now and undo, newest first, every write to the page made after the copy. Each
    // word belongs to one pixel, which one band drew in serial order.
    auto drawnBeforeCopy = [&](const UndoEntry &entry)
    {
        if (!switchRead.valid)
            return false;
        if (entry.primitive != switchRead.primitive)
            return entry.primitive < switchRead.primitive;
        if (entry.y != switchRead.y)
            return entry.y < switchRead.y;
        return switchInsidePixel ? entry.x < switchRead.x : entry.x <= switchRead.x;
    };
    m_pageRebuildScratch.resize(GSMem::TexturePageCache::kPageSize);
    std::memcpy(m_pageRebuildScratch.data(), m_vram + lastPage, GSMem::TexturePageCache::kPageSize);
    for (const std::vector<UndoEntry> &log : m_undoLogs)
        for (auto entry = log.rbegin(); entry != log.rend(); ++entry)
            if (entry->offset - lastPage < GSMem::TexturePageCache::kPageSize && !drawnBeforeCopy(*entry))
                std::memcpy(m_pageRebuildScratch.data() + (entry->offset - lastPage), &entry->old, sizeof(entry->old));
    m_texturePageCache.SetCopy(m_pageRebuildScratch.data(), lastPage);
}

void GSCpuBackend::FinishUntracked()
{
    // Sequentially, the cache would end on the page of the last texel read: the last sampled pixel in
    // primitive then raster order, which lies on exactly one band.
    const InFlight &f = m_inflight;
    const std::vector<RasterTrace> &traces = f.traces;
    int best = -1;
    for (uint32_t i = 0; i < traces.size(); ++i)
    {
        const RasterTrace &trace = traces[i];
        if (!trace.sampled)
            continue;
        if (best < 0)
        {
            best = static_cast<int>(i);
            continue;
        }
        const RasterTrace &current = traces[static_cast<size_t>(best)];
        if (trace.primitive > current.primitive ||
            (trace.primitive == current.primitive && (trace.y > current.y || (trace.y == current.y && trace.x > current.x))))
            best = static_cast<int>(i);
    }
    uint32_t lastPage = 0u;
    if (best >= 0 && traces[static_cast<size_t>(best)].primitive >= f.clutReadIndex &&
        m_bandCaches[static_cast<size_t>(best)].CachedPage(lastPage))
        m_texturePageCache.SetLivePage(lastPage);
}

// ---- GS thread -------------------------------------------------------------------------------------

namespace
{
    // Bounds the backlog: the producer waits rather than queueing several frames of geometry.
    constexpr size_t kMaxQueuedCommands = 2048u;
}

void GSCpuBackend::SetAsync(bool enabled)
{
    if (enabled == m_async)
        return;
    if (enabled)
    {
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            m_queueStop = false;
        }
        m_async = true;
        m_gsThread = std::thread([this]() { RunQueue(); });
        return;
    }
    WaitForQueue();
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queueStop = true;
    }
    m_queueReady.notify_all();
    m_gsThread.join();
    m_async = false;
}

void GSCpuBackend::SetDisplayRegisters(const GSRegisters *regs)
{
    std::lock_guard<std::mutex> lock(m_queueMutex);
    m_displayRegs = regs;
    m_lastQueuedVSync = regs ? regs->vsyncTick.load(std::memory_order_acquire) : 0u;
}

void GSCpuBackend::Enqueue(Command &&command)
{
    {
        std::unique_lock<std::mutex> lock(m_queueMutex);
        m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });
        // Nothing was queued since the vblank, so this stream position is the vblank itself.
        if (m_displayRegs)
        {
            const uint64_t tick = m_displayRegs->vsyncTick.load(std::memory_order_acquire);
            if (tick != m_lastQueuedVSync)
            {
                m_lastQueuedVSync = tick;
                Command capture{};
                capture.kind = Command::Kind::CaptureFrame;
                capture.display.pmode = m_displayRegs->pmode;
                capture.display.smode2 = m_displayRegs->smode2;
                capture.display.dispfb1 = m_displayRegs->dispfb1;
                capture.display.display1 = m_displayRegs->display1;
                capture.display.dispfb2 = m_displayRegs->dispfb2;
                capture.display.display2 = m_displayRegs->display2;
                capture.display.bgcolor = m_displayRegs->bgcolor;
                capture.display.vsyncTick = tick;
                m_queue.push_back(std::move(capture));
                ++m_queueSubmitted;
            }
        }
        m_queue.push_back(std::move(command));
        ++m_queueSubmitted;
    }
    m_queueReady.notify_one();
}

void GSCpuBackend::WaitForQueue() const
{
    if (!m_async)
        return;
    std::unique_lock<std::mutex> lock(m_queueMutex);
    const uint64_t target = m_queueSubmitted;
    m_queueProgress.wait(lock, [this, target]() { return m_queueCompleted >= target; });
}

void GSCpuBackend::RunQueue()
{
    ThreadNaming::SetCurrentThreadName("GSThread");
    for (;;)
    {
        std::deque<Command> work;
        {
            std::unique_lock<std::mutex> lock(m_queueMutex);
            GSStatTimer idleTimer(kTimeIdle);
            m_queueReady.wait(lock, [this]() { return m_queueStop || !m_queue.empty(); });
            if (m_queue.empty())
                return;
            work.swap(m_queue);
        }
        m_queueProgress.notify_all();
        for (Command &command : work)
        {
            try
            {
                Execute(command);
            }
            catch (const std::exception &error)
            {
                // Nothing on this thread may unwind past the queue, or readers would wait forever.
                std::cerr << "[GS] command " << static_cast<int>(command.kind) << " failed on the GS thread: " << error.what() << std::endl;
            }
            // Readers wait on completed commands, so batches still queued would hold them up needlessly.
            std::lock_guard<std::mutex> lock(m_queueMutex);
            ++m_queueCompleted;
        }
        bool idle = false;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            idle = m_queue.empty();
        }
        m_queueProgress.notify_all();
        // Nothing else to do: rasterize what is batched now instead of when someone next reads.
        if (idle)
            FlushNow();
        if (gsStatsEnabled())
            printGsStatsIfDue();
    }
}

void GSCpuBackend::Execute(Command &command)
{
    uint32_t category = kTimeOther;
    switch (command.kind)
    {
    case Command::Kind::Submit:
        category = kTimeSubmitOther;
        break;
    case Command::Kind::LoadClut:
        category = kTimeClut;
        break;
    case Command::Kind::BeginTransfer:
        category = kTimeTransfer;
        break;
    case Command::Kind::UploadImage:
        category = kTimeUpload;
        break;
    case Command::Kind::CaptureFrame:
        category = kTimeCapture;
        break;
    case Command::Kind::ClearFramebuffer:
        category = kTimeClear;
        break;
    default:
        break;
    }
    GSStatTimer timer(category);
    switch (command.kind)
    {
    case Command::Kind::Submit:
        SubmitNow(command.batch);
        break;
    case Command::Kind::LoadClut:
        LoadClutNow(command.tex0, command.texclut);
        break;
    case Command::Kind::BeginTransfer:
        BeginTransferNow(command.transfer);
        break;
    case Command::Kind::UploadImage:
        UploadImageNow(command.data.data(), static_cast<uint32_t>(command.data.size()));
        break;
    case Command::Kind::TextureFlush:
        TextureFlushNow();
        break;
    case Command::Kind::ClearFramebuffer:
        (void)ClearFramebufferNow(command.context, command.args[0]);
        break;
    case Command::Kind::WriteVram:
        WriteVramNow(command.args[0], command.args[1], command.args[2], command.args[3], command.args[4], command.args[5]);
        break;
    case Command::Kind::CaptureFrame:
        CaptureFrameNow(command.display);
        break;
    }
}

void GSCpuBackend::Initialize(uint8_t *vram, uint32_t vramSize)
{
    WaitForQueue();
    InitializeNow(vram, vramSize);
}

void GSCpuBackend::Reset()
{
    WaitForQueue();
    ResetNow();
}

void GSCpuBackend::Submit(const GSPrimitiveBatch &batch)
{
    if (!m_async)
    {
        SubmitNow(batch);
        return;
    }
    if (batch.vertexCount == 0u)
        return;
    Command command;
    command.kind = Command::Kind::Submit;
    command.batch = batch;
    Enqueue(std::move(command));
}

void GSCpuBackend::LoadClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    if (!m_async)
    {
        LoadClutNow(tex0, texclut);
        return;
    }
    Command command;
    command.kind = Command::Kind::LoadClut;
    command.tex0 = tex0;
    command.texclut = texclut;
    Enqueue(std::move(command));
}

void GSCpuBackend::BeginTransfer(const GSTransferCommand &transfer)
{
    if (!m_async)
    {
        BeginTransferNow(transfer);
        return;
    }
    Command command;
    command.kind = Command::Kind::BeginTransfer;
    command.transfer = transfer;
    Enqueue(std::move(command));
}

void GSCpuBackend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    if (!m_async)
    {
        UploadImageNow(data, sizeBytes);
        return;
    }
    if (!data || sizeBytes == 0u)
        return;
    Command command;
    command.kind = Command::Kind::UploadImage;
    command.data.assign(data, data + sizeBytes);
    Enqueue(std::move(command));
}

void GSCpuBackend::Flush()
{
    // Queued commands are already on their way and the GS thread rasterizes batches when it runs dry;
    // waiting is left to Sync and to the readers.
    if (!m_async)
        FlushNow();
}

void GSCpuBackend::TextureFlush()
{
    if (!m_async)
    {
        TextureFlushNow();
        return;
    }
    Command command;
    command.kind = Command::Kind::TextureFlush;
    Enqueue(std::move(command));
}

void GSCpuBackend::Sync(GSSyncReason reason)
{
    // Presentation shows whatever has been drawn; holding the host thread until the guest's backlog
    // drains would only stall the window.
    if (m_async && reason == GSSyncReason::Presentation)
        return;
    WaitForQueue();
    SyncNow(reason);
}

bool GSCpuBackend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    if (!m_async)
        return ClearFramebufferNow(context, rgba);
    // The result depends only on the target format, so the clear itself can run later.
    const uint8_t psm = context.frame.psm;
    const bool clears = m_vram && context.frame.fbw != 0u &&
                        (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 || psm == GS_PSM_CT16 || psm == GS_PSM_CT16S);
    Command command;
    command.kind = Command::Kind::ClearFramebuffer;
    command.context = context;
    command.args[0] = rgba;
    Enqueue(std::move(command));
    return clears;
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    WaitForQueue();
    return ConsumeLocalToHostBytesNow(dst, maxBytes);
}

uint32_t GSCpuBackend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    WaitForQueue();
    return ReadVramNow(psm, base, bw, x, y);
}

void GSCpuBackend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (!m_async)
    {
        WriteVramNow(psm, base, bw, x, y, value);
        return;
    }
    Command command;
    command.kind = Command::Kind::WriteVram;
    command.args[0] = psm;
    command.args[1] = base;
    command.args[2] = bw;
    command.args[3] = x;
    command.args[4] = y;
    command.args[5] = value;
    Enqueue(std::move(command));
}

void GSCpuBackend::SnapshotVram(std::vector<uint8_t> &out) const
{
    WaitForQueue();
    SnapshotVramNow(out);
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshot() const
{
    WaitForQueue();
    return GetTransferSnapshotNow();
}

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
    // round3 C2：CPUID 探测 AVX2（PS2X_CPU_AVX2=0 强制关；不使用 -march=native）。
    const bool reqAvx2 = ps2x::gs::cpu::ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", true);
    m_cpuAvx2 = reqAvx2 && ps2x::gs::cpu::ProbeCpuAvx2Support();
    ResetUnlocked();
}

void GSCpuBackend::ResetNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    ResetUnlocked();
}

void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;
    // round3 C1：重置脏行簿记（行级复用解码路径尚未切换，先保持旧整帧行为）。
    if (!m_dirtyPresent)
        m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
    m_dirtyPresent->ConfigureFromEnv();
    m_dirtyPresent->InvalidateAll();
}

void GSCpuBackend::SubmitNow(const GSPrimitiveBatch &batch)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    if (!m_vram || batch.vertexCount == 0u)
        return;
    if (gsStatsEnabled())
    {
        gsStats().prims[batch.state.prim.type & 7u].fetch_add(1u, std::memory_order_relaxed);
        if (batch.state.prim.tme)
            gsStats().texturedPrims.fetch_add(1u, std::memory_order_relaxed);
    }
    // round3 C1：记录本图元触及的行（脏行缓存；行级复用解码路径尚未切换）。
    // round6 R6-6：扣减 xyoffset（12.4 定点，与 glhw 同口径 float*(1/16)），floor/ceil 取整，
    // 并按 scissor.y0..y1 裁剪；不相交则跳过。base 按块单位（fbp<<5）传入，与 estimate/WriteVram 口径一致。
    if (m_dirtyPresent)
    {
        const float ofyPx = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f);
        float rawMin = std::numeric_limits<float>::max();
        float rawMax = std::numeric_limits<float>::lowest();
        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
        {
            const float screenY = static_cast<float>(batch.vertices[vi].y) - ofyPx;
            rawMin = std::min(rawMin, screenY);
            rawMax = std::max(rawMax, screenY);
        }
        const int32_t scY0 = static_cast<int32_t>(batch.state.context.scissor.y0);
        const int32_t scY1 = static_cast<int32_t>(batch.state.context.scissor.y1);
        int32_t yMin = static_cast<int32_t>(std::floor(rawMin));
        int32_t yMax = static_cast<int32_t>(std::ceil(rawMax));
        if (yMax >= scY0 && yMin <= scY1)
        {
            yMin = std::max(yMin, scY0);
            yMax = std::min(yMax, scY1);
            if (yMin >= 0 && yMin <= yMax)
            {
                const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
                m_dirtyPresent->MarkFrameRowsDirty(fbpBlocks,
                                                   batch.state.context.frame.fbw,
                                                   batch.state.context.frame.psm,
                                                   static_cast<uint32_t>(yMin),
                                                   static_cast<uint32_t>(yMax));
            }
        }
    }
    if (RasterParticipants() > 1u)
        QueuePrimitive(batch);
    else
        DrawPrimitive(batch);
}

void GSCpuBackend::LoadClutNow(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    // The load reads VRAM through the texture cache, which a batch in flight still draws and settles.
    WaitInFlightUnlocked();
    if (!m_pending.empty())
    {
        // Queued primitives captured their palettes, so the load can run now unless it reads memory they
        // will draw, or a stale cached page would make it read differently than after drawing them.
        const uint32_t sourceWidth = tex0.csm == 0u ? 1u : std::max<uint32_t>(texclut.cbw, 1u);
        const uint32_t maxX = tex0.csm == 0u ? 15u : (static_cast<uint32_t>(texclut.cou) << 4u) + 255u;
        const uint32_t maxY = tex0.csm == 0u ? 15u : texclut.cov;
        if (anyPage(m_pendingWritePages, pageSpan(tex0.cbp, sourceWidth, tex0.cpsm, 0u, 0u, maxX, maxY)) ||
            !m_texturePageCache.MatchesVram(m_vram))
            FlushPendingUnlocked(FlushReason::Clut);
    }
    if (!m_vram || (!isFourBitIndexedPsm(tex0.psm) && !isEightBitIndexedPsm(tex0.psm)))
        return;

    switch (tex0.cld)
    {
    case 0u:
    case 6u:
    case 7u:
        return;
    case 1u:
        break;
    case 2u:
        m_clutCbp[0] = tex0.cbp;
        break;
    case 3u:
        m_clutCbp[1] = tex0.cbp;
        break;
    case 4u:
        if (m_clutCbp[0] == tex0.cbp)
            return;
        m_clutCbp[0] = tex0.cbp;
        break;
    case 5u:
        if (m_clutCbp[1] == tex0.cbp)
            return;
        m_clutCbp[1] = tex0.cbp;
        break;
    default:
        return;
    }

    // LoadClutUnlocked reads VRAM (moving the texture page cache) only for 16- and 32-bit palettes. A tracked
    // batch accounts for that read when it is drawn by bands (in parallel, or as one band on this thread when
    // small), which it will be while the cache stays a faithful copy; otherwise it is drawn before the load.
    // Drawing small tracked batches before every load ended them after about 4 primitives in 3D scenes.
    const bool readsVram = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S || tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (readsVram && m_pendingTracked && !m_texturePageCache.MatchesVram(m_vram))
        FlushPendingUnlocked(FlushReason::Clut);
    LoadClutUnlocked(tex0, texclut);
    if (readsVram)
        m_pendingClutReadIndex = m_pending.size();
}

void GSCpuBackend::LoadClutUnlocked(const GSTex0Reg &tex0, const GSTexClutReg &texclut)
{
    const bool fourBit = isFourBitIndexedPsm(tex0.psm);
    const bool sixteenBit = tex0.cpsm == GS_PSM_CT16 || tex0.cpsm == GS_PSM_CT16S;
    const bool thirtyTwoBit = tex0.cpsm == GS_PSM_CT32 || tex0.cpsm == GS_PSM_CT24;
    if (!sixteenBit && !thirtyTwoBit)
        return;

    m_clutGeneration = nextClutGeneration();
    const uint32_t entryCount = fourBit ? 16u : 256u;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t destinationBase = (static_cast<uint32_t>(tex0.csa) & csaMask) << 4u;

    const bool loadCsm1Suffix = tex0.csm == 0u && thirtyTwoBit && !fourBit;
    const uint32_t firstEntry = loadCsm1Suffix ? destinationBase : 0u;

    for (uint32_t entry = firstEntry; entry < entryCount; ++entry)
    {
        uint32_t sourceX = 0u;
        uint32_t sourceY = 0u;
        uint32_t sourceWidth = 1u;

        if (tex0.csm == 0u)
        {
            const uint32_t sourceIndex = swizzleClutIndexCSM1(entry);
            sourceX = sourceIndex & 0x0Fu;
            sourceY = sourceIndex >> 4u;
        }
        else
        {
            sourceWidth = texclut.cbw != 0u ? static_cast<uint32_t>(texclut.cbw) : 1u;
            sourceX = (static_cast<uint32_t>(texclut.cou) << 4u) + entry;
            sourceY = static_cast<uint32_t>(texclut.cov);
        }

        const uint32_t raw = ReadTextureVramUnlocked(tex0.cpsm, tex0.cbp, sourceWidth, sourceX, sourceY); 
        const uint32_t destination = (loadCsm1Suffix ? entry : destinationBase + entry) & (sixteenBit ? 0x1FFu : 0x0FFu);
        if (sixteenBit)
        {
            m_clut[destination] = static_cast<uint16_t>(raw);
        }
        else
        {
            m_clut[destination] = static_cast<uint16_t>(raw & 0xFFFFu);
            m_clut[destination + 256u] = static_cast<uint16_t>(raw >> 16u);
        }
    }
}

void GSCpuBackend::FlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Idle);
}

void GSCpuBackend::TextureFlushNow()
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::TextureFlush);
    m_texturePageCache.Invalidate();
}

void GSCpuBackend::SyncNow(GSSyncReason)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    FlushPendingUnlocked(FlushReason::Readback);
}

uint32_t GSCpuBackend::ReadVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    return ReadVramUnlocked(psm, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    if (!m_vram)
        return 0u;
    return m_readVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y);
}

uint32_t GSCpuBackend::ReadTextureVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y)
{
    if (!m_vram)
        return 0u;

    return GSMem::ReadTexture(m_texturePageCache, m_vram, psm, base, bw, x, y);
}

void GSCpuBackend::WriteVramNow(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    WriteVramUnlocked(psm, base, bw, x, y, value);
}

void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    if (!m_vram)
        return;
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
        m_texturePageCache.Snapshot(m_vram);
    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
    if (m_dirtyPresent)
        m_dirtyPresent->MarkSinglePixelDirty(psm, base, bw, x, y);
}

void GSCpuBackend::SnapshotVramNow(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
}

void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
}

GSTransferSnapshot GSCpuBackend::GetTransferSnapshotNow() const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    GSTransferSnapshot result = m_transferState;
    result.localToHostPendingBytes = m_localToHostReadPos < m_localToHostBuffer.size()
                                         ? m_localToHostBuffer.size() - m_localToHostReadPos
                                         : 0u;
    return result;
}

void GSCpuBackend::PrepareTexturePageCache(const GSDrawState &state)
{
    const auto &ctx = state.context;
    const uint32_t maxX = ctx.scissor.x1;
    const uint32_t maxY = ctx.scissor.y1;
    const uint32_t fbw = std::max<u32>(ctx.frame.fbw, 1u);
    const PageSpan frame = pageSpan(GSInternal::framePageBaseToBlock(ctx.frame.fbp), fbw, ctx.frame.psm, 0u, 0u, maxX, maxY);
    const PageSpan depth = pageSpan(GSInternal::framePageBaseToBlock(ctx.zbuf.zbp), fbw, ctx.zbuf.psm, 0u, 0u, maxX, maxY);

    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage))
    {
        const uint32_t page = livePage / GSMem::TexturePageCache::kPageSize;
        if (spanHasPage(frame, page) || spanHasPage(depth, page))
            m_texturePageCache.Snapshot(m_vram);
    }

    // A primitive sampling pages it also writes must see each page as of its load, so copy on miss.
    bool copyOnMiss = false;
    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const uint32_t extentU = (ctx.clamp & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureWidth, 1u);
        const uint32_t extentV = ((ctx.clamp >> 2) & 0x2u) != 0u ? 1024u : std::max<uint32_t>(state.textureHeight, 1u);
        const PageSpan texture = pageSpan(tex.tbp0, tex.tbw, tex.psm, 0u, 0u, extentU - 1u, extentV - 1u);
        copyOnMiss = spansOverlap(texture, frame) || spansOverlap(texture, depth);
    }
    m_texturePageCache.SetCopyOnMiss(copyOnMiss, frame.first, frame.count, depth.first, depth.count);
}

void GSCpuBackend::DrawPrimitive(const GSPrimitiveBatch &batch, const uint32_t *clut)
{
    const GSDrawState &state = batch.state;
    const auto &ctx = state.context;
    PS2_IF_AGRESSIVE_LOGS({
        const uint32_t primitiveIndex = s_debugPrimitiveCount.fetch_add(1u, std::memory_order_relaxed);
        if (primitiveIndex < 64u)
        {
            std::cout << "[gs:prim] idx=" << primitiveIndex
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tw=" << static_cast<uint32_t>(ctx.tex0.tw)
                      << " th=" << static_cast<uint32_t>(ctx.tex0.th)
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec
                      << " v0=(" << batch.vertices[0].x << "," << batch.vertices[0].y << ")"
                      << " uv0=(" << (batch.vertices[0].u >> 4) << "," << (batch.vertices[0].v >> 4) << ")"
                      << " stq0=(" << batch.vertices[0].s << "," << batch.vertices[0].t << "," << batch.vertices[0].q << ")"
                      << " v1=(" << batch.vertices[1].x << "," << batch.vertices[1].y << ")"
                      << " uv1=(" << (batch.vertices[1].u >> 4) << "," << (batch.vertices[1].v >> 4) << ")"
                      << " stq1=(" << batch.vertices[1].s << "," << batch.vertices[1].t << "," << batch.vertices[1].q << ")"
                      << " v2=(" << batch.vertices[2].x << "," << batch.vertices[2].y << ")"
                      << " uv2=(" << (batch.vertices[2].u >> 4) << "," << (batch.vertices[2].v >> 4) << ")"
                      << " stq2=(" << batch.vertices[2].s << "," << batch.vertices[2].t << "," << batch.vertices[2].q << ")"
                      << " rgba0=(" << static_cast<uint32_t>(batch.vertices[0].r) << ","
                      << static_cast<uint32_t>(batch.vertices[0].g) << ","
                      << static_cast<uint32_t>(batch.vertices[0].b) << ","
                      << static_cast<uint32_t>(batch.vertices[0].a) << ")"
                      << " rgba1=(" << static_cast<uint32_t>(batch.vertices[1].r) << ","
                      << static_cast<uint32_t>(batch.vertices[1].g) << ","
                      << static_cast<uint32_t>(batch.vertices[1].b) << ","
                      << static_cast<uint32_t>(batch.vertices[1].a) << ")"
                      << " rgba2=(" << static_cast<uint32_t>(batch.vertices[2].r) << ","
                      << static_cast<uint32_t>(batch.vertices[2].g) << ","
                      << static_cast<uint32_t>(batch.vertices[2].b) << ","
                      << static_cast<uint32_t>(batch.vertices[2].a) << ")"
                      << std::endl;
        }
    });

    PS2_IF_AGRESSIVE_LOGS({
        if ((state.prim.ctxt != 0u || ctx.frame.fbp == 150u) &&
            s_debugContext1PrimitiveCount.fetch_add(1u, std::memory_order_relaxed) < 32u)
        {
            std::cout << "[gs:copy-prim]"
                      << " type=" << static_cast<uint32_t>(state.prim.type)
                      << " tme=" << static_cast<uint32_t>(state.prim.tme)
                      << " abe=" << static_cast<uint32_t>(state.prim.abe)
                      << " fst=" << static_cast<uint32_t>(state.prim.fst)
                      << " ctxt=" << static_cast<uint32_t>(state.prim.ctxt)
                      << " fbp=" << ctx.frame.fbp
                      << " fbw=" << ctx.frame.fbw
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.frame.psm) << std::dec
                      << " tex0=("
                      << "tbp0=" << ctx.tex0.tbp0
                      << " tbw=" << static_cast<uint32_t>(ctx.tex0.tbw)
                      << " psm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.psm) << std::dec
                      << " tcc=" << static_cast<uint32_t>(ctx.tex0.tcc)
                      << " tfx=" << static_cast<uint32_t>(ctx.tex0.tfx)
                      << " cbp=" << ctx.tex0.cbp
                      << " cpsm=0x" << std::hex << static_cast<uint32_t>(ctx.tex0.cpsm) << std::dec
                      << " csm=" << static_cast<uint32_t>(ctx.tex0.csm)
                      << " csa=" << static_cast<uint32_t>(ctx.tex0.csa)
                      << ")"
                      << " texclut=("
                      << "cbw=" << static_cast<uint32_t>(state.texclut.cbw)
                      << " cou=" << static_cast<uint32_t>(state.texclut.cou)
                      << " cov=" << state.texclut.cov
                      << ")"
                      << " ofx=" << (ctx.xyoffset.ofx >> 4)
                      << " ofy=" << (ctx.xyoffset.ofy >> 4)
                      << " scissor=(" << ctx.scissor.x0
                      << "," << ctx.scissor.y0
                      << ")-(" << ctx.scissor.x1
                      << "," << ctx.scissor.y1 << ")"
                      << " test=0x" << std::hex << ctx.test
                      << " alpha=0x" << ctx.alpha
                      << std::dec << std::endl;
        }
    });

    PrepareTexturePageCache(state);
    struct CopyOnMissReset
    {
        GSMem::TexturePageCache &cache;
        ~CopyOnMissReset() { cache.SetCopyOnMiss(false); }
    } copyOnMissReset{m_texturePageCache};

    RasterContext raster{};
    raster.cache = &m_texturePageCache;
    raster.clut = clut;
    RasterStats stats;
    if (gsStatsEnabled())
        raster.stats = &stats;
    DrawPrimitiveRows(batch, raster);
    if (raster.stats)
        AddRasterStats(stats);
}

void GSCpuBackend::DrawPrimitiveRows(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    switch (state.prim.type)
    {
    case GS_PRIM_SPRITE:
        DrawSprite(batch, raster);
        break;
    case GS_PRIM_TRIANGLE:
    case GS_PRIM_TRISTRIP:
    case GS_PRIM_TRIFAN:
        DrawTriangle(batch, raster);
        break;
    case GS_PRIM_LINE:
    case GS_PRIM_LINESTRIP:
        DrawLine(batch, raster);
        break;
    case GS_PRIM_POINT:
    {
        const GSVertex &v = batch.vertices[0];
        const auto &ctx = state.context;
        int px = static_cast<int>(v.x) - (ctx.xyoffset.ofx >> 4);
        int py = static_cast<int>(v.y) - (ctx.xyoffset.ofy >> 4);
        if (raster.ownsRow(py))
            WritePixel(state, px, py, static_cast<u32>(v.z), v.r, v.g, v.b, v.a, v.fog);
        break;
    }
    default:
        break;
    }
}

namespace
{
    template <uint32_t Value>
    using FormatTag = std::integral_constant<uint32_t, Value>;

    // Calls write(frameTag, depthTag) with the target formats as compile-time constants for the
    // combinations 3D scenes draw with, and as GSCpuBackend::kAnyTarget otherwise.
    template <typename Write>
    PS2_FORCE_INLINE void dispatchTargetFormats(uint32_t fpsm, uint32_t zpsm, Write &&write)
    {
        constexpr uint32_t kAny = 0xFFu;
        auto withDepth = [&](auto frameTag)
        {
            switch (zpsm)
            {
            case GS_PSM_Z32:
                write(frameTag, FormatTag<GS_PSM_Z32>{});
                return;
            case GS_PSM_Z24:
                write(frameTag, FormatTag<GS_PSM_Z24>{});
                return;
            case GS_PSM_Z16S:
                write(frameTag, FormatTag<GS_PSM_Z16S>{});
                return;
            default:
                write(FormatTag<kAny>{}, FormatTag<kAny>{});
                return;
            }
        };
        switch (fpsm)
        {
        case GS_PSM_CT32:
            withDepth(FormatTag<GS_PSM_CT32>{});
            return;
        case GS_PSM_CT24:
            withDepth(FormatTag<GS_PSM_CT24>{});
            return;
        default:
            write(FormatTag<kAny>{}, FormatTag<kAny>{});
            return;
        }
    }
}

struct GSCpuBackend::PixelPipeline
{
    const GSDrawState *state = nullptr;
    bool fge = false;
    u32 fbp = 0;
    u32 fbw = 1;
    u32 fpsm = 0;
    u32 zbp = 0;
    u32 zpsm = 0;
    uint32_t ztestMethod = 0;
    bool destinationAlphaTestNeedsRead = false;
    bool framebuffer16 = false;
    bool fbaSetsAlpha = false;
    uint8_t asel = 0;
    uint8_t bsel = 0;
    uint8_t csel = 0;
    uint8_t dsel = 0;
    uint8_t fix = 0;
    // Direct addressing for colour and depth; null falls back to the generic VRAM accessors.
    GSMem::PixelOffsetFn frameOffset = nullptr;
    GSMem::PixelOffsetFn depthOffset = nullptr;
    // Set in tracked batches: words overwritten in undoPages are logged for the pixel being drawn.
    std::vector<UndoEntry> *undo = nullptr;
    const std::bitset<512> *undoPages = nullptr;
    uint32_t primitive = 0;
};

void GSCpuBackend::WritePixel(const GSDrawState &state, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    WritePixel(MakePixelPipeline(state), x, y, z, r, g, b, a, fog);
}

namespace
{
    inline uint32_t readTarget(uint32_t psm, const uint8_t *pixel)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value & 0x00FFFFFFu;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            uint16_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        default:
        {
            uint32_t value;
            std::memcpy(&value, pixel, sizeof(value));
            return value;
        }
        }
    }

    inline void writeTarget(uint32_t psm, uint8_t *pixel, uint32_t value)
    {
        switch (psm)
        {
        case GS_PSM_CT24:
        case GS_PSM_Z24:
        {
            uint32_t old;
            std::memcpy(&old, pixel, sizeof(old));
            value = (old & 0xFF000000u) | (value & 0x00FFFFFFu);
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
        {
            const uint16_t half = static_cast<uint16_t>(value);
            std::memcpy(pixel, &half, sizeof(half));
            break;
        }
        default:
            std::memcpy(pixel, &value, sizeof(value));
            break;
        }
    }
}

// Runs for most pixels of a tracked batch; as a call it cost about 5% of their raster time.
PS2_FORCE_INLINE void GSCpuBackend::RecordUndo(const PixelPipeline &pipe, const uint8_t *pixel, int x, int y)
{
    // Only RGB24/Z24 targets write tracked pages, so the whole word is the pixel's.
    const uint32_t offset = static_cast<uint32_t>(pixel - m_vram);
    if (!pipe.undoPages->test(offset / GSMem::TexturePageCache::kPageSize))
        return;
    UndoEntry entry;
    entry.primitive = pipe.primitive;
    entry.y = y;
    entry.x = x;
    entry.offset = offset;
    std::memcpy(&entry.old, pixel, sizeof(entry.old));
    pipe.undo->push_back(entry);
}

PS2_FORCE_INLINE bool GSCpuBackend::WritePixel(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    return WritePixelFor<kAnyTarget, kAnyTarget>(pipe, x, y, z, r, g, b, a, fog);
}

template <uint32_t FramePsm, uint32_t DepthPsm>
PS2_FORCE_INLINE bool GSCpuBackend::WritePixelFor(const PixelPipeline &pipe, int x, int y, int z, uint8_t r, uint8_t g, uint8_t b, uint8_t a, uint8_t fog)
{
    // With the formats fixed, the format switches below fold away and addressing inlines.
    constexpr bool knownFrame = FramePsm != kAnyTarget;
    constexpr bool knownDepth = DepthPsm != kAnyTarget;
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    if (x < ctx.scissor.x0 || x > ctx.scissor.x1 || y < ctx.scissor.y0 || y > ctx.scissor.y1)
        return false;

    if (pipe.fge)
    {
        const uint32_t inverseFog = 255u - fog;
        auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
        {
            return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
        };

        r = applyFog(r, state.fogR);
        g = applyFog(g, state.fogG);
        b = applyFog(b, state.fogB);
    }

    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 fpsm = knownFrame ? FramePsm : pipe.fpsm;
    const u32 zbp = pipe.zbp;
    const u32 zpsm = knownDepth ? DepthPsm : pipe.zpsm;
    auto frameOffset = [&]() -> u32
    {
        if constexpr (knownFrame)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.frameOffset(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    auto depthOffset = [&]() -> u32
    {
        if constexpr (knownDepth)
            return GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        else
            return pipe.depthOffset(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    };
    const bool hasFrameOffset = knownFrame || pipe.frameOffset != nullptr;
    const bool hasDepthOffset = knownDepth || pipe.depthOffset != nullptr;
    const bool framebuffer16 = knownFrame ? bitsPerPixel(FramePsm) == 16 : pipe.framebuffer16;

    const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, a, static_cast<uint8_t>(fpsm));
    if (!writeMask.writesAnything())
    {
        return false;
    }

    const uint32_t ztestMethod = pipe.ztestMethod;
    const bool alphaBlendEnabled = state.prim.abe;
    const bool preserveDestinationAlpha = writeMask.writeRgb && !writeMask.writeAlpha && fpsm == GS_PSM_CT32;
    const bool destinationAlphaTestNeedsRead = pipe.destinationAlphaTestNeedsRead;

    // small optimization, avoid reading the framebuffer for simple draws
    // TODO: only one address lookup for rmw
    const bool frmw = destinationAlphaTestNeedsRead || (writeMask.writesFramebuffer() && ((ctx.frame.fbmsk != 0) || alphaBlendEnabled || preserveDestinationAlpha));

    u32 rawFramebufferPixel = 0;
    u32 fbrgba = 0;
    uint8_t *framePixel = nullptr;
    if (frmw)
    {
        if (hasFrameOffset)
        {
            framePixel = m_vram + frameOffset();
            rawFramebufferPixel = readTarget(fpsm, framePixel);
        }
        else
        {
            rawFramebufferPixel = ReadVramUnlocked(fpsm, fbp, fbw, x, y);
        }
        fbrgba = rawFramebufferPixel;

        if (framebuffer16)
        {
            fbrgba = Rgba5551ToRgba8888(fbrgba);
        }
        else if (fpsm == GS_PSM_CT24)
        {
            // The GS supplies 0x80 as destination alpha for RGB24 blending.
            fbrgba |= 0x80000000u;
        }
    }

    if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
    {
        return false;
    }

    bool zpass = false;
    uint32_t storedZ = 0u;
    uint8_t *depthPixel = nullptr;
    auto readDepth = [&]() -> uint32_t
    {
        if (!hasDepthOffset)
            return ReadVramUnlocked(zpsm, zbp, fbw, x, y);
        depthPixel = m_vram + depthOffset();
        return readTarget(zpsm, depthPixel);
    };
    switch (ztestMethod)
    {
    case 0:
        zpass = false;
        break;
    case 1:
        zpass = true;
        break;
    case 2:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) >= storedZ;
        break;
    case 3:
        storedZ = readDepth();
        zpass = static_cast<uint32_t>(z) > storedZ;
        break;
    }

    if (!zpass)
    {
        return false;
    }

    if (writeMask.writesFramebuffer())
    {
        const u8 srcR = r;
        const u8 srcG = g;
        const u8 srcB = b;

        if (state.prim.abe)
        {
            uint8_t dr = fbrgba & 0xFF;
            uint8_t dg = (fbrgba >> 8) & 0xFF;
            uint8_t db = (fbrgba >> 16) & 0xFF;
            uint8_t da = (fbrgba >> 24) & 0xFF;

            // PABE disables alpha blending when the source alpha MSB is clear.
            if (!(state.pabe && (a & 0x80u) == 0u))
            {
                const uint8_t asel = pipe.asel;
                const uint8_t bsel = pipe.bsel;
                const uint8_t csel = pipe.csel;
                const uint8_t dsel = pipe.dsel;
                const uint8_t fix = pipe.fix;

                auto pickRGB = [&](uint8_t sel, int cs, int cd) -> int
                {
                    if (sel == 0)
                        return cs;
                    if (sel == 1)
                        return cd;
                    return 0;
                };
                int cAlpha = (csel == 0) ? a : (csel == 1) ? da
                                                           : fix;

                r = clampU8(((pickRGB(asel, r, dr) - pickRGB(bsel, r, dr)) * cAlpha >> 7) + pickRGB(dsel, r, dr));
                g = clampU8(((pickRGB(asel, g, dg) - pickRGB(bsel, g, dg)) * cAlpha >> 7) + pickRGB(dsel, g, dg));
                b = clampU8(((pickRGB(asel, b, db) - pickRGB(bsel, b, db)) * cAlpha >> 7) + pickRGB(dsel, b, db));
            }
            else
            {
                r = srcR;
                g = srcG;
                b = srcB;
            }
        }

        if (writeMask.writeAlpha && pipe.fbaSetsAlpha)
        {
            a = static_cast<uint8_t>(a | 0x80u);
        }

        u32 pixel = pack32(r, g, b, a);

        if (ctx.frame.fbmsk != 0)
        {
            pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
        }

        if (preserveDestinationAlpha)
        {
            pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
        }

        // format conversion
        if (framebuffer16)
        {
            pixel = Rgba8888ToRgba5551(pixel);
        }

        // PrepareTexturePageCache already made the texture page cache safe for this primitive's writes.
        if (hasFrameOffset)
        {
            if (!framePixel)
                framePixel = m_vram + frameOffset();
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        else
        {
            m_writeVramFuncs[fpsm & 0x3Fu](m_vram, fbp, fbw, x, y, pixel);
        }
    }

    if (writeMask.writeDepth && !ctx.zbuf.zmask)
    {
        if (hasDepthOffset)
        {
            if (!depthPixel)
                depthPixel = m_vram + depthOffset();
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        else
        {
            m_writeVramFuncs[zpsm & 0x3Fu](m_vram, zbp, fbw, x, y, z);
        }
    }
    return true;
}

template <uint32_t FramePsm, uint32_t DepthPsm>
uint32_t GSCpuBackend::WriteSpanFor(const PixelPipeline &pipe, int y, SpanPixels &span)
{
    // WritePixelFor pixel by pixel waits on each pixel's address lookups and loads before the next pixel
    // starts. A batched primitive's pixels in one row are distinct colour and depth words that nothing else
    // in the chunk touches (colour and depth never share pages in a batch), so the addresses and loads of
    // the whole span go first and only the stores keep their order.
    const GSDrawState &state = *pipe.state;
    const auto &ctx = state.context;
    const int n = span.count;
    constexpr uint32_t fpsm = FramePsm;
    constexpr uint32_t zpsm = DepthPsm;
    const u32 fbp = pipe.fbp;
    const u32 fbw = pipe.fbw;
    const u32 zbp = pipe.zbp;
    const bool rowInScissor = y >= ctx.scissor.y0 && y <= ctx.scissor.y1;

    uint32_t frameOff[SpanPixels::kMax];
    uint32_t depthOff[SpanPixels::kMax];
    uint32_t frameRaw[SpanPixels::kMax];
    uint32_t depthRaw[SpanPixels::kMax];
    uint8_t mask[SpanPixels::kMax]; // bit0 rgb, bit1 alpha, bit2 depth; 0 skips the pixel
    for (int i = 0; i < n; ++i)
    {
        const int x = span.x[i];
        if (pipe.fge)
        {
            const uint8_t fog = span.fog[i];
            const uint32_t inverseFog = 255u - fog;
            auto applyFog = [&](uint8_t input, uint8_t fogColor) -> uint8_t
            {
                return static_cast<uint8_t>(((static_cast<uint32_t>(fog) * input) >> 8) + ((inverseFog * fogColor) >> 8));
            };
            span.r[i] = applyFog(span.r[i], state.fogR);
            span.g[i] = applyFog(span.g[i], state.fogG);
            span.b[i] = applyFog(span.b[i], state.fogB);
        }
        const PixelWriteMask writeMask = classifyAlphaTest(ctx.test, span.a[i], static_cast<uint8_t>(fpsm));
        const bool inside = rowInScissor && x >= ctx.scissor.x0 && x <= ctx.scissor.x1;
        mask[i] = inside ? static_cast<uint8_t>((writeMask.writeRgb ? 1u : 0u) | (writeMask.writeAlpha ? 2u : 0u) | (writeMask.writeDepth ? 4u : 0u)) : 0u;
        frameOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(FramePsm)>(fbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
        depthOff[i] = GSMem::TargetOffset<static_cast<GSMem::PixelStorageMode>(DepthPsm)>(zbp, fbw, static_cast<u32>(x), static_cast<u32>(y));
    }
    for (int i = 0; i < n; ++i)
    {
        frameRaw[i] = readTarget(fpsm, m_vram + frameOff[i]);
        depthRaw[i] = readTarget(zpsm, m_vram + depthOff[i]);
    }

    // Blended colour for every pixel, as if it passes and blends; the ordered loop below decides which
    // pixels use it. Integer arithmetic only, so lanes compute exactly what the scalar formula does.
    uint8_t blendR[SpanPixels::kMax];
    uint8_t blendG[SpanPixels::kMax];
    uint8_t blendB[SpanPixels::kMax];
    const bool blends = state.prim.abe;
    if (blends)
    {
        int i = 0;
#if defined(__ARM_NEON)
        auto selectMasks = [](uint8_t sel, int32x4_t &source, int32x4_t &dest)
        {
            source = vdupq_n_s32(sel == 0 ? -1 : 0);
            dest = vdupq_n_s32(sel == 1 ? -1 : 0);
        };
        int32x4_t aS, aD, bS, bD, dS, dD;
        selectMasks(pipe.asel, aS, aD);
        selectMasks(pipe.bsel, bS, bD);
        selectMasks(pipe.dsel, dS, dD);
        const int32x4_t zero = vdupq_n_s32(0);
        const int32x4_t max = vdupq_n_s32(255);
        auto pick = [](int32x4_t s, int32x4_t d, int32x4_t cs, int32x4_t cd)
        {
            return vorrq_s32(vandq_s32(s, cs), vandq_s32(d, cd));
        };
        auto widen = [](const uint8_t *p)
        {
            const uint32_t word = static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
                                  (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
            return vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vdup_n_u32(word))))));
        };
        for (; i + 4 <= n; i += 4)
        {
            const uint32x4_t fb = vld1q_u32(frameRaw + i);
            // Destination channels as WritePixelFor sees them (RGB24 reads alpha as 0x80).
            const int32x4_t dr = vreinterpretq_s32_u32(vandq_u32(fb, vdupq_n_u32(0xFFu)));
            const int32x4_t dg = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 8), vdupq_n_u32(0xFFu)));
            const int32x4_t db = vreinterpretq_s32_u32(vandq_u32(vshrq_n_u32(fb, 16), vdupq_n_u32(0xFFu)));
            const int32x4_t da = fpsm == GS_PSM_CT24 ? vdupq_n_s32(0x80) : vreinterpretq_s32_u32(vshrq_n_u32(fb, 24));
            const int32x4_t sr = widen(span.r + i);
            const int32x4_t sg = widen(span.g + i);
            const int32x4_t sb = widen(span.b + i);
            const int32x4_t sa = widen(span.a + i);
            const int32x4_t cAlpha = pipe.csel == 0 ? sa : pipe.csel == 1 ? da : vdupq_n_s32(pipe.fix);
            auto channel = [&](int32x4_t cs, int32x4_t cd)
            {
                const int32x4_t a = pick(aS, aD, cs, cd);
                const int32x4_t b = pick(bS, bD, cs, cd);
                const int32x4_t d = pick(dS, dD, cs, cd);
                const int32x4_t v = vaddq_s32(vshrq_n_s32(vmulq_s32(vsubq_s32(a, b), cAlpha), 7), d);
                return vminq_s32(vmaxq_s32(v, zero), max);
            };
            const int32x4_t br = channel(sr, dr);
            const int32x4_t bg = channel(sg, dg);
            const int32x4_t bb = channel(sb, db);
            const uint16x4_t r16 = vmovn_u32(vreinterpretq_u32_s32(br));
            const uint16x4_t g16 = vmovn_u32(vreinterpretq_u32_s32(bg));
            const uint16x4_t b16 = vmovn_u32(vreinterpretq_u32_s32(bb));
            uint16_t rr[4], gg[4], bbv[4];
            vst1_u16(rr, r16);
            vst1_u16(gg, g16);
            vst1_u16(bbv, b16);
            for (int k = 0; k < 4; ++k)
            {
                blendR[i + k] = static_cast<uint8_t>(rr[k]);
                blendG[i + k] = static_cast<uint8_t>(gg[k]);
                blendB[i + k] = static_cast<uint8_t>(bbv[k]);
            }
        }
#endif
        for (; i < n; ++i)
        {
            const u32 fbrgba = fpsm == GS_PSM_CT24 ? (frameRaw[i] | 0x80000000u) : frameRaw[i];
            const int dr = static_cast<int>(fbrgba & 0xFF);
            const int dg = static_cast<int>((fbrgba >> 8) & 0xFF);
            const int db = static_cast<int>((fbrgba >> 16) & 0xFF);
            const int da = static_cast<int>((fbrgba >> 24) & 0xFF);
            auto pickRGB = [](uint8_t sel, int cs, int cd) -> int
            {
                if (sel == 0)
                    return cs;
                if (sel == 1)
                    return cd;
                return 0;
            };
            const int a = span.a[i];
            const int cAlpha = (pipe.csel == 0) ? a : (pipe.csel == 1) ? da : pipe.fix;
            blendR[i] = clampU8(((pickRGB(pipe.asel, span.r[i], dr) - pickRGB(pipe.bsel, span.r[i], dr)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.r[i], dr));
            blendG[i] = clampU8(((pickRGB(pipe.asel, span.g[i], dg) - pickRGB(pipe.bsel, span.g[i], dg)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.g[i], dg));
            blendB[i] = clampU8(((pickRGB(pipe.asel, span.b[i], db) - pickRGB(pipe.bsel, span.b[i], db)) * cAlpha >> 7) + pickRGB(pipe.dsel, span.b[i], db));
        }
    }

    uint32_t written = 0u;
    const uint32_t ztestMethod = pipe.ztestMethod;
    for (int i = 0; i < n; ++i)
    {
        if (mask[i] == 0u)
            continue;
        const bool writeRgb = (mask[i] & 1u) != 0u;
        const bool writeAlpha = (mask[i] & 2u) != 0u;
        const bool writeDepth = (mask[i] & 4u) != 0u;
        const bool writesFramebuffer = writeRgb || writeAlpha;
        const int x = span.x[i];
        const int z = span.z[i];
        uint8_t r = span.r[i], g = span.g[i], b = span.b[i], a = span.a[i];
        const bool preserveDestinationAlpha = writeRgb && !writeAlpha && fpsm == GS_PSM_CT32;
        const bool frmw = pipe.destinationAlphaTestNeedsRead ||
                          (writesFramebuffer && ((ctx.frame.fbmsk != 0) || state.prim.abe || preserveDestinationAlpha));
        u32 rawFramebufferPixel = 0;
        u32 fbrgba = 0;
        if (frmw)
        {
            rawFramebufferPixel = frameRaw[i];
            fbrgba = rawFramebufferPixel;
            if (fpsm == GS_PSM_CT24)
                fbrgba |= 0x80000000u;
        }
        if (!passesDestinationAlphaTest(ctx.test, static_cast<uint8_t>(fpsm), rawFramebufferPixel))
            continue;
        bool zpass = false;
        switch (ztestMethod)
        {
        case 0:
            zpass = false;
            break;
        case 1:
            zpass = true;
            break;
        case 2:
            zpass = static_cast<uint32_t>(z) >= depthRaw[i];
            break;
        case 3:
            zpass = static_cast<uint32_t>(z) > depthRaw[i];
            break;
        }
        if (!zpass)
            continue;

        if (writesFramebuffer)
        {
            // A blending primitive reads the frame (frmw), so the blend above used this pixel's destination.
            if (blends && !(state.pabe && (a & 0x80u) == 0u))
            {
                r = blendR[i];
                g = blendG[i];
                b = blendB[i];
            }
            if (writeAlpha && pipe.fbaSetsAlpha)
                a = static_cast<uint8_t>(a | 0x80u);
            u32 pixel = pack32(r, g, b, a);
            if (ctx.frame.fbmsk != 0)
                pixel = (pixel & ~ctx.frame.fbmsk) | (fbrgba & ctx.frame.fbmsk);
            if (preserveDestinationAlpha)
                pixel = (pixel & 0x00FFFFFFu) | (fbrgba & 0xFF000000u);
            uint8_t *framePixel = m_vram + frameOff[i];
            if (pipe.undo)
                RecordUndo(pipe, framePixel, x, y);
            writeTarget(fpsm, framePixel, pixel);
        }
        if (writeDepth && !ctx.zbuf.zmask)
        {
            uint8_t *depthPixel = m_vram + depthOff[i];
            if (pipe.undo)
                RecordUndo(pipe, depthPixel, x, y);
            writeTarget(zpsm, depthPixel, static_cast<uint32_t>(z));
        }
        ++written;
    }
    return written;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state, const RasterContext &raster)
{
    PixelPipeline pipe = MakePixelPipeline(state);
    pipe.undo = raster.undo;
    pipe.undoPages = raster.undoPages;
    pipe.primitive = raster.primitive;
    return pipe;
}

GSCpuBackend::PixelPipeline GSCpuBackend::MakePixelPipeline(const GSDrawState &state)
{
    const auto &ctx = state.context;
    PixelPipeline pipe{};
    pipe.state = &state;
    pipe.fge = state.prim.fge;
    pipe.fbp = GSInternal::framePageBaseToBlock(ctx.frame.fbp);
    pipe.fbw = std::max<u32>(ctx.frame.fbw, 1u);
    pipe.fpsm = ctx.frame.psm;
    pipe.zbp = GSInternal::framePageBaseToBlock(ctx.zbuf.zbp);
    pipe.zpsm = ctx.zbuf.psm;
    pipe.ztestMethod = static_cast<uint32_t>((ctx.test >> 17) & 3u);
    pipe.destinationAlphaTestNeedsRead = ((ctx.test >> 14) & 0x1u) != 0u &&
                                         (pipe.fpsm == GS_PSM_CT32 || pipe.fpsm == GS_PSM_CT16 || pipe.fpsm == GS_PSM_CT16S);
    pipe.framebuffer16 = bitsPerPixel(pipe.fpsm) == 16;
    pipe.fbaSetsAlpha = (ctx.fba & 0x1ull) != 0ull && ctx.frame.psm != GS_PSM_CT24;
    const uint64_t alphaReg = ctx.alpha;
    pipe.asel = alphaReg & 3;
    pipe.bsel = (alphaReg >> 2) & 3;
    pipe.csel = (alphaReg >> 4) & 3;
    pipe.dsel = (alphaReg >> 6) & 3;
    pipe.fix = static_cast<uint8_t>((alphaReg >> 32) & 0xFF);
    pipe.frameOffset = GSMem::TargetPixelOffset(pipe.fpsm);
    pipe.depthOffset = GSMem::TargetPixelOffset(pipe.zpsm);
    return pipe;
}

uint32_t GSCpuBackend::LookupCLUT(const GSDrawState &state,
                                  uint8_t index,
                                  uint8_t cpsm,
                                  uint8_t csm,
                                  uint8_t csa,
                                  uint8_t sourcePsm)
{
    const bool sixteenBit = cpsm == GS_PSM_CT16 || cpsm == GS_PSM_CT16S;
    const uint32_t csaMask = sixteenBit ? 0x1Fu : 0x0Fu;
    const uint32_t clutBase = (static_cast<uint32_t>(csa) & csaMask) << 4u;
    const uint32_t sourceIndex = isFourBitIndexedPsm(sourcePsm)
                                     ? (static_cast<uint32_t>(index) & 0x0Fu)
                                     : static_cast<uint32_t>(index);

    uint32_t clutIndex = (clutBase + sourceIndex) & (sixteenBit ? 0x1FFu : 0x0FFu);
    if (!sixteenBit && csm == 0u && isEightBitIndexedPsm(sourcePsm))
    {
        const uint32_t block = std::min((sourceIndex & 0xF0u) + clutBase, 240u);
        clutIndex = block + (sourceIndex & 0x0Fu);
    }

    switch (cpsm)
    {
    case GS_PSM_CT32:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw);
    }
    case GS_PSM_CT24:
    {
        const uint32_t raw = static_cast<uint32_t>(m_clut[clutIndex]) | (static_cast<uint32_t>(m_clut[clutIndex + 256u]) << 16u);
        return applyTexa(state.texa, cpsm, raw & 0x00FFFFFFu);
    }
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
        return applyTexa(state.texa, cpsm, Rgba5551ToRgba8888(m_clut[clutIndex]));
    default:
        break;
    }

    return 0xFFFF00FFu;
}

void GSCpuBackend::ExpandClut(const GSDrawState &state, uint32_t *rgba)
{
    const auto &tex = state.context.tex0;
    for (uint32_t index = 0; index < 256u; ++index)
        rgba[index] = LookupCLUT(state, static_cast<u8>(index), tex.cpsm, tex.csm, tex.csa, tex.psm);
}

GSCpuBackend::TextureSampler GSCpuBackend::MakeTextureSampler(const GSDrawState &state, GSMem::TexturePageCache &cache, const uint32_t *clut)
{
    const auto &ctx = state.context;
    const auto &tex = ctx.tex0;
    TextureSampler sampler{};
    sampler.state = &state;
    sampler.psm = tex.psm;
    sampler.tbp0 = tex.tbp0;
    sampler.tbw = tex.tbw;
    sampler.texW = state.textureWidth;
    sampler.texH = state.textureHeight;
    const uint64_t clamp = ctx.clamp;
    sampler.wrapU = static_cast<uint8_t>(clamp & 0x3u);
    sampler.wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
    sampler.minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
    sampler.maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
    sampler.minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
    sampler.maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
    sampler.linear = state.linearFilter;
    sampler.cache = &cache;
    sampler.fetch = GSMem::TextureFetcher(tex.psm);
    sampler.fetchQuad = GSMem::TextureQuadFetcher(tex.psm);

    if (clut && (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm)))
    {
        sampler.clut = clut;
    }
    else if (isFourBitIndexedPsm(tex.psm) || isEightBitIndexedPsm(tex.psm))
    {
        // LookupCLUT depends only on these inputs and m_clut; expanding all 256 indices once lets the
        // per-texel path index a table. Kept per thread so concurrent rasterizers never share it.
        struct ExpandedClut
        {
            uint64_t generation = UINT64_MAX;
            uint8_t cpsm = 0, csm = 0, csa = 0, psm = 0, ta0 = 0, ta1 = 0;
            bool aem = false;
            std::array<uint32_t, 256> rgba{};
        };
        thread_local ExpandedClut expanded;
        if (expanded.generation != m_clutGeneration || expanded.cpsm != tex.cpsm ||
            expanded.csm != tex.csm || expanded.csa != tex.csa || expanded.psm != tex.psm ||
            expanded.ta0 != state.texa.ta0 || expanded.ta1 != state.texa.ta1 || expanded.aem != state.texa.aem)
        {
            expanded.generation = m_clutGeneration;
            expanded.cpsm = tex.cpsm;
            expanded.csm = tex.csm;
            expanded.csa = tex.csa;
            expanded.psm = tex.psm;
            expanded.ta0 = state.texa.ta0;
            expanded.ta1 = state.texa.ta1;
            expanded.aem = state.texa.aem;
            ExpandClut(state, expanded.rgba.data());
        }
        sampler.clut = expanded.rgba.data();
    }
    return sampler;
}

// The triangle rasterizer has a batched path and a per-pixel path that must write the same pixels, and
// row-band parallel drawing must match serial drawing. Fast floating-point math lets the compiler round
// the same interpolation differently in each path, so these functions keep strict IEEE semantics.
#if defined(_MSC_VER)
#pragma float_control(precise, on, push)
#endif

uint32_t GSCpuBackend::SampleTexture(const TextureSampler &sampler, float s, float t, float q, uint16_t u, uint16_t v)
{
    const int texW = sampler.texW;
    const int texH = sampler.texH;

    float texUf, texVf;
    if (sampler.state->prim.fst)
    {
        texUf = static_cast<float>(u) / 16.0f;
        texVf = static_cast<float>(v) / 16.0f;
    }
    else
    {
        const float invQ = 1.0f / fabsQ(q);
        texUf = s * invQ * static_cast<float>(texW);
        texVf = t * invQ * static_cast<float>(texH);
    }

    return SampleTextureAxes(sampler,
                             PrepareTextureAxis(texUf, texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear),
                             PrepareTextureAxis(texVf, texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear));
}

GSCpuBackend::TextureAxis GSCpuBackend::PrepareTextureAxis(float coordinate, int size, uint8_t mode, uint16_t regionMin, uint16_t regionMax, bool linear)
{
    TextureAxis axis{};
    if (!linear)
    {
        axis.c0 = wrapTextureCoordinate(static_cast<int>(coordinate), size, mode, regionMin, regionMax);
        return axis;
    }
    const float sample = coordinate - 0.5f;
    const int c0 = static_cast<int>(std::floor(sample));
    axis.frac = sample - static_cast<float>(c0);
    axis.c0 = wrapTextureCoordinate(c0, size, mode, regionMin, regionMax);
    axis.c1 = wrapTextureCoordinate(c0 + 1, size, mode, regionMin, regionMax);
    return axis;
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::SampleTexel(const TextureSampler &sampler, int u, int v)
{
    return ConvertTexel(sampler, sampler.fetch(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u), static_cast<u32>(v)));
}

PS2_FORCE_INLINE uint32_t GSCpuBackend::ConvertTexel(const TextureSampler &sampler, uint32_t out)
{
    if (sampler.clut)
        return sampler.clut[static_cast<u8>(out)];

    switch (sampler.psm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), out);
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        return applyTexa(sampler.state->texa, static_cast<uint8_t>(sampler.psm), Rgba5551ToRgba8888(out));
    }

    return 0xFFFF00FFu;
}

uint32_t GSCpuBackend::SampleTextureAxes(const TextureSampler &sampler, const TextureAxis &u, const TextureAxis &v)
{
    if (!sampler.linear)
    {
        return SampleTexel(sampler, u.c0, v.c0);
    }

    const float fx = u.frac;
    const float fy = v.frac;
    uint32_t quad[4];
    sampler.fetchQuad(*sampler.cache, m_vram, sampler.tbp0, sampler.tbw, static_cast<u32>(u.c0), static_cast<u32>(u.c1),
                      static_cast<u32>(v.c0), static_cast<u32>(v.c1), quad);
    const uint32_t c00 = ConvertTexel(sampler, quad[0]);
    const uint32_t c10 = ConvertTexel(sampler, quad[1]);
    const uint32_t c01 = ConvertTexel(sampler, quad[2]);
    const uint32_t c11 = ConvertTexel(sampler, quad[3]);
    if (fx >= 0.0f && fx <= 1.0f && fy >= 0.0f && fy <= 1.0f)
        return lerpTexels(c00, c10, c01, c11, fx, fy);

    const uint8_t r = lerpChannel(static_cast<uint8_t>(c00 & 0xFFu),
                                  static_cast<uint8_t>(c10 & 0xFFu),
                                  static_cast<uint8_t>(c01 & 0xFFu),
                                  static_cast<uint8_t>(c11 & 0xFFu),
                                  fx, fy);
    const uint8_t g = lerpChannel(static_cast<uint8_t>((c00 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 8) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 8) & 0xFFu),
                                  fx, fy);
    const uint8_t b = lerpChannel(static_cast<uint8_t>((c00 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 16) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 16) & 0xFFu),
                                  fx, fy);
    const uint8_t a = lerpChannel(static_cast<uint8_t>((c00 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c10 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c01 >> 24) & 0xFFu),
                                  static_cast<uint8_t>((c11 >> 24) & 0xFFu),
                                  fx, fy);

    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8) |
           (static_cast<uint32_t>(b) << 16) |
           (static_cast<uint32_t>(a) << 24);
}

void GSCpuBackend::DrawSprite(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;
    u32 z1 = static_cast<u32>(v1.z);

    if (x0 > x1)
        std::swap(x0, x1);
    if (y0 > y1)
        std::swap(y0, y1);

    const int unclippedX0 = x0;
    const int unclippedY0 = y0;
    const int spanX = std::max(1, x1 - x0);
    const int spanY = std::max(1, y1 - y0);
    const int unclippedX1 = unclippedX0 + spanX - 1;
    const int unclippedY1 = unclippedY0 + spanY - 1;

    // If the sprite rectangle is fully outside scissor, nothing should render.
    if (unclippedX1 < ctx.scissor.x0 || unclippedX0 > ctx.scissor.x1 ||
        unclippedY1 < ctx.scissor.y0 || unclippedY0 > ctx.scissor.y1)
        return;

    const int drawX0 = clampInt(unclippedX0, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY0 = clampInt(unclippedY0, ctx.scissor.y0, ctx.scissor.y1);
    const int drawX1 = clampInt(unclippedX1, ctx.scissor.x0, ctx.scissor.x1);
    const int drawY1 = clampInt(unclippedY1, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(drawY0) > raster.lastRow(drawY1))
        return;

    const uint64_t alphaReg = ctx.alpha;
    const uint8_t alphaMode = static_cast<uint8_t>(alphaReg & 0xFFu);
    const uint8_t alphaFix = static_cast<uint8_t>((alphaReg >> 32) & 0xFFu);

    uint8_t r = v1.r, g = v1.g, b = v1.b, a = v1.a;
    uint64_t writtenPixels = 0u;

    if (state.prim.tme)
    {
        const auto &tex = ctx.tex0;
        const int texW = state.textureWidth;
        const int texH = state.textureHeight;

        float u0f, v0f, u1f, v1f;
        if (state.prim.fst)
        {
            u0f = static_cast<float>(v0.u >> 4);
            v0f = static_cast<float>(v0.v >> 4);
            u1f = static_cast<float>(v1.u >> 4);
            v1f = static_cast<float>(v1.v >> 4);
        }
        else
        {
            const float q0 = fabsQ(v0.q);
            const float q1 = fabsQ(v1.q);
            u0f = (v0.s / q0) * static_cast<float>(texW);
            v0f = (v0.t / q0) * static_cast<float>(texH);
            u1f = (v1.s / q1) * static_cast<float>(texW);
            v1f = (v1.t / q1) * static_cast<float>(texH);
        }

        float spriteW = static_cast<float>(spanX);
        float spriteH = static_cast<float>(spanY);
        if (spriteW < 1.0f)
            spriteW = 1.0f;
        if (spriteH < 1.0f)
            spriteH = 1.0f;

        // Texel coordinates depend only on the column or the row, so wrap them once per axis
        // with exactly the arithmetic SampleTexture applies to each pixel.
        const uint64_t clamp = ctx.clamp;
        const uint8_t wrapU = static_cast<uint8_t>(clamp & 0x3u);
        const uint8_t wrapV = static_cast<uint8_t>((clamp >> 2) & 0x3u);
        const uint16_t minU = static_cast<uint16_t>((clamp >> 4) & 0x3FFu);
        const uint16_t maxU = static_cast<uint16_t>((clamp >> 14) & 0x3FFu);
        const uint16_t minV = static_cast<uint16_t>((clamp >> 24) & 0x3FFu);
        const uint16_t maxV = static_cast<uint16_t>((clamp >> 34) & 0x3FFu);
        auto axisCoordinate = [&](float texF, int size) -> float
        {
            if (state.prim.fst)
            {
                const int fixed = static_cast<int>((texF * 16.0f) + 0.5f);
                const uint16_t sample = static_cast<uint16_t>(clampInt(fixed, 0, 0xFFFF));
                return static_cast<float>(sample) / 16.0f;
            }
            const float normalized = texF / static_cast<float>(size);
            const float invQ = 1.0f / fabsQ(1.0f);
            return normalized * invQ * static_cast<float>(size);
        };

        thread_local std::vector<TextureAxis> columns;
        columns.resize(static_cast<size_t>(drawX1 - drawX0 + 1));
        for (int x = drawX0; x <= drawX1; ++x)
        {
            float tx = (static_cast<float>(x - unclippedX0) + 0.5f) / spriteW;
            float texUf = u0f + (u1f - u0f) * tx;
            columns[static_cast<size_t>(x - drawX0)] =
                PrepareTextureAxis(axisCoordinate(texUf, texW), texW, wrapU, minU, maxU, state.linearFilter);
        }

        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        const TextureSampler sampler = MakeTextureSampler(state, *raster.cache, raster.clut);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            float ty = (static_cast<float>(y - unclippedY0) + 0.5f) / spriteH;
            float texVf = v0f + (v1f - v0f) * ty;
            const TextureAxis row = PrepareTextureAxis(axisCoordinate(texVf, texH), texH, wrapV, minV, maxV, state.linearFilter);

            if (raster.batched)
            {
                // As for batched triangles: a chunk is sampled, then written as one span.
                auto writeRow = [&](auto frameFormat, auto depthFormat)
                {
                    constexpr uint32_t kFrame = decltype(frameFormat)::value;
                    constexpr uint32_t kDepth = decltype(depthFormat)::value;
                    SpanPixels span;
                    for (int chunkX = drawX0; chunkX <= drawX1; chunkX += SpanPixels::kMax)
                    {
                        const int count = std::min(SpanPixels::kMax, drawX1 - chunkX + 1);
                        uint32_t texels[SpanPixels::kMax];
                        for (int i = 0; i < count; ++i)
                        {
                            const int x = chunkX + i;
                            raster.beginSample(y, x);
                            texels[i] = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                            raster.sampled(y, x);
                        }
                        span.count = count;
                        for (int i = 0; i < count; ++i)
                        {
                            const uint32_t texel = texels[i];
                            const TextureCombineResult color = combineTexture(tex, r, g, b, a,
                                                                              static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                              static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                            if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            {
                                span.x[i] = chunkX + i;
                                span.z[i] = static_cast<int>(z1);
                                span.r[i] = color.r;
                                span.g[i] = color.g;
                                span.b[i] = color.b;
                                span.a[i] = color.a;
                                span.fog[i] = v1.fog;
                            }
                            else
                            {
                                writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, chunkX + i, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
                            }
                        }
                        if constexpr (kFrame != kAnyTarget && kDepth != kAnyTarget)
                            writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                    }
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeRow);
                continue;
            }

            for (int x = drawX0; x <= drawX1; ++x)
            {
                raster.beginSample(y, x);
                const uint32_t texel = SampleTextureAxes(sampler, columns[static_cast<size_t>(x - drawX0)], row);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const TextureCombineResult color = combineTexture(tex, r, g, b, a, tr, tg, tb, ta);
                writtenPixels += WritePixel(pipe, x, y, z1, color.r, color.g, color.b, color.a, v1.fog) ? 1u : 0u;
            }
        }
    }
    else
    {
        const PixelPipeline pipe = MakePixelPipeline(state, raster);
        for (int y = raster.firstRow(drawY0); y <= raster.lastRow(drawY1); ++y)
        {
            for (int x = drawX0; x <= drawX1; ++x)
                writtenPixels += WritePixel(pipe, x, y, z1, r, g, b, a, v1.fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        const uint64_t box = static_cast<uint64_t>(raster.lastRow(drawY1) - raster.firstRow(drawY0) + 1) *
                             static_cast<uint64_t>(drawX1 - drawX0 + 1);
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += box;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += box;
    }
}

void GSCpuBackend::DrawTriangle(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const GSVertex &v2 = batch.vertices[2];
    const auto &ctx = state.context;

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    float fx0 = v0.x - static_cast<float>(ofx);
    float fy0 = v0.y - static_cast<float>(ofy);
    float fx1 = v1.x - static_cast<float>(ofx);
    float fy1 = v1.y - static_cast<float>(ofy);
    float fx2 = v2.x - static_cast<float>(ofx);
    float fy2 = v2.y - static_cast<float>(ofy);

    int minX = static_cast<int>(std::floor(std::min({fx0, fx1, fx2})));
    int maxX = static_cast<int>(std::ceil(std::max({fx0, fx1, fx2})));
    int minY = static_cast<int>(std::floor(std::min({fy0, fy1, fy2})));
    int maxY = static_cast<int>(std::ceil(std::max({fy0, fy1, fy2})));

    minX = clampInt(minX, ctx.scissor.x0, ctx.scissor.x1);
    maxX = clampInt(maxX, ctx.scissor.x0, ctx.scissor.x1);
    minY = clampInt(minY, ctx.scissor.y0, ctx.scissor.y1);
    maxY = clampInt(maxY, ctx.scissor.y0, ctx.scissor.y1);
    if (raster.firstRow(minY) > raster.lastRow(maxY))
        return;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);
    const TextureSampler sampler = state.prim.tme ? MakeTextureSampler(state, *raster.cache, raster.clut) : TextureSampler{};

    float denom = (fy1 - fy2) * (fx0 - fx2) + (fx2 - fx1) * (fy0 - fy2);
    if (std::fabs(denom) < 0.001f)
        return;

    const float winding = (denom < 0.0f) ? -1.0f : 1.0f;
    const float invAbsDenom = 1.0f / std::fabs(denom);
    constexpr float kEdgeEpsilon = 1.0e-4f;

    // Each weight is linear in px along a row. Solving the three edge tests in double, widened by more than
    // the float evaluation can be off, bounds the columns worth testing; the exact per-pixel test below still
    // decides coverage, so the drawn pixels are unchanged while most of the bounding box is skipped.
    struct EdgeBound
    {
        double a = 0.0;   // weight change per pixel
        double b = 0.0;   // weight at px = 0 for the current row
        double err = 0.0; // bound on the float evaluation error of the weight
    };
    const double scale = static_cast<double>(winding) * static_cast<double>(invAbsDenom);
    const double extentX = static_cast<double>(std::max(std::fabs(static_cast<double>(minX) - fx2), std::fabs(static_cast<double>(maxX) + 1.0 - fx2)));
    auto rowEdge = [&](double A, double B, double py) -> EdgeBound
    {
        const double C = B * (py - fy2);
        EdgeBound edge;
        edge.a = A * scale;
        edge.b = (C - A * fx2) * scale;
        edge.err = (std::fabs(A) * extentX + std::fabs(C) + 1.0) * 1.0e-6 * std::fabs(scale) + 1.0e-6;
        return edge;
    };
    // Narrows [lo, hi] to the columns where a*px + b >= -eps could hold, px = x + 0.5.
    auto clipToEdge = [&](const EdgeBound &edge, int &lo, int &hi)
    {
        const double threshold = -static_cast<double>(kEdgeEpsilon) - edge.err - edge.b;
        if (std::fabs(edge.a) < 1.0e-12)
        {
            if (threshold > 0.0)
                hi = lo - 1;
            return;
        }
        const double boundary = threshold / edge.a - 0.5;
        if (!(std::fabs(boundary) < 1.0e9))
        {
            // Beyond any column: the whole row is on one side of this edge.
            if ((edge.a > 0.0) == (boundary > 0.0))
                hi = lo - 1;
            return;
        }
        const double margin = 2.0;
        if (edge.a > 0.0)
            lo = std::max(lo, static_cast<int>(std::floor(boundary - margin)));
        else
            hi = std::min(hi, static_cast<int>(std::ceil(boundary + margin)));
    };

    uint64_t insidePixels = 0u;
    uint64_t writtenPixels = 0u;
    uint64_t testedPixels = 0u;
    for (int y = raster.firstRow(minY); y <= raster.lastRow(maxY); ++y)
    {
        float py = static_cast<float>(y) + 0.5f;
        int spanX0 = minX;
        int spanX1 = maxX;
        {
            const double pyd = static_cast<double>(py);
            const EdgeBound e0 = rowEdge(static_cast<double>(fy1 - fy2), static_cast<double>(fx2 - fx1), pyd);
            const EdgeBound e1 = rowEdge(static_cast<double>(fy2 - fy0), static_cast<double>(fx0 - fx2), pyd);
            EdgeBound e2;
            e2.a = -(e0.a + e1.a);
            e2.b = 1.0 - e0.b - e1.b;
            e2.err = e0.err + e1.err + 1.0e-6;
            clipToEdge(e0, spanX0, spanX1);
            clipToEdge(e1, spanX0, spanX1);
            clipToEdge(e2, spanX0, spanX1);
        }
        if (spanX0 > spanX1)
            continue;
        testedPixels += static_cast<uint64_t>(spanX1 - spanX0 + 1);
        if (raster.batched && state.prim.tme)
        {
            // Pixel by pixel, every texel waits on its own interpolation, division and fetch, and the write
            // waits on the texel: one long dependency chain per pixel. Running each stage over a chunk of the
            // row lets independent pixels overlap. Batched primitives never sample anything their batch's
            // writes change, so sampling a chunk before writing it reads the same texels, in the same order.
            constexpr int kChunk = 32;
            int xs[kChunk];
            float w0s[kChunk];
            float w1s[kChunk];
            float w2s[kChunk];
            uint32_t texels[kChunk];
            TextureAxis axesU[kChunk];
            TextureAxis axesV[kChunk];
            for (int chunkX = spanX0; chunkX <= spanX1; chunkX += kChunk)
            {
                const int chunkEnd = std::min(spanX1, chunkX + kChunk - 1);
                int count = 0;
                for (int x = chunkX; x <= chunkEnd; ++x)
                {
                    float px = static_cast<float>(x) + 0.5f;
                    float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
                    float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
                    float w2 = 1.0f - w0 - w1;
                    xs[count] = x;
                    w0s[count] = w0;
                    w1s[count] = w1;
                    w2s[count] = w2;
                    count += (w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon) ? 0 : 1;
                }
                insidePixels += static_cast<uint64_t>(count);
                // Texel coordinates exactly as SampleTexture derives them.
                const float texWf = static_cast<float>(sampler.texW);
                const float texHf = static_cast<float>(sampler.texH);
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    float texUf, texVf;
                    if (state.prim.fst)
                    {
                        const uint16_t iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                        const uint16_t iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                        texUf = static_cast<float>(iu) / 16.0f;
                        texVf = static_cast<float>(iv) / 16.0f;
                    }
                    else
                    {
                        const float is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                        const float it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                        const float iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                        const float invQ = 1.0f / fabsQ(iq);
                        texUf = is * invQ * texWf;
                        texVf = it * invQ * texHf;
                    }
                    axesU[i] = PrepareTextureAxis(texUf, sampler.texW, sampler.wrapU, sampler.minU, sampler.maxU, sampler.linear);
                    axesV[i] = PrepareTextureAxis(texVf, sampler.texH, sampler.wrapV, sampler.minV, sampler.maxV, sampler.linear);
                }
                for (int i = 0; i < count; ++i)
                {
                    raster.beginSample(y, xs[i]);
                    texels[i] = SampleTextureAxes(sampler, axesU[i], axesV[i]);
                    raster.sampled(y, xs[i]);
                }
                auto writeChunk = [&](auto frameFormat, auto depthFormat)
                {
                constexpr uint32_t kFrame = decltype(frameFormat)::value;
                constexpr uint32_t kDepth = decltype(depthFormat)::value;
                constexpr bool staged = kFrame != kAnyTarget && kDepth != kAnyTarget;
                SpanPixels span;
                span.count = 0;
                for (int i = 0; i < count; ++i)
                {
                    const float w0 = w0s[i], w1 = w1s[i], w2 = w2s[i];
                    const double z = v0.z * w0 + v1.z * w1 + v2.z * w2;
                    uint8_t r, g, b, a;
                    if (state.prim.iip)
                    {
                        r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                        g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                        b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                        a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
                    }
                    else
                    {
                        r = v2.r;
                        g = v2.g;
                        b = v2.b;
                        a = v2.a;
                    }
                    const uint32_t texel = texels[i];
                    const TextureCombineResult color = combineTexture(ctx.tex0, r, g, b, a,
                                                                      static_cast<uint8_t>(texel & 0xFF), static_cast<uint8_t>((texel >> 8) & 0xFF),
                                                                      static_cast<uint8_t>((texel >> 16) & 0xFF), static_cast<uint8_t>((texel >> 24) & 0xFF));
                    const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
                    if constexpr (staged)
                    {
                        const int k = span.count++;
                        span.x[k] = xs[i];
                        span.z[k] = static_cast<int>(static_cast<u32>(z + 0.5));
                        span.r[k] = color.r;
                        span.g[k] = color.g;
                        span.b[k] = color.b;
                        span.a[k] = color.a;
                        span.fog[k] = fog;
                    }
                    else
                    {
                        writtenPixels += WritePixelFor<kFrame, kDepth>(pipe, xs[i], y, static_cast<u32>(z + 0.5), color.r, color.g, color.b,
                                                                       color.a, fog) ? 1u : 0u;
                    }
                }
                if constexpr (staged)
                    writtenPixels += WriteSpanFor<kFrame, kDepth>(pipe, y, span);
                };
                dispatchTargetFormats(pipe.fpsm, pipe.zpsm, writeChunk);
            }
            continue;
        }
        for (int x = spanX0; x <= spanX1; ++x)
        {
            float px = static_cast<float>(x) + 0.5f;

            float w0 = (((fy1 - fy2) * (px - fx2) + (fx2 - fx1) * (py - fy2)) * winding) * invAbsDenom;
            float w1 = (((fy2 - fy0) * (px - fx2) + (fx0 - fx2) * (py - fy2)) * winding) * invAbsDenom;
            float w2 = 1.0f - w0 - w1;

            if (w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon)
                continue;
            ++insidePixels;

            double z = v0.z * w0 + v1.z * w1 + v2.z * w2;

            uint8_t r, g, b, a;
            if (state.prim.iip)
            {
                r = clampU8(static_cast<int>(v0.r * w0 + v1.r * w1 + v2.r * w2));
                g = clampU8(static_cast<int>(v0.g * w0 + v1.g * w1 + v2.g * w2));
                b = clampU8(static_cast<int>(v0.b * w0 + v1.b * w1 + v2.b * w2));
                a = clampU8(static_cast<int>(v0.a * w0 + v1.a * w1 + v2.a * w2));
            }
            else
            {
                r = v2.r;
                g = v2.g;
                b = v2.b;
                a = v2.a;
            }

            if (state.prim.tme)
            {
                float is, it, iq;
                uint16_t iu, iv;
                if (state.prim.fst)
                {
                    iu = static_cast<uint16_t>(v0.u * w0 + v1.u * w1 + v2.u * w2);
                    iv = static_cast<uint16_t>(v0.v * w0 + v1.v * w1 + v2.v * w2);
                    is = 0.0f;
                    it = 0.0f;
                    iq = 1.0f;
                }
                else
                {
                    // The GS DDA interpolates the homogeneous S, T and Q
                    // values. Texel coordinates are calculated from S/Q and
                    // T/Q only after interpolation.
                    is = v0.s * w0 + v1.s * w1 + v2.s * w2;
                    it = v0.t * w0 + v1.t * w1 + v2.t * w2;
                    iq = v0.q * w0 + v1.q * w1 + v2.q * w2;
                    iu = 0;
                    iv = 0;
                }

                raster.beginSample(y, x);
                uint32_t texel = SampleTexture(sampler, is, it, iq, iu, iv);
                raster.sampled(y, x);

                uint8_t tr = static_cast<uint8_t>(texel & 0xFF);
                uint8_t tg = static_cast<uint8_t>((texel >> 8) & 0xFF);
                uint8_t tb = static_cast<uint8_t>((texel >> 16) & 0xFF);
                uint8_t ta = static_cast<uint8_t>((texel >> 24) & 0xFF);

                const auto &tex = ctx.tex0;
                const uint8_t shadeR = r;
                const uint8_t shadeG = g;
                const uint8_t shadeB = b;
                const uint8_t shadeA = a;
                const TextureCombineResult color = combineTexture(tex, shadeR, shadeG, shadeB, shadeA, tr, tg, tb, ta);

                r = color.r;
                g = color.g;
                b = color.b;
                a = color.a;
            }

            const uint8_t fog = clampU8(static_cast<int>(v0.fog * w0 + v1.fog * w1 + v2.fog * w2));
            writtenPixels += WritePixel(pipe, x, y, static_cast<u32>(z + 0.5), r, g, b, a, fog) ? 1u : 0u;
        }
    }
    if (raster.stats)
    {
        // Pixels the edge test ran on, after the per-row column bounds.
        const uint64_t box = testedPixels;
        raster.stats->boxPixels += box;
        raster.stats->insidePixels += insidePixels;
        raster.stats->writtenPixels += writtenPixels;
        if (state.prim.tme)
            raster.stats->texSamples += insidePixels;
        if (static_cast<uint64_t>(maxY - minY + 1) * static_cast<uint64_t>(maxX - minX + 1) >= 65536u)
        {
            raster.stats->bigBoxPixels += box;
            raster.stats->bigInsidePixels += insidePixels;
        }
    }
}

#if defined(_MSC_VER)
#pragma float_control(pop)
#endif

void GSCpuBackend::DrawLine(const GSPrimitiveBatch &batch, const RasterContext &raster)
{
    const GSDrawState &state = batch.state;
    const GSVertex &v0 = batch.vertices[0];
    const GSVertex &v1 = batch.vertices[1];
    const auto &ctx = state.context;
    const PixelPipeline pipe = MakePixelPipeline(state, raster);

    int ofx = ctx.xyoffset.ofx >> 4;
    int ofy = ctx.xyoffset.ofy >> 4;

    int x0 = static_cast<int>(v0.x) - ofx;
    int y0 = static_cast<int>(v0.y) - ofy;
    int x1 = static_cast<int>(v1.x) - ofx;
    int y1 = static_cast<int>(v1.y) - ofy;

    int dx = std::abs(x1 - x0);
    int dy = -std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;

    int totalSteps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
    if (totalSteps == 0)
        totalSteps = 1;
    int step = 0;

    for (;;)
    {
        float t = static_cast<float>(step) / static_cast<float>(totalSteps);
        uint8_t r, g, b, a;
        if (state.prim.iip)
        {
            r = clampU8(static_cast<int>(v0.r + (v1.r - v0.r) * t));
            g = clampU8(static_cast<int>(v0.g + (v1.g - v0.g) * t));
            b = clampU8(static_cast<int>(v0.b + (v1.b - v0.b) * t));
            a = clampU8(static_cast<int>(v0.a + (v1.a - v0.a) * t));
        }
        else
        {
            r = v1.r;
            g = v1.g;
            b = v1.b;
            a = v1.a;
        }

        double z = (v0.z + (v1.z - v0.z) * t);
        const uint8_t fog = clampU8(static_cast<int>(v0.fog + (v1.fog - v0.fog) * t));
        if (raster.ownsRow(y0))
            WritePixel(pipe, x0, y0, static_cast<u32>(z), r, g, b, a, fog);

        if (x0 == x1 && y0 == y1)
            break;

        int e2 = 2 * err;
        if (e2 >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx)
        {
            err += dx;
            y0 += sy;
        }
        ++step;
    }
}

void GSCpuBackend::BeginTransferNow(const GSTransferCommand &command)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    m_transfer = command;
    m_transferState.x = command.trxpos.dsax;
    m_transferState.y = command.trxpos.dsay;
    m_transferState.totalPixels = static_cast<uint32_t>(command.trxreg.rrw) * static_cast<uint32_t>(command.trxreg.rrh);
    m_transferState.copiedPixels = 0u;
    m_transferState.direction = command.direction;
    m_transferState.localToHostPendingBytes = 0u;
    m_uploadCarryBytes = 0u;

    if (command.direction == 2u)
        PerformLocalToLocalTransfer();
    else if (command.direction == 1u)
        PerformLocalToHostTransfer();
}

void GSCpuBackend::UploadImageNow(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Transfer);
    if (!data || sizeBytes == 0u || !m_vram || m_transferState.direction != 0u)
        return;
    if (m_transfer.trxreg.rrw == 0u || m_transfer.trxreg.rrh == 0u || m_transferState.totalPixels == 0u)
        return;

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t dsax = m_transfer.trxpos.dsax;
    uint32_t offset = 0u;
    // Track the column/row of copiedPixels incrementally; a divide per uploaded pixel showed up in movie playback.
    uint32_t column = m_transferState.copiedPixels % rrw;
    uint32_t row = m_transferState.copiedPixels / rrw;

    auto advancePixel = [&](uint32_t count)
    {
        const uint32_t totalPixels = m_transferState.totalPixels;
        m_transferState.copiedPixels =
            std::min<uint32_t>(totalPixels, m_transferState.copiedPixels + count);

        if (m_transferState.copiedPixels >= totalPixels)
        {
            m_transferState.direction = 3u;
            m_transferState.totalPixels = 0u;
            return;
        }

        column += count;
        while (column >= rrw)
        {
            column -= rrw;
            ++row;
        }
        m_transferState.x = dsax + column;
        m_transferState.y = m_transfer.trxpos.dsay + row;
    };

    uint32_t bytesPerPixel = 0u;
    switch (dpsm)
    {
    case GS_PSM_CT32:
    case GS_PSM_Z32:
        bytesPerPixel = 4u;
        break;
    case GS_PSM_CT24:
    case GS_PSM_Z24:
        bytesPerPixel = 3u;
        break;
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
        bytesPerPixel = 2u;
        break;
    default:
        break;
    }

    // round6 R6-6：Host→Local 上传整块目的矩形先按行记脏（WriteVramUnlocked 另按像素逐行兜底）。
    // dbp 为页单位，MarkFrameRowsDirty 第一参数按块单位解释，先 <<5 换算。
    if (m_dirtyPresent)
    {
        const uint32_t dbpBlocks = dbp << 5u;
        const uint32_t bandY0 = m_transfer.trxpos.dsay;
        const uint32_t bandY1 = bandY0 + m_transfer.trxreg.rrh - 1u;
        m_dirtyPresent->MarkFrameRowsDirty(dbpBlocks, dbw, dpsm, bandY0, bandY1);
    }

    if (bytesPerPixel != 0u)
    {
        auto writeDirectPixel = [&](const uint8_t *bytes)
        {
            uint32_t value = 0u;
            std::memcpy(&value, bytes, bytesPerPixel);
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, value);
            advancePixel(1u);
        };

        if (m_uploadCarryBytes != 0u)
        {
            const uint32_t take = std::min<uint32_t>(bytesPerPixel - m_uploadCarryBytes, sizeBytes);
            std::memcpy(m_uploadCarry.data() + m_uploadCarryBytes, data, take);
            m_uploadCarryBytes += take;
            offset = take;
            if (m_uploadCarryBytes < bytesPerPixel)
                return;
            m_uploadCarryBytes = 0u;
            writeDirectPixel(m_uploadCarry.data());
        }

        while (m_transferState.direction == 0u && sizeBytes - offset >= bytesPerPixel)
        {
            writeDirectPixel(data + offset);
            offset += bytesPerPixel;
        }

        if (m_transferState.direction == 0u && offset < sizeBytes)
        {
            m_uploadCarryBytes = sizeBytes - offset;
            std::memcpy(m_uploadCarry.data(), data + offset, m_uploadCarryBytes);
        }
        return;
    }

    while (offset < sizeBytes && m_transferState.direction == 0u)
    {
        switch (dpsm)
        {
        case GS_PSM_T8:
        case GS_PSM_T8H:
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, data[offset++]);
            advancePixel(1u);
            break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH:
        {
            const uint8_t packed = data[offset++];
            const uint32_t firstPixel = m_transferState.copiedPixels;
            WriteVramUnlocked(dpsm, dbp, dbw,
                              dsax + column,
                              m_transfer.trxpos.dsay + row,
                              packed & 0x0Fu);
            if (firstPixel + 1u < m_transferState.totalPixels)
            {
                const bool wraps = column + 1u >= rrw;
                WriteVramUnlocked(dpsm, dbp, dbw,
                                  dsax + (wraps ? column + 1u - rrw : column + 1u),
                                  m_transfer.trxpos.dsay + (wraps ? row + 1u : row),
                                  (packed >> 4u) & 0x0Fu);
            }
            advancePixel(std::min<uint32_t>(2u, m_transferState.totalPixels - firstPixel));
            break;
        }
        default:
            return;
        }
    }
}

void GSCpuBackend::PerformLocalToLocalTransfer()
{
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t total = rrw * rrh;
    if (total == 0u)
    {
        m_transferState.direction = 3u;
        return;
    }

    for (uint32_t pixel = 0; pixel < total; ++pixel)
    {
        uint32_t x = pixel % rrw;
        uint32_t y = pixel / rrw;
        if ((m_transfer.trxpos.dir & 0x2u) != 0u)
            x = rrw - x - 1u;
        if ((m_transfer.trxpos.dir & 0x1u) != 0u)
            y = rrh - y - 1u;

        const uint32_t value = ReadVramUnlocked(m_transfer.bitbltbuf.spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u),
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        WriteVramUnlocked(m_transfer.bitbltbuf.dpsm,
                          m_transfer.bitbltbuf.dbp,
                          std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u),
                          x + m_transfer.trxpos.dsax,
                          y + m_transfer.trxpos.dsay,
                          value);
    }

    m_transferState.copiedPixels = total;
    m_transferState.direction = 3u;
}

void GSCpuBackend::PerformLocalToHostTransfer()
{
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t sbw = std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u);
    const uint8_t spsm = m_transfer.bitbltbuf.spsm;
    const uint32_t bpp = static_cast<uint32_t>(GSMem::BitsPerPixel(static_cast<GSMem::PixelStorageMode>(spsm)));
    const uint32_t total = rrw * rrh;
    m_localToHostBuffer.reserve((static_cast<size_t>(total) * bpp + 7u) / 8u);

    for (uint32_t pixel = 0u; pixel < total; ++pixel)
    {
        const uint32_t x = pixel % rrw;
        const uint32_t y = pixel / rrw;
        const uint32_t value = ReadVramUnlocked(spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                sbw,
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        switch (bpp)
        {
        case 32:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 24u));
            break;
        case 24:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 16u));
            break;
        case 16:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value >> 8u));
            break;
        case 8:
            m_localToHostBuffer.push_back(static_cast<uint8_t>(value));
            break;
        case 4:
        {
            if ((pixel & 1u) != 0u)
                break;
            uint32_t next = 0u;
            if (pixel + 1u < total)
            {
                const uint32_t nextPixel = pixel + 1u;
                const uint32_t nextX = nextPixel % rrw;
                const uint32_t nextY = nextPixel / rrw;
                next = ReadVramUnlocked(spsm, m_transfer.bitbltbuf.sbp, sbw,
                                        nextX + m_transfer.trxpos.ssax,
                                        nextY + m_transfer.trxpos.ssay);
            }
            m_localToHostBuffer.push_back(static_cast<uint8_t>((value & 0x0Fu) | ((next & 0x0Fu) << 4u)));
            break;
        }
        default:
            break;
        }
    }

    m_transferState.copiedPixels = total;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size();
}

uint32_t GSCpuBackend::ConsumeLocalToHostBytesNow(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!dst || maxBytes == 0u || m_localToHostReadPos >= m_localToHostBuffer.size())
        return 0u;
    const size_t count = std::min<size_t>(maxBytes, m_localToHostBuffer.size() - m_localToHostReadPos);
    std::memcpy(dst, m_localToHostBuffer.data() + m_localToHostReadPos, count);
    m_localToHostReadPos += count;
    m_transferState.localToHostPendingBytes = m_localToHostBuffer.size() - m_localToHostReadPos;
    return static_cast<uint32_t>(count);
}

bool GSCpuBackend::ClearFramebufferNow(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Other);
    if (!m_vram || context.frame.fbw == 0u)
        return false;

    const uint32_t x0 = context.scissor.x0;
    const uint32_t x1 = std::max<uint32_t>(x0, context.scissor.x1);
    const uint32_t y0 = context.scissor.y0;
    const uint32_t y1 = std::max<uint32_t>(y0, context.scissor.y1);
    uint8_t r = static_cast<uint8_t>(rgba);
    uint8_t g = static_cast<uint8_t>(rgba >> 8u);
    uint8_t b = static_cast<uint8_t>(rgba >> 16u);
    uint8_t a = static_cast<uint8_t>(rgba >> 24u);
    if ((context.fba & 1ull) != 0ull && context.frame.psm != GS_PSM_CT24)
        a |= 0x80u;

    const uint32_t fbp = GSInternal::framePageBaseToBlock(context.frame.fbp);
    const uint32_t fbw = std::max<uint32_t>(context.frame.fbw, 1u);
    if (context.frame.psm != GS_PSM_CT32 && context.frame.psm != GS_PSM_CT24 && context.frame.psm != GS_PSM_CT16 &&
        context.frame.psm != GS_PSM_CT16S)
        return false;
    // round3 C1：记录清屏触及的行（脏行缓存；行级复用解码路径尚未切换）。
    // round6 R6-6：base 按块单位（fbp 已在上方 framePageBaseToBlock 转换）传入。
    if (m_dirtyPresent)
        m_dirtyPresent->MarkFrameRowsDirty(fbp, context.frame.fbw,
                                           context.frame.psm, y0, y1);
    // WriteVramUnlocked snapshots the texture cache's live page before the first write to it. A row writes
    // exactly the pages of its span and the live page keeps its bytes until then, so checking every row up
    // front is the same, and leaves the rows free to be written directly and in parallel.
    for (uint32_t y = y0; y <= y1; ++y)
    {
        uint32_t livePage = 0u;
        if (!m_texturePageCache.LivePage(livePage))
            break;
        if (spanHasPage(pageSpan(fbp, fbw, context.frame.psm, x0, y, x1, y), livePage / GSMem::TexturePageCache::kPageSize))
            m_texturePageCache.Snapshot(m_vram);
    }
    const WriteVramFunc write = m_writeVramFuncs[context.frame.psm & 0x3Fu];
    const ReadVramFunc read = m_readVramFuncs[context.frame.psm & 0x3Fu];
    const bool sixteen = context.frame.psm == GS_PSM_CT16 || context.frame.psm == GS_PSM_CT16S;
    const uint32_t mask = sixteen ? static_cast<uint16_t>(context.frame.fbmsk) : context.frame.fbmsk;
    const uint32_t source = sixteen ? encodeFramePixelPSMCT16(r, g, b, a)
                                    : static_cast<uint32_t>(r) | (static_cast<uint32_t>(g) << 8u) |
                                          (static_cast<uint32_t>(b) << 16u) | (static_cast<uint32_t>(a) << 24u);
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
    const uint64_t pixels = static_cast<uint64_t>(y1 - y0 + 1u) * static_cast<uint64_t>(x1 - x0 + 1u);
    if (pixels < kMinParallelPixels || RasterParticipants() <= 1u)
    {
        clearRows(y0, y1);
        return true;
    }
    // A pixel's bytes belong to its row alone, so rows clear independently.
    if (!m_workers || m_workers->participants() != RasterParticipants())
        m_workers = std::make_unique<RasterWorkers>(RasterParticipants());
    const uint32_t chunks = (y1 - y0) / 8u + 1u;
    m_workers->runBands(chunks, [&](uint32_t chunk)
                        { clearRows(y0 + chunk * 8u, std::min(y1, y0 + chunk * 8u + 7u)); });
    return true;
}

bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;

    for (uint32_t y = 0; y < height; ++y)
    {
        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    // Snapshot local memory under the backend lock, then perform the expensive
    // display conversion without holding the producer-side raster lock.
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        // The capture taken at this vblank pairs the display registers with the memory the game had
        // finished drawing by then. Live memory races the EE: between building the request and copying
        // VRAM, the game can clear the buffer DISPFB still names (it clears the next draw buffer before
        // moving DISPFB off it), which showed as a black frame every few seconds in Mana Khemia's maps.
        // Only when nothing was queued since the vblank is live memory still the vblank state, unless
        // the GS thread is behind, in which case the previous capture is the newest consistent frame.
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        if (!m_capturedVram.empty() && (captureIsCurrent || behind))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
        }
    }
    if (!captured)
        SnapshotVramNow(snapshot);
    if (snapshot.empty())
        return {};

    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.Initialize(snapshot.data(), static_cast<uint32_t>(snapshot.size()));
    return snapshotBackend.PresentFromLocalMemory(shown);
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request)
{
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    // In interlaced field mode (SMODE2 INT=1, FFMD=0) each field reads alternate lines of the same
    // full-height buffer and a TV shows both, so the host presents the whole buffer instead of
    // line-doubling one field, which halved the vertical resolution.
    (void)smode2;
    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;
        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            CopyFrameToHostRgba(request.preferredSource, width, height, pixels, preserveAlpha, true, false, 0u, 0u))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !CopyFrameToHostRgba(displayFrame, width, height, pixels, preserveAlpha, true, true, origin.x, origin.y))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, height) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, height, candidatePixels, preserveAlpha, true, true, 0u, 0u))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, height) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                break;
            }
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        if (copySource(displayFrame1, origin1, width1, height1, false, true, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint8_t bgR = static_cast<uint8_t>(request.bgcolor);
            const uint8_t bgG = static_cast<uint8_t>(request.bgcolor >> 8u);
            const uint8_t bgB = static_cast<uint8_t>(request.bgcolor >> 16u);
            for (uint32_t y = 0; y < result.height; ++y)
                for (uint32_t x = 0; x < result.width; ++x)
                {
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    dst[0] = bgR;
                    dst[1] = bgG;
                    dst[2] = bgB;
                    dst[3] = pmode.alp;
                }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, selected, result.pixels, result.usedPreferred))
        return {};
    normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    return result;
}

----- END FILE -----


----- FILE: dx11_work/03_impl/smoke/dx11_compare_selfcheck.cpp -----
// round5-fix DX11 渲染级逐像素对比自检（独立于 runtime 构建，直构后端）。
// 同一份 4MiB VRAM、同一组 GSBatch，分别喂 GSCpuBackend（参考）与 GSDx11Backend，
// Submit -> Flush -> Present 后逐像素比较帧矩形 CT32 内容。
// R7-8：非零底色预填；同时比对 ReadVram(host) 与 SnapshotVram(snap)；区分 FALLBACK/PASS/DIFF；
//       强制 enableCompare=true（同步回读比对）、asyncPull=false；无任何 GPU 放行时退出码 3。
// R7-4 探针：统计 cpuOnly / dxOnly / bothDiffColor / bothSame 像素数与 cpuOnly、dxOnly bbox，
//       首差异坐标与双方原始 RGBA，用于区分坐标/覆盖偏移与块级 swizzle 地址偏差。
// 用例：A 纯色三角 / B CT32 纹理 / C T8+CLUT / D ABE 混合 / E xyoffset 非零 / F Z 写测。
#include "runtime/gs/gs_cpu_backend.h"
#include "runtime/gs/dx11/gs_dx11_backend.h"
#include "runtime/gs/dx11/gs_dx11_config.h"
#include "runtime/gs/ps2_gs_memory.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <vector>
#include <climits>

namespace
{
constexpr uint32_t kVramBytes = 4u * 1024u * 1024u;
constexpr uint32_t kFbp = 0u;
constexpr uint32_t kFbpBlocks = kFbp << 5u;
constexpr uint32_t kFbw = 4u;
constexpr uint32_t kWidth = kFbw * 64u;
constexpr uint32_t kHeight = 256u;
// 非零底色（packed 0xAABBGGRR）：0x20,0x40,0x60,0xFF
constexpr uint32_t kBg = 0xFF604020u;

GSPrimitiveBatch MakeBaseTriangle() noexcept
{
    GSPrimitiveBatch batch{};
    batch.vertexCount = 3u;
    batch.state.prim.type = GS_PRIM_TRIANGLE;
    batch.state.prim.iip = false;
    batch.state.prim.tme = false;
    batch.state.prim.fge = false;
    batch.state.prim.abe = false;
    batch.state.prim.aa1 = false;
    batch.state.prim.fst = false;
    batch.state.colclamp = 1u;
    batch.state.dthe = 0u;
    batch.state.pabe = false;
    batch.state.scanmsk = 0u;

    GSContext &gs = batch.state.context;
    gs.frame.fbp = kFbp;
    gs.frame.fbw = kFbw;
    gs.frame.psm = GS_PSM_CT32;
    gs.frame.fbmsk = 0u;
    gs.scissor.x0 = 0u;
    gs.scissor.y0 = 0u;
    gs.scissor.x1 = kWidth - 1u;
    gs.scissor.y1 = kHeight - 1u;
    gs.xyoffset.ofx = 0u;
    gs.xyoffset.ofy = 0u;
    gs.fba = 0u;
    gs.zbuf.zbp = 0u;
    gs.zbuf.psm = GS_PSM_Z32;
    gs.zbuf.zmask = true;
    gs.test = (1ull << 16u) | (1ull << 17u);

    batch.vertices[0] = GSVertex{100.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[1] = GSVertex{140.0f, 100.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    batch.vertices[2] = GSVertex{120.0f, 140.0f, 0.0, 255, 60, 60, 255, 1.0f, 0.0f, 0.0f, 0, 0, 0};
    return batch;
}

GSPresentationRequest MakeRequest() noexcept
{
    GSPresentationRequest req{};
    req.pmode = 0x1ull;
    req.display1 = (static_cast<uint64_t>(kWidth - 1u) << 32u) |
                   (static_cast<uint64_t>(kHeight - 1u) << 44u);
    req.dispfb1 = (static_cast<uint64_t>(kFbp) & 0x1FFull) |
                  ((static_cast<uint64_t>(kFbw) & 0x3Full) << 9u) |
                  ((static_cast<uint64_t>(GS_PSM_CT32) & 0x1Full) << 15u);
    GSFrameReg src{};
    src.fbp = kFbp;
    src.fbw = kFbw;
    src.psm = GS_PSM_CT32;
    src.fbmsk = 0u;
    req.hasPreferredSource = true;
    req.preferredSource = src;
    req.preferredDestFbp = kFbp;
    req.contextFrames[0] = src;
    return req;
}

struct Bbox
{
    int32_t minX = INT32_MAX, minY = INT32_MAX, maxX = INT32_MIN, maxY = INT32_MIN;
    uint32_t count = 0u;
    void Add(int32_t x, int32_t y) noexcept
    {
        minX = std::min(minX, x); minY = std::min(minY, y);
        maxX = std::max(maxX, x); maxY = std::max(maxY, y);
        ++count;
    }
};

struct CompareResult
{
    uint64_t total = 0u;
    uint64_t diff = 0u;
    uint32_t firstX = UINT32_MAX;
    uint32_t firstY = UINT32_MAX;
    uint32_t firstCpu = 0u;
    uint32_t firstDx = 0u;
    uint64_t accepted = 0u;
    uint64_t fallback = 0u;
    bool dxActive = false;
    bool dxLost = false;
    uint64_t snapMismatch = 0u;
    Bbox cpuOnly;
    Bbox dxOnly;
    uint64_t bothDiffColor = 0u;
    uint64_t bothSame = 0u;
};

static inline const char *PackedName(uint32_t v) noexcept
{
    static char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return buf;
}

CompareResult CompareCase(const char *tag, const GSPrimitiveBatch &batch)
{
    CompareResult res{};
    GSPresentationRequest req = MakeRequest();

    // ---- CPU 参考后端（非零底色预填）----
    std::vector<uint8_t> cpuVram(kVramBytes, 0u);
    GSCpuBackend cpuBackend;
    cpuBackend.Initialize(cpuVram.data(), static_cast<uint32_t>(cpuVram.size()));
    cpuBackend.ClearFramebuffer(batch.state.context, kBg);
    cpuBackend.Submit(batch);
    cpuBackend.Flush();
    cpuBackend.Present(req);

    // ---- DX11 后端（强制 enableCompare / 同步路径）----
    std::vector<uint8_t> dxVram(kVramBytes, 0u);
    GSDx11Config dxCfg = LoadGSDx11ConfigFromEnv();
    dxCfg.enableTextureSampling = true;
    dxCfg.enableCompare = true;   // R7-8：回放比对口径，强制同步回读，不走异步
    dxCfg.asyncPull = false;
    // enableClutSample / enableCsm2Clut 保持 env 默认（默认关，保守回退 CPU）
    GSDx11Backend dxBackend(dxCfg);
    dxBackend.Initialize(dxVram.data(), static_cast<uint32_t>(dxVram.size()));
    dxBackend.ClearFramebuffer(batch.state.context, kBg);
    dxBackend.Submit(batch);
    dxBackend.Flush();
    dxBackend.Present(req);

    res.dxActive = dxBackend.IsDxReady();
    res.dxLost = dxBackend.IsDeviceLost();
    res.accepted = dxBackend.AcceptedCount();
    res.fallback = dxBackend.FallbackCount();

    std::vector<uint8_t> snap;
    dxBackend.SnapshotVram(snap);

    for (uint32_t y = 0u; y < kHeight; ++y)
    {
        for (uint32_t x = 0u; x < kWidth; ++x)
        {
            ++res.total;
            const uint32_t cpuPx = GSMem::ReadCT32(cpuVram.data(), kFbpBlocks, kFbw, x, y);
            const uint32_t dxHost = dxBackend.ReadVram(GS_PSM_CT32, kFbpBlocks, kFbw, x, y);
            const uint32_t dxSnap = GSMem::ReadCT32(snap.data(), kFbpBlocks, kFbw, x, y);
            if (dxHost != dxSnap) ++res.snapMismatch;

            const bool cpuNonBg = cpuPx != kBg;
            const bool dxNonBg = dxHost != kBg;
            if (cpuNonBg && dxNonBg)
            {
                if (cpuPx == dxHost) ++res.bothSame; else ++res.bothDiffColor;
            }
            else if (cpuNonBg && !dxNonBg) res.cpuOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y));
            else if (!cpuNonBg && dxNonBg) res.dxOnly.Add(static_cast<int32_t>(x), static_cast<int32_t>(y));

            if (cpuPx != dxHost)
            {
                ++res.diff;
                if (res.diff == 1u)
                {
                    res.firstX = x;
                    res.firstY = y;
                    res.firstCpu = cpuPx;
                    res.firstDx = dxHost;
                }
            }
        }
    }

    std::printf("[dx11-compare] %s: dxActive=%d lost=%d accepted=%llu fallback=%llu diff=%llu/%llu",
                tag, res.dxActive ? 1 : 0, res.dxLost ? 1 : 0,
                static_cast<unsigned long long>(res.accepted),
                static_cast<unsigned long long>(res.fallback),
                static_cast<unsigned long long>(res.diff), static_cast<unsigned long long>(res.total));
    if (res.diff > 0u)
        std::printf(" firstDiff=(%u,%u) cpu=%s dx=%s", res.firstX, res.firstY,
                    PackedName(res.firstCpu), PackedName(res.firstDx));
    std::printf(" | cpuOnly=%u dxOnly=%u bothDiffColor=%llu bothSame=%llu snapMismatch=%llu",
                res.cpuOnly.count, res.dxOnly.count,
                static_cast<unsigned long long>(res.bothDiffColor),
                static_cast<unsigned long long>(res.bothSame),
                static_cast<unsigned long long>(res.snapMismatch));
    if (res.dxOnly.count > 0u)
        std::printf(" dxOnlyBbox=[%d,%d..%d,%d]", res.dxOnly.minX, res.dxOnly.minY, res.dxOnly.maxX, res.dxOnly.maxY);
    if (res.cpuOnly.count > 0u)
        std::printf(" cpuOnlyBbox=[%d,%d..%d,%d]", res.cpuOnly.minX, res.cpuOnly.minY, res.cpuOnly.maxX, res.cpuOnly.maxY);
    std::printf(" -> %s\n", res.diff == 0u ? "PASS" : "DIFF");
    std::fflush(stdout);
    return res;
}

// Case B：CT32 纹理三角（tme=1，简单 UV）。
GSPrimitiveBatch MakeTexturedBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_CT32;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

// Case C：T8 索引纹理 + CLUT（tme=1，psm=T8；CLUT 采样默认关时 DX11 回退 CPU）。
GSPrimitiveBatch MakeClutBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.tme = true;
    GSContext &gs = b.state.context;
    gs.tex0.tbp0 = 0u;
    gs.tex0.tbw = 4u;
    gs.tex0.psm = GS_PSM_T8;
    gs.tex0.tw = 4u;
    gs.tex0.th = 4u;
    gs.tex0.cbp = 0u;
    gs.tex0.cpsm = GS_PSM_CT32;
    gs.tex0.csm = 0u;
    gs.tex0.cld = 1u;
    gs.tex0.tcc = 0u;
    gs.tex0.tfx = 0u;
    b.state.texclut.cbw = 4u;
    b.state.texclut.cou = 0u;
    b.state.texclut.cov = 0u;
    gs.clamp = 0ull;
    for (uint32_t i = 0u; i < 3u; ++i)
    {
        b.vertices[i].u = static_cast<uint16_t>(64u * i);
        b.vertices[i].v = static_cast<uint16_t>(64u * i);
        b.vertices[i].s = static_cast<float>(i) / 3.0f;
        b.vertices[i].t = static_cast<float>(i) / 3.0f;
    }
    return b;
}

// Case D：ABE 混合（CS*As + Cd，alpha a=0,b=2,c=0,d=2 -> AdditiveSrcAlpha）。
GSPrimitiveBatch MakeAbeBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.prim.abe = true;
    b.state.context.alpha = (0u) | (2u << 2u) | (0u << 4u) | (2u << 6u);
    for (uint32_t i = 0u; i < 3u; ++i) b.vertices[i].a = 200u;
    return b;
}

// Case E：非零 xyoffset（12.4 定点，16 = 1.0 像素）。
GSPrimitiveBatch MakeOffsetBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.xyoffset.ofx = 16u;
    b.state.context.xyoffset.ofy = 16u;
    return b;
}

// Case F：Z 写测（zmask=0 禁写 Z；ATE/ZTE 仍开，深度只读测试）。
GSPrimitiveBatch MakeZWriteBatch() noexcept
{
    GSPrimitiveBatch b = MakeBaseTriangle();
    b.state.context.zbuf.zmask = false;
    return b;
}
} // namespace

int main()
{
    const CompareResult a = CompareCase("A_Solid", MakeBaseTriangle());
    const CompareResult b = CompareCase("B_Textured_CT32", MakeTexturedBatch());
    const CompareResult c = CompareCase("C_T8_CLUT", MakeClutBatch());
    const CompareResult d = CompareCase("D_ABE", MakeAbeBatch());
    const CompareResult e = CompareCase("E_xyOffset", MakeOffsetBatch());
    const CompareResult f = CompareCase("F_ZWrite", MakeZWriteBatch());

    const uint64_t gpuAccepted = a.accepted + b.accepted + c.accepted + d.accepted + e.accepted + f.accepted;
    const bool allPass = (a.diff == 0u) && (b.diff == 0u) && (c.diff == 0u) &&
                         (d.diff == 0u) && (e.diff == 0u) && (f.diff == 0u);

    std::printf("[dx11-compare] STATUS: %s gpuAccepted=%llu\n", allPass ? "PASS" : "DIFF",
                static_cast<unsigned long long>(gpuAccepted));
    std::fflush(stdout);
    if (gpuAccepted == 0u) return 3;   // R7-8：没有任何 GPU 放行，自检不能当通过证据
    return allPass ? 0 : 4;
}

----- END FILE -----


CPU 后端三角光栅现状（`gs_cpu_backend.cpp` 约 3513–3670 行，供对照 oracle）：
- 采样点：`py = y + 0.5f`、`px = x + 0.5f`（像素中心）；
- 重心：`w0/w1/w2` 由边方程在像素中心求出，`w2 = 1 - w0 - w1`；
- 边判定容差：`w0 < -kEdgeEpsilon || w1 < -kEdgeEpsilon || w2 < -kEdgeEpsilon` 才剔除（带 epsilon 内扩）；
- 行 span：先按三条边用 double 精度、margin=2.0 裁剪出 [spanX0,spanX1]，再逐像素重心复核。

DX11 现状（`gs_uav_ps.hlsl` psMain 138–153）：scissor 裁剪后取像素中心 `p = (px+0.5, py+0.5)`，重算 `w1/w2/w0`，`w0<0 || w1<0 || w2<0` 直接 discard（**无 epsilon 内扩**）；D3D11 硬件光栅按左上规则（top-left rule）发射片元，PS 内重心 discard 是第二道过滤。

## 要回答的问题（逐条给结论 + 代码）

1. **根因裁决**：这 253 残差属于哪一类——(a) D3D11 左上规则 vs PS2 GS 边覆盖口径差；(b) PS 重心采样点/容差与 CPU 光栅不一致；(c) bbox 口径（floor/ceil）差；(d) 二者叠加。结合 firstDiff=(138,102)、bbox=[114,102..138,138] 与顶点坐标，推演残差带落在哪条边（上边 v0→v1 y=100、左边 v0→v2、右边 v1→v2、下边 v2 附近），是边带还是重心内点。给出每条边的方程与像素中心落点复核。
2. **采样点对齐**：CPU 逐像素光栅采样点规则（像素中心）与 GPU 三角形插值对照点应在 PS 哪一段对齐；现有 PS pixel-center 重心与 CPU 3518/3556 是否一致，差异具体落在哪一行判定；是否需要显式 centroid 插值（本场景无 MSAA，说明 centroid 是否适用）。
3. **完整补丁**：HLSL（`gs_uav_ps.hlsl` / `gs_uav_common.hlsl`）与 C++（`gs_dx11_eval.cpp` 等，若 bbox 口径需要改）的函数级补丁，标明落点（文件、函数、插入/替换位置）；给完整函数体或完整替换片段，不用"其余省略"。新口径用门控开关 **`PS2X_DX11_EDGE_COVERAGE`**，**默认 0**：关时走现状代码路径，旧行为零改动；开时启用对齐后的边覆盖/重心口径。开关读取位置与 config 字段（若需新增，给出字段定义、env 名、默认值）。
4. **验证口径**：如何用 `dx11_compare_selfcheck` 复跑确认 A_Solid diff=0、cpuOnly=0、dxOnly=0、bothSame 对齐 CPU 覆盖数、snapMismatch=0；给开关 0/1 两次运行的预期日志与判定标准（哪些计数必须为 0，哪些必须相等）。
5. **风险防护**：口径改歪导致原本正确内点回退/错绘的防护措施；CPU 后端对照必须保留；不得引入游戏名/特定 VRAM 地址/特定图元序列/特定纹理尺寸的特化捷径。

## 交付格式

- 先给结论（定位到哪个失败点 / 裁决），再给代码；代码内关键行加中文注释说明原理。
- 给完整文件时逐文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏包住，语言标注 `cpp`/`h`/`hlsl`；给函数级补丁时标明落点，完整函数体/完整替换片段，不省略 include、成员声明、常量与注释。
- 每条补丁必须能对照现有接口签名落地；新配置项给字段定义与默认值/env 名；所有新行为默认关。
