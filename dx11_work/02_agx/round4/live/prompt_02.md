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


# Q2：glhw 正确性 / 性能逐项（七小问）

现状源码（逐字贴入，供对照与补丁落点）：


----- FILE: ps2xRuntime/include/runtime/gs/glhw/gs_gl_config.h -----
#pragma once

#include <cstdint>
#include <string>

enum class GSGlPathMode : uint8_t
{
    CpuFallback = 0,
    Auto = 1,
    Fbo33 = 2,
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store 与 GLSL 430
    Image43 = 3,
};

enum class GSGlFailTest : uint8_t
{
    None = 0,
    Context = 1,
    Shaders = 2,
    RuntimeLoss = 3,
};

struct GSGlConfig
{
    // 能力分级：GL 4.6→4.3 逐级尝试（向下兼容至 GL 3.3 Core 基线）；GLSL 430（可选）/ GLSL 330（基线）；无硬件渲染器回退 CPU
    GSGlPathMode requestedPath = GSGlPathMode::Fbo33;

    // 环形 VBO 总容量（MiB），解析时 clamp 到 [2, 16] 且向上取 2 的幂
    uint32_t ringBufferMiB = 4u;

    // 单批最大顶点数，解析时 clamp 到 [300, 65532] 且向下取 3 的倍数
    uint32_t maxBatchVertices = 12288u;

    // 双 PBO 异步显示矩形读回（默认 ON；置 0 退回同步读回用于排障对照）
    bool enablePboReadback = true;

    // [待实测 / 未验证路径，默认 OFF] 上一帧 PBO 围栏未就绪时直接复用旧帧避免等待
    bool pboNonBlocking = false;

    // [待实测 / 未验证路径，默认 OFF] 需 GL_ARB_buffer_storage；实测未证明正收益前不翻默认
    bool enablePersistentRing = false;

    // [待实测 / 未验证路径，默认 OFF] 需核实仓库内 GSCpuBackend 的 GSZbufReg::zmask 位极性后方可开启
    bool enableDepthTest = false;

    // 诊断开关默认 OFF；关闭时热路径仅做单次 bool 读 + 预测分支，不做字符串扫描
    bool enableDiagnostics = false;
    uint32_t diagnosticsIntervalFrames = 120u;

    // 故障注入探测钩子（PS2X_GL_FAIL_TEST=none|context|shaders|runtime_loss），默认关闭
    GSGlFailTest failTest = GSGlFailTest::None;

    // 可选外部 GLSL 覆盖目录（PS2X_GL_SHADER_DIR）；为空时使用内嵌着色器源码
    std::string shaderOverrideDir;
};

GSGlConfig LoadGSGlConfigFromEnv();
----- END FILE -----



----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_state.cpp -----
#include "gs_gl_state.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr GSGlEnum kGlCullFace = 0x0B44u;
constexpr GSGlEnum kGlFuncAdd = 0x8006u;
constexpr GSGlEnum kGlFuncReverseSubtract = 0x800Bu;
constexpr GSGlEnum kGlZero = 0u;
constexpr GSGlEnum kGlOne = 1u;
constexpr GSGlEnum kGlSrcAlpha = 0x0302u;
constexpr GSGlEnum kGlOneMinusSrcAlpha = 0x0303u;
constexpr GSGlEnum kGlConstantAlpha = 0x8003u;
constexpr GSGlEnum kGlOneMinusConstantAlpha = 0x8004u;

uint32_t PackRgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) noexcept
{
    return static_cast<uint32_t>(r) |
           (static_cast<uint32_t>(g) << 8u) |
           (static_cast<uint32_t>(b) << 16u) |
           (static_cast<uint32_t>(a) << 24u);
}

bool MapFrameMaskToColorMask(uint32_t fbmsk, uint8_t psm, uint8_t &outMaskBits) noexcept
{
    if (fbmsk == 0u)
    {
        outMaskBits = (psm == GS_PSM_CT24) ? 0x07u : 0x0Fu;
        return true;
    }
    if (psm == GS_PSM_CT32 || psm == GS_PSM_CT24)
    {
        const uint32_t rMask = fbmsk & 0x000000FFu;
        const uint32_t gMask = (fbmsk >> 8u) & 0x000000FFu;
        const uint32_t bMask = (fbmsk >> 16u) & 0x000000FFu;
        const uint32_t aMask = (fbmsk >> 24u) & 0x000000FFu;

        // 仅允许按整通道全开(0x00)或全禁(0xFF)映射到 glColorMask；部分位掩码回退 CPU
        const bool rClean = (rMask == 0x00u || rMask == 0xFFu);
        const bool gClean = (gMask == 0x00u || gMask == 0xFFu);
        const bool bClean = (bMask == 0x00u || bMask == 0xFFu);
        const bool aClean = (psm == GS_PSM_CT24) || (aMask == 0x00u || aMask == 0xFFu);
        if (!rClean || !gClean || !bClean || !aClean)
        {
            return false;
        }
        outMaskBits = 0u;
        if (rMask == 0x00u)
        {
            outMaskBits |= 0x01u;
        }
        if (gMask == 0x00u)
        {
            outMaskBits |= 0x02u;
        }
        if (bMask == 0x00u)
        {
            outMaskBits |= 0x04u;
        }
        if (psm == GS_PSM_CT32 && aMask == 0x00u)
        {
            outMaskBits |= 0x08u;
        }
        return true;
    }
    return false;
}

GSGlVertex BuildVertex(const GSVertex &src, const GSDrawState &state, const GSVertex &flatColorSrc) noexcept
{
    GSGlVertex v{};
    v.x = src.x;
    v.y = src.y;
    v.z = static_cast<float>(src.z);
    v.q = state.prim.fst ? 1.0f : src.q;

    if (state.prim.fst)
    {
        // FST=1: 12.4 定点 UV 像素坐标
        v.s = static_cast<float>(src.u) * (1.0f / 16.0f);
        v.t = static_cast<float>(src.v) * (1.0f / 16.0f);
    }
    else
    {
        v.s = src.s;
        v.t = src.t;
    }

    const GSVertex &c = state.prim.iip ? src : flatColorSrc;
    v.rgba = PackRgba8(c.r, c.g, c.b, c.a);
    v.fogAndFlags = static_cast<uint32_t>(src.fog);
    v.uvScaleX = static_cast<float>(std::max<uint16_t>(1u, state.textureWidth));
    v.uvScaleY = static_cast<float>(std::max<uint16_t>(1u, state.textureHeight));
    return v;
}
} // namespace

GSGlDecodedTest DecodeGsTestReg(uint64_t test) noexcept
{
    GSGlDecodedTest d{};
    d.ate = (test & 0x1ull) != 0ull;
    d.atst = static_cast<uint8_t>((test >> 1u) & 0x7ull);
    d.aref = static_cast<uint8_t>((test >> 4u) & 0xFFull);
    d.afail = static_cast<uint8_t>((test >> 12u) & 0x3ull);
    d.date = ((test >> 14u) & 0x1ull) != 0ull;
    d.datm = ((test >> 15u) & 0x1ull) != 0ull;
    d.zte = ((test >> 16u) & 0x1ull) != 0ull;
    d.ztst = static_cast<uint8_t>((test >> 17u) & 0x3ull);
    return d;
}

GSGlDecodedAlpha DecodeGsAlphaReg(uint64_t alpha) noexcept
{
    GSGlDecodedAlpha d{};
    d.a = static_cast<uint8_t>(alpha & 0x3ull);
    d.b = static_cast<uint8_t>((alpha >> 2u) & 0x3ull);
    d.c = static_cast<uint8_t>((alpha >> 4u) & 0x3ull);
    d.d = static_cast<uint8_t>((alpha >> 6u) & 0x3ull);
    d.fix = static_cast<uint8_t>((alpha >> 32u) & 0xFFull);
    return d;
}

GSGlDecodedClamp DecodeGsClampReg(uint64_t clamp) noexcept
{
    GSGlDecodedClamp d{};
    d.wms = static_cast<uint8_t>(clamp & 0x3ull);
    d.wmt = static_cast<uint8_t>((clamp >> 2u) & 0x3ull);
    d.minu = static_cast<uint16_t>((clamp >> 4u) & 0x3FFull);
    d.maxu = static_cast<uint16_t>((clamp >> 14u) & 0x3FFull);
    d.minv = static_cast<uint16_t>((clamp >> 24u) & 0x3FFull);
    d.maxv = static_cast<uint16_t>((clamp >> 34u) & 0x3FFull);
    return d;
}

GSGlBlendMapping MapGsAlphaBlend(bool abe, const GSGlDecodedAlpha &alpha) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // PS2 混合公式：Cout = ((A - B) * C) >> 7 + D，其中 0=Cs, 1=Cd, 2=0；C 中 0=As, 1=Ad, 2=FIX
    // 仅放行可与 GL 硬件混合精确等价的组合，其余全部标记 Unsupported 保序回退 CPU
    const float fixNorm = std::clamp(static_cast<float>(alpha.fix) / 128.0f, 0.0f, 1.0f);

    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
    {
        // (Cs - Cd) * As + Cd
        m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOneMinusSrcAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cs * As + Cd
        m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 1u && alpha.c == 2u && alpha.d == 1u)
    {
        // (Cs - Cd) * FIX + Cd
        m.kind = GSGlAlphaKind::FixAlphaBlend;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOneMinusConstantAlpha;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
    {
        // Cs * FIX + Cd
        m.kind = GSGlAlphaKind::AdditiveFixAlpha;
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlConstantAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        m.constAlpha = fixNorm;
        return m;
    }
    if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
    {
        // Cd - Cs * As
        m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
        m.eqRgb = kGlFuncReverseSubtract;
        m.eqAlpha = kGlFuncAdd;
        m.srcRgb = kGlSrcAlpha;
        m.dstRgb = kGlOne;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        return m;
    }

    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

bool GSGlBatchKey::operator==(const GSGlBatchKey &o) const noexcept
{
    return fbp == o.fbp && fbw == o.fbw && fpsm == o.fpsm && fbmsk == o.fbmsk &&
           scissorX0 == o.scissorX0 && scissorY0 == o.scissorY0 &&
           scissorX1 == o.scissorX1 && scissorY1 == o.scissorY1 &&
           xyOffX == o.xyOffX && xyOffY == o.xyOffY &&
           fba == o.fba && scanmsk == o.scanmsk &&
           zbp == o.zbp && zpsm == o.zpsm && zte == o.zte && ztst == o.ztst && zmask == o.zmask &&
           ate == o.ate && atst == o.atst && aref == o.aref && afail == o.afail &&
           date == o.date && datm == o.datm && pabe == o.pabe &&
           abe == o.abe && alphaKind == o.alphaKind &&
           csel == o.csel && bsel == o.bsel && asel == o.asel && dsel == o.dsel && alphaFix == o.alphaFix &&
           fge == o.fge && fogR == o.fogR && fogG == o.fogG && fogB == o.fogB &&
           colclamp == o.colclamp && dthe == o.dthe && dimx == o.dimx &&
           iip == o.iip && tme == o.tme && fst == o.fst && aa1 == o.aa1 && linearFilter == o.linearFilter &&
           tbp0 == o.tbp0 && tbw == o.tbw && tpsm == o.tpsm && tw == o.tw && th == o.th &&
           tcc == o.tcc && tfx == o.tfx && cbp == o.cbp && cpsm == o.cpsm && csm == o.csm && csa == o.csa &&
           clamp == o.clamp && ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem &&
           clutSlot == o.clutSlot && clutEpoch == o.clutEpoch && texCacheEpoch == o.texCacheEpoch;
}

bool GSGlBatchQueue::CanAppend(const GSGlEvalResult &eval, GSGlWriteMode writeMode) const noexcept
{
    if (!active)
    {
        return true;
    }
    if (key != eval.key)
    {
        return false;
    }
    if (vertices.size() + eval.expandedVertCount > maxVertices)
    {
        return false;
    }
    // 第 E.3：FboBlit 硬件光栅路径由 ROP/Early-Z 保序，不因 bbox 重叠拆批；
    // 仅 ImageStore 软路径保留页冲突拆批。
    if (writeMode == GSGlWriteMode::ImageStore && touchedPages.Intersects(eval.targetPages))
    {
        return false;
    }
    return true;
}

void GSGlBatchQueue::Append(const GSGlEvalResult &eval)
{
    if (!active)
    {
        active = true;
        key = eval.key;
        blend = eval.blend;
        colorMaskBits = eval.colorMaskBits;
        batchBbox = eval.clippedBbox;
        touchedPages = eval.targetPages;
        primCount = 0u;
    }
    else
    {
        batchBbox.Expand(eval.clippedBbox);
        touchedPages.UnionWith(eval.targetPages);
    }

    for (uint32_t i = 0u; i < eval.expandedVertCount; ++i)
    {
        vertices.push_back(eval.expandedVerts[i]);
    }
    ++primCount;
}

GSGlEvalResult EvaluateGlBatch(const GSPrimitiveBatch &batch,
                               const GSGlConfig &config,
                               uint8_t activeClutSlot,
                               uint64_t clutEpoch,
                               uint64_t texCacheEpoch) noexcept
{
    GSGlEvalResult res{};
    const GSDrawState &st = batch.state;
    const GSContext &ctx = st.context;
    // 准入收窄后仅 TRIANGLE 3 顶点可达；sprite/strip/fan 分支保留为不可达兜底，
    // 此处恢复变量声明以兼容既有展开/bbox 代码路径。
    const bool isSprite = (st.prim.type == GS_PRIM_SPRITE);

    // 1) 图元类型与顶点数校验
    // agx round5 复核（P0-1）：strip/fan/sprite 的几何展开与桥接尚未逐真机验证，
    // 在展开确认前准入只放行单一 TRIANGLE 3 顶点；其余图元一律保序回退 CPU。
    const bool isTri = (st.prim.type == GS_PRIM_TRIANGLE);
    if (!isTri)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedPrimType;
        return res;
    }
    if (batch.vertexCount != 3u)
    {
        res.rejectReason = GSGlRejectReason::InvalidVertexCount;
        return res;
    }
    // round3 A2：xyoffset 在变换层扣减（减号，12.4 定点 -> 像素 = 原始位域/16），
    // 与 GSCpuBackend::DrawTriangle 同一口径；不再因非零 xyoffset 一律回退 CPU。
    const float ofxPx = static_cast<float>(ctx.xyoffset.ofx >> 4);
    const float ofyPx = static_cast<float>(ctx.xyoffset.ofy >> 4);

    // 2) 帧缓冲格式与 fbmsk 校验
    if (ctx.frame.psm != GS_PSM_CT32 && ctx.frame.psm != GS_PSM_CT24)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFramePsm;
        return res;
    }
    if (!MapFrameMaskToColorMask(ctx.frame.fbmsk, ctx.frame.psm, res.colorMaskBits))
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFrameMask;
        return res;
    }

    // 3) 特殊光栅特性保守检查（未证明安全一律保序回退 CPU）
    if (st.scanmsk != 0ull || st.dthe != 0ull || st.pabe || ctx.fba != 0ull || st.prim.aa1)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedFogOrDitherOrScanmsk;
        return res;
    }

    // 4) TEST 寄存器（ATE / DATE / ZTE / ZTST / ZMSK）检查
    const GSGlDecodedTest test = DecodeGsTestReg(ctx.test);
    if (test.date)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDestAlphaTest;
        return res;
    }
    // ATE 仅放行 afail==0（KEEP，等价片元 discard）；FB_ONLY/ZB_ONLY/RGB_ONLY 保序回退
    if (test.ate && test.afail != 0u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaTest;
        return res;
    }
    // 遵守 E.13 / E.14：未核实 GSCpuBackend 的 GSZbufReg::zmask 位极性前，enableDepthTest 默认 OFF；
    // 禁止 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
    if (!config.enableDepthTest)
    {
        // 仅允许 ZTEST=ALWAYS(1) 且不依赖真实深度写入的状态通过（具体 zmask 极性待核实，保守要求 zmask==true 对齐现仓库 dx11_eval）
        if (!ctx.zbuf.zmask || (test.zte && test.ztst != 1u))
        {
            res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
            return res;
        }
    }
    else if (test.zte && test.ztst > 3u)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedDepthConfig;
        return res;
    }

    // 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }

    // 6) 纹理配置检查
    if (st.prim.tme)
    {
        const uint8_t psm = ctx.tex0.psm;
        const bool psmOk = (psm == GS_PSM_CT32 || psm == GS_PSM_CT24 ||
                            psm == GS_PSM_CT16 || psm == GS_PSM_CT16S ||
                            psm == GS_PSM_T8 || psm == GS_PSM_T4 ||
                            psm == GS_PSM_T8H || psm == GS_PSM_T4HL || psm == GS_PSM_T4HH);
        if (!psmOk)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTexturePsm;
            return res;
        }
        const GSGlDecodedClamp clamp = DecodeGsClampReg(ctx.clamp);
        // 一期放行 REPEAT(0) / CLAMP(1)，REGION_CLAMP(2) / REGION_REPEAT(3) 保序回退
        if (clamp.wms > 1u || clamp.wmt > 1u)
        {
            res.rejectReason = GSGlRejectReason::UnsupportedTextureClampOrFilter;
            return res;
        }
    }

    // 7) 计算屏幕 bbox 并按 GSScissorReg 掩码精确裁剪/剔除
    const uint32_t vCount = isSprite ? 2u : 3u;
    // A2：bbox 在 xyoffset 扣减后的屏幕坐标系中计算（与 CPU 后端一致），再按 scissor 掩码。
    float minX = batch.vertices[0].x - ofxPx;
    float maxX = batch.vertices[0].x - ofxPx;
    float minY = batch.vertices[0].y - ofyPx;
    float maxY = batch.vertices[0].y - ofyPx;
    for (uint32_t i = 1u; i < vCount; ++i)
    {
        minX = std::min(minX, batch.vertices[i].x - ofxPx);
        maxX = std::max(maxX, batch.vertices[i].x - ofxPx);
        minY = std::min(minY, batch.vertices[i].y - ofyPx);
        maxY = std::max(maxY, batch.vertices[i].y - ofyPx);
    }

    const int32_t scX0 = static_cast<int32_t>(ctx.scissor.x0);
    const int32_t scY0 = static_cast<int32_t>(ctx.scissor.y0);
    const int32_t scX1 = static_cast<int32_t>(ctx.scissor.x1) + 1;
    const int32_t scY1 = static_cast<int32_t>(ctx.scissor.y1) + 1;

    const int32_t bx0 = std::max(scX0, static_cast<int32_t>(std::floor(minX)));
    const int32_t by0 = std::max(scY0, static_cast<int32_t>(std::floor(minY)));
    const int32_t bx1 = std::min(scX1, static_cast<int32_t>(std::ceil(maxX)));
    const int32_t by1 = std::min(scY1, static_cast<int32_t>(std::ceil(maxY)));

    if (bx1 <= bx0 || by1 <= by0 || bx1 <= 0 || by1 <= 0)
    {
        res.rejectReason = GSGlRejectReason::CulledByScissor;
        return res;
    }

    res.clippedBbox.x0 = static_cast<uint32_t>(std::max(0, bx0));
    res.clippedBbox.y0 = static_cast<uint32_t>(std::max(0, by0));
    res.clippedBbox.x1 = static_cast<uint32_t>(bx1);
    res.clippedBbox.y1 = static_cast<uint32_t>(by1);

    res.targetPages = ComputeGsPagesForRect(ctx.frame.fbp * 32u,
                                            std::max(1u, ctx.frame.fbw),
                                            ctx.frame.psm,
                                            res.clippedBbox.x0,
                                            res.clippedBbox.y0,
                                            res.clippedBbox.x1,
                                            res.clippedBbox.y1);

    // 8) 填充完整状态键
    GSGlBatchKey &k = res.key;
    k.fbp = ctx.frame.fbp;
    k.fbw = std::max(1u, ctx.frame.fbw);
    k.fpsm = ctx.frame.psm;
    k.fbmsk = ctx.frame.fbmsk;
    k.scissorX0 = ctx.scissor.x0;
    k.scissorY0 = ctx.scissor.y0;
    k.scissorX1 = ctx.scissor.x1;
    k.scissorY1 = ctx.scissor.y1;
    k.xyOffX = ctx.xyoffset.ofx;
    k.xyOffY = ctx.xyoffset.ofy;
    k.fba = ctx.fba;
    k.scanmsk = st.scanmsk;

    k.zbp = ctx.zbuf.zbp;
    k.zpsm = ctx.zbuf.psm;
    k.zte = test.zte ? 1u : 0u;
    k.ztst = test.ztst;
    k.zmask = ctx.zbuf.zmask ? 1u : 0u;

    k.ate = test.ate ? 1u : 0u;
    k.atst = test.atst;
    k.aref = test.aref;
    k.afail = test.afail;
    k.date = test.date ? 1u : 0u;
    k.datm = test.datm ? 1u : 0u;
    k.pabe = st.pabe ? 1u : 0u;

    k.abe = st.prim.abe ? 1u : 0u;
    k.alphaKind = res.blend.kind;
    k.csel = alpha.a;
    k.bsel = alpha.b;
    k.asel = alpha.c;
    k.dsel = alpha.d;
    k.alphaFix = alpha.fix;
    k.fge = st.prim.fge ? 1u : 0u;
    k.fogR = st.fogR;
    k.fogG = st.fogG;
    k.fogB = st.fogB;
    k.colclamp = st.colclamp;
    k.dthe = st.dthe;
    k.dimx = st.dimx;

    k.iip = st.prim.iip ? 1u : 0u;
    k.tme = st.prim.tme ? 1u : 0u;
    k.fst = st.prim.fst ? 1u : 0u;
    k.aa1 = st.prim.aa1 ? 1u : 0u;
    k.linearFilter = st.linearFilter ? 1u : 0u;

    if (st.prim.tme)
    {
        k.tbp0 = ctx.tex0.tbp0;
        k.tbw = ctx.tex0.tbw;
        k.tpsm = ctx.tex0.psm;
        k.tw = ctx.tex0.tw;
        k.th = ctx.tex0.th;
        k.tcc = ctx.tex0.tcc;
        k.tfx = ctx.tex0.tfx;
        k.cbp = ctx.tex0.cbp;
        k.cpsm = ctx.tex0.cpsm;
        k.csm = ctx.tex0.csm;
        k.csa = ctx.tex0.csa;
        k.clamp = ctx.clamp;
        k.ta0 = st.texa.ta0;
        k.ta1 = st.texa.ta1;
        k.aem = st.texa.aem ? 1u : 0u;
        k.clutSlot = activeClutSlot;
        k.clutEpoch = clutEpoch;
        k.texCacheEpoch = texCacheEpoch;
    }

    // 9) 展开为三角形顶点（Sprite 2 顶点 -> 2 三角形 6 顶点；三角形 -> 3 顶点）
    if (isSprite)
    {
        const GSVertex &v0 = batch.vertices[0];
        const GSVertex &v1 = batch.vertices[1];
        const GSVertex &prov = v1; // PS2 Sprite 颜色与 Z 取末顶点

        GSGlVertex tl = BuildVertex(v0, st, prov);
        GSGlVertex br = BuildVertex(v1, st, prov);
        tl.z = br.z;
        tl.rgba = br.rgba;

        GSGlVertex tr = tl;
        tr.x = br.x;
        tr.s = br.s;

        GSGlVertex bl = tl;
        bl.y = br.y;
        bl.t = br.t;

        res.expandedVerts[0] = tl;
        res.expandedVerts[1] = tr;
        res.expandedVerts[2] = br;
        res.expandedVerts[3] = tl;
        res.expandedVerts[4] = br;
        res.expandedVerts[5] = bl;
        res.expandedVertCount = 6u;
    }
    else
    {
        const GSVertex &prov = batch.vertices[2];
        res.expandedVerts[0] = BuildVertex(batch.vertices[0], st, prov);
        res.expandedVerts[1] = BuildVertex(batch.vertices[1], st, prov);
        res.expandedVerts[2] = BuildVertex(batch.vertices[2], st, prov);
        res.expandedVertCount = 3u;
    }

    res.accepted = true;
    res.rejectReason = GSGlRejectReason::None;
    return res;
}

// -----------------------------------------------------------------------------
// GSGlStateTracker（仅参数级去重）
// -----------------------------------------------------------------------------
void GSGlStateTracker::InvalidateAll() noexcept
{
    programValid_ = false;
    vaoValid_ = false;
    arrayBufValid_ = false;
    viewportValid_ = false;
    scissorValid_ = false;
    cullDisabledKnown_ = false;
    colorMaskValid_ = false;
    blendValid_ = false;
    depthDisabledKnown_ = false;
}

void GSGlStateTracker::UseProgram(const GSGlProcs &gl, GSGlUint program) noexcept
{
    if (!programValid_ || program_ != program)
    {
        gl.UseProgram(program);
        program_ = program;
        programValid_ = true;
    }
}

void GSGlStateTracker::BindVao(const GSGlProcs &gl, GSGlUint vao) noexcept
{
    if (!vaoValid_ || vao_ != vao)
    {
        gl.BindVertexArray(vao);
        vao_ = vao;
        vaoValid_ = true;
    }
}

void GSGlStateTracker::BindArrayBuffer(const GSGlProcs &gl, GSGlUint vbo) noexcept
{
    if (!arrayBufValid_ || arrayBuf_ != vbo)
    {
        gl.BindBuffer(gs_gl_const::kArrayBuffer, vbo);
        arrayBuf_ = vbo;
        arrayBufValid_ = true;
    }
}

void GSGlStateTracker::SetViewport(const GSGlProcs &gl, GSGlInt x, GSGlInt y, GSGlSizei w, GSGlSizei h) noexcept
{
    if (!viewportValid_ || vpX_ != x || vpY_ != y || vpW_ != w || vpH_ != h)
    {
        gl.Viewport(x, y, w, h);
        vpX_ = x;
        vpY_ = y;
        vpW_ = w;
        vpH_ = h;
        viewportValid_ = true;
    }
}

void GSGlStateTracker::SetScissor(const GSGlProcs &gl,
                                  bool enable,
                                  GSGlInt x,
                                  GSGlInt y,
                                  GSGlSizei w,
                                  GSGlSizei h) noexcept
{
    if (!scissorValid_ || scissorEnabled_ != enable)
    {
        if (enable)
        {
            gl.Enable(gs_gl_const::kScissorTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kScissorTest);
        }
        scissorEnabled_ = enable;
    }
    if (enable && (!scissorValid_ || scX_ != x || scY_ != y || scW_ != w || scH_ != h))
    {
        gl.Scissor(x, y, w, h);
        scX_ = x;
        scY_ = y;
        scW_ = w;
        scH_ = h;
    }
    scissorValid_ = true;
}

void GSGlStateTracker::SetCullDisabled(const GSGlProcs &gl) noexcept
{
    if (!cullDisabledKnown_)
    {
        gl.Disable(kGlCullFace);
        cullDisabledKnown_ = true;
    }
}

void GSGlStateTracker::SetColorMask(const GSGlProcs &gl, uint8_t maskBits) noexcept
{
    if (!colorMaskValid_ || colorMaskBits_ != maskBits)
    {
        gl.ColorMask((maskBits & 0x01u) ? 1u : 0u,
                     (maskBits & 0x02u) ? 1u : 0u,
                     (maskBits & 0x04u) ? 1u : 0u,
                     (maskBits & 0x08u) ? 1u : 0u);
        colorMaskBits_ = maskBits;
        colorMaskValid_ = true;
    }
}

void GSGlStateTracker::SetBlend(const GSGlProcs &gl, const GSGlBlendMapping &blend) noexcept
{
    const bool wantEnable = (blend.kind != GSGlAlphaKind::Disabled && blend.kind != GSGlAlphaKind::Unsupported);
    if (!blendValid_ || blendEnabled_ != wantEnable)
    {
        if (wantEnable)
        {
            gl.Enable(gs_gl_const::kBlend);
        }
        else
        {
            gl.Disable(gs_gl_const::kBlend);
        }
        blendEnabled_ = wantEnable;
    }

    if (wantEnable)
    {
        if (!blendValid_ || eqRgb_ != blend.eqRgb || eqAlpha_ != blend.eqAlpha)
        {
            gl.BlendEquationSeparate(blend.eqRgb, blend.eqAlpha);
            eqRgb_ = blend.eqRgb;
            eqAlpha_ = blend.eqAlpha;
        }
        if (!blendValid_ || srcRgb_ != blend.srcRgb || dstRgb_ != blend.dstRgb ||
            srcAlpha_ != blend.srcAlpha || dstAlpha_ != blend.dstAlpha)
        {
            gl.BlendFuncSeparate(blend.srcRgb, blend.dstRgb, blend.srcAlpha, blend.dstAlpha);
            srcRgb_ = blend.srcRgb;
            dstRgb_ = blend.dstRgb;
            srcAlpha_ = blend.srcAlpha;
            dstAlpha_ = blend.dstAlpha;
        }
        if (!blendValid_ || constAlpha_ != blend.constAlpha)
        {
            gl.BlendColor(0.0f, 0.0f, 0.0f, blend.constAlpha);
            constAlpha_ = blend.constAlpha;
        }
    }
    blendValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    if (!depthDisabledKnown_)
    {
        gl.Disable(gs_gl_const::kDepthTest);
        gl.DepthMask(0u);
        depthDisabledKnown_ = true;
    }
}
----- END FILE -----



----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_shaders.cpp -----
#include "gs_gl_shaders.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace
{
constexpr GSGlEnum kGlMaxDualSourceDrawBuffers = 0x88FCu;

// -----------------------------------------------------------------------------
// 内嵌顶点着色器（GLSL 430 / 330 共用主体，由前缀决定 #version）
// 约定：
// 1) FBO 坐标系不翻转 Y，行 0 直接对应 PS2 顶行，避免 ReadPixels 逐行翻转开销。
// 2) 透视校正（FST=0）：令 wClip = 1 / q，gl_Position = vec4(ndc * wClip, wClip)，
//    平滑插值 v_uv = s/q, t/q 时由硬件自动还原 (sum(lambda*s) / sum(lambda*q))，
//    彻底避免丢弃 invW(Q) 导致的透视畸变。
// 3) 深度插值采用 double-single 拆分为 (zHi, zLo) 适配无 fp64 的 Gen7.5 管线（对照 R2-75），
//    禁止在 DepthEnable=TRUE 时用常数 z=0 冒充深度测试。
// -----------------------------------------------------------------------------
const char *kVertexShaderBody = R"GLSL(
layout(location = 0) in vec4 a_pos;      // x, y, z, q
layout(location = 1) in vec2 a_st;       // s, t (FST=0) 或 pixel u, v (FST=1)
layout(location = 2) in uvec2 a_colFog;  // x=packed RGBA8, y=fog(0..255)
layout(location = 3) in vec2 a_uvScale;  // textureWidth, textureHeight

uniform vec2 u_rtSize;
uniform vec2 u_xyOffset;
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind, w=filterLinear
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

out vec2 v_uv;
out vec4 v_color;
out float v_fog;
out vec2 v_zDS; // double-single: x=high, y=low

void main()
{
    vec2 pxPos = a_pos.xy - u_xyOffset;
    vec2 safeRt = max(u_rtSize, vec2(1.0, 1.0));
    vec2 ndcXY = (pxPos / safeRt) * 2.0 - 1.0;

    // Double-single 拆分深度，保留高位与低位残差
    float zHi = floor(a_pos.z * (1.0 / 256.0)) * 256.0;
    float zLo = a_pos.z - zHi;
    v_zDS = vec2(zHi, zLo);

    float zNorm = clamp((zHi + zLo) * u_fogAndZ.w, 0.0, 1.0);
    float ndcZ = zNorm * 2.0 - 1.0;

    float wClip = 1.0;
    if (u_texFlags.x == 0u)
    {
        // FST=0: STQ 透视校正
        float qVal = a_pos.w;
        if (abs(qVal) > 1.0e-6)
        {
            wClip = 1.0 / qVal;
            v_uv = a_st / qVal;
        }
        else
        {
            wClip = 1.0;
            v_uv = a_st;
        }
    }
    else
    {
        // FST=1: 像素 UV 坐标归一化到 [0, 1]
        vec2 safeTex = max(a_uvScale, vec2(1.0, 1.0));
        v_uv = a_st / safeTex;
    }

    gl_Position = vec4(ndcXY * wClip, ndcZ * wClip, wClip);

    uint cPacked = a_colFog.x;
    v_color = vec4(
        float(cPacked & 0xFFu),
        float((cPacked >> 8u) & 0xFFu),
        float((cPacked >> 16u) & 0xFFu),
        float((cPacked >> 24u) & 0xFFu)
    ) * (1.0 / 255.0);

    v_fog = float(a_colFog.y & 0xFFu) * (1.0 / 255.0);
}
)GLSL";

// -----------------------------------------------------------------------------
// 内嵌片元着色器公共采样/测试/TFX 函数（避免使用 linear/pass/sample/filter 等保留字）
// -----------------------------------------------------------------------------
const char *kFragmentCommonHelpers = R"GLSL(
uniform uvec4 u_texFlags; // x=fst, y=tme, z=texPathKind(0=Direct,1=Paletted,2=Rt,3=Reinterpret), w=filterLinear
uniform uvec4 u_texFunc;  // x=tfx, y=tcc, z=wms, w=wmt
uniform uvec4 u_alphaTest;// x=ate, y=atst, z=aref, w=afail
uniform uvec4 u_miscFlags;// x=fge, y=colclamp, z=enableDepth, w=alphaScale2x
uniform vec4 u_fogAndZ;   // xyz=fogColor, w=zScale

uniform sampler2D u_tex0;
uniform sampler2D u_clutTex;

in vec2 v_uv;
in vec4 v_color;
in float v_fog;
in vec2 v_zDS;

vec2 ApplyWrapMode(vec2 uvCoord, uint wmsMode, uint wmtMode)
{
    float uWrapped = (wmsMode == 0u) ? fract(uvCoord.x) : clamp(uvCoord.x, 0.0, 1.0);
    float vWrapped = (wmtMode == 0u) ? fract(uvCoord.y) : clamp(uvCoord.y, 0.0, 1.0);
    return vec2(uWrapped, vWrapped);
}

vec4 FetchPalettedTexel(ivec2 texDim, ivec2 coord)
{
    ivec2 clampedCoord = clamp(coord, ivec2(0, 0), texDim - ivec2(1, 1));
    float idxNorm = texelFetch(u_tex0, clampedCoord, 0).r;
    int clutIdx = int(clamp(floor(idxNorm * 255.0 + 0.5), 0.0, 255.0));
    return texelFetch(u_clutTex, ivec2(clutIdx, 0), 0);
}

vec4 SampleGsTexture(vec2 rawUv)
{
    vec2 wrappedUv = ApplyWrapMode(rawUv, u_texFunc.z, u_texFunc.w);
    ivec2 texDim = max(textureSize(u_tex0, 0), ivec2(1, 1));

    if (u_texFlags.z == 1u)
    {
        // 调色板路径：t0 存 R8 索引，t1 存 256x1 RGBA8 CLUT
        vec2 texelPos = wrappedUv * vec2(texDim) - vec2(0.5, 0.5);
        if (u_texFlags.w == 0u)
        {
            ivec2 nearestCoord = ivec2(floor(wrappedUv * vec2(texDim)));
            return FetchPalettedTexel(texDim, nearestCoord);
        }
        ivec2 p0 = ivec2(floor(texelPos));
        vec2 fracPart = fract(texelPos);
        vec4 c00 = FetchPalettedTexel(texDim, p0);
        vec4 c10 = FetchPalettedTexel(texDim, p0 + ivec2(1, 0));
        vec4 c01 = FetchPalettedTexel(texDim, p0 + ivec2(0, 1));
        vec4 c11 = FetchPalettedTexel(texDim, p0 + ivec2(1, 1));
        vec4 topRow = mix(c00, c10, fracPart.x);
        vec4 botRow = mix(c01, c11, fracPart.x);
        return mix(topRow, botRow, fracPart.y);
    }

    // DirectColor(0) / RenderTargetSample(2) / Reinterpret(3)
    if (u_texFlags.w == 0u)
    {
        ivec2 nearestCoord = clamp(ivec2(floor(wrappedUv * vec2(texDim))), ivec2(0, 0), texDim - ivec2(1, 1));
        return texelFetch(u_tex0, nearestCoord, 0);
    }
    return texture(u_tex0, wrappedUv);
}

vec4 ApplyTextureFunction(vec4 vertCol, vec4 texCol)
{
    uint tfxMode = u_texFunc.x;
    uint tccMode = u_texFunc.y;
    vec3 outRgb = vertCol.rgb;
    float outA = vertCol.a;

    if (tfxMode == 0u)
    {
        // MODULATE (PS2 2x 调制: 0x80 == 1.0)
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0);
        outA = (tccMode != 0u) ? (vertCol.a * texCol.a * (255.0 / 128.0)) : vertCol.a;
    }
    else if (tfxMode == 1u)
    {
        // DECAL
        outRgb = texCol.rgb;
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    else if (tfxMode == 2u)
    {
        // HIGHLIGHT
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? (vertCol.a + texCol.a) : vertCol.a;
    }
    else
    {
        // HIGHLIGHT2
        outRgb = vertCol.rgb * texCol.rgb * (255.0 / 128.0) + vec3(vertCol.a);
        outA = (tccMode != 0u) ? texCol.a : vertCol.a;
    }
    return vec4(outRgb, clamp(outA, 0.0, 1.0));
}

bool EvaluateAlphaTest(float alphaNorm)
{
    if (u_alphaTest.x == 0u)
    {
        return true;
    }
    uint aByte = uint(clamp(floor(alphaNorm * 255.0 + 0.5), 0.0, 255.0));
    uint atstMode = u_alphaTest.y;
    uint arefVal = u_alphaTest.z;

    if (atstMode == 0u) return false;
    if (atstMode == 1u) return true;
    if (atstMode == 2u) return aByte < arefVal;
    if (atstMode == 3u) return aByte <= arefVal;
    if (atstMode == 4u) return aByte == arefVal;
    if (atstMode == 5u) return aByte >= arefVal;
    if (atstMode == 6u) return aByte > arefVal;
    return aByte != arefVal;
}

vec4 ShadeGsFragment(out bool shouldDiscard)
{
    shouldDiscard = false;
    vec4 shaded = v_color;

    if (u_texFlags.y != 0u)
    {
        vec4 texCol = SampleGsTexture(v_uv);
        shaded = ApplyTextureFunction(v_color, texCol);
    }

    if (u_miscFlags.x != 0u)
    {
        // FOG: mix(fogColor, rgb, fogFactor)
        shaded.rgb = mix(u_fogAndZ.xyz, shaded.rgb, v_fog);
    }

    if (u_miscFlags.y != 0u)
    {
        shaded.rgb = clamp(shaded.rgb, 0.0, 1.0);
    }
    else
    {
        shaded.rgb = fract(shaded.rgb);
    }

    bool alphaOk = EvaluateAlphaTest(shaded.a);
    if (!alphaOk)
    {
        // AFAIL=0 (KEEP): 丢弃片元；ATE=1, ATST=0, AFAIL=1 (FB_ONLY) 由宿主设深度写掩码 ZERO 并放行颜色
        if (u_alphaTest.w == 0u)
        {
            shouldDiscard = true;
            return vec4(0.0);
        }
    }

    if (u_miscFlags.w != 0u)
    {
        // 对齐 PS2 0x80==1.0 混合倍率到 GL GL_SRC_ALPHA (0xFF==1.0)
        shaded.a = clamp(shaded.a * (255.0 / 128.0), 0.0, 1.0);
    }
    return shaded;
}
)GLSL";

// -----------------------------------------------------------------------------
// FBO+blit 路径片元着色器主体（GLSL 430 / 330 均有效）
// -----------------------------------------------------------------------------
const char *kFragmentFboMain = R"GLSL(
layout(location = 0) out vec4 o_color;

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }
    if (u_miscFlags.z != 0u)
    {
        gl_FragDepth = clamp((v_zDS.x + v_zDS.y) * u_fogAndZ.w, 0.0, 1.0);
    }
    o_color = outCol;
}
)GLSL";

// -----------------------------------------------------------------------------
// ImageStore 路径片元着色器主体（仅 GLSL 430 + imageLoadStore 启用，默认 OFF）
// -----------------------------------------------------------------------------
const char *kFragmentImage43Main = R"GLSL(
layout(binding = 0, r32ui) uniform writeonly uimageBuffer u_vramImg;
uniform uvec4 u_frameInfo; // x=fbpBlocks, y=fbwUnits, z=fpsm, w=0

void main()
{
    bool dropFrag = false;
    vec4 outCol = ShadeGsFragment(dropFrag);
    if (dropFrag)
    {
        discard;
    }

    uint px = uint(max(floor(gl_FragCoord.x), 0.0));
    uint py = uint(max(floor(gl_FragCoord.y), 0.0));
    uint stridePx = max(u_frameInfo.y, 1u) * 64u;
    uint baseWords = (u_frameInfo.x * 64u) & 0xFFFFFu;
    uint wordIdx = (baseWords + py * stridePx + px) & 0xFFFFFu;

    uint r8 = uint(clamp(floor(outCol.r * 255.0 + 0.5), 0.0, 255.0));
    uint g8 = uint(clamp(floor(outCol.g * 255.0 + 0.5), 0.0, 255.0));
    uint b8 = uint(clamp(floor(outCol.b * 255.0 + 0.5), 0.0, 255.0));
    uint a8 = uint(clamp(floor(outCol.a * 255.0 + 0.5), 0.0, 255.0));
    uint packed = r8 | (g8 << 8u) | (b8 << 16u) | (a8 << 24u);

    imageStore(u_vramImg, int(wordIdx), uvec4(packed, 0u, 0u, 0u));
}
)GLSL";
} // namespace

GSGlShaders::~GSGlShaders()
{
    Shutdown();
}

bool GSGlShaders::Initialize(GSGlDevice &device, const GSGlConfig &config)
{
    Shutdown();

    if (!device.IsReady())
    {
        return false;
    }
    device_ = &device;

    // 故障注入探测钩子：PS2X_GL_FAIL_TEST=shaders
    if (device_->ShouldFailShadersTest())
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] PS2X_GL_FAIL_TEST=shaders triggered; falling back to CPU backend.\n");
        }
        Shutdown();
        return false;
    }

    GSGlScopedMakeCurrent guard(*device_);
    if (!guard.IsBound())
    {
        Shutdown();
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    // 探测双源混合能力（不可用时由上层回退安全路径）
    GSGlInt maxDualSrc = 0;
    gl.GetIntegerv(kGlMaxDualSourceDrawBuffers, &maxDualSrc);
    supportsDualSourceBlend_ = (maxDualSrc >= 1);

    usesGlsl430_ = device_->Caps().SupportsGlsl430();
    const std::string versionHeader = usesGlsl430_ ? "#version 430 core\n" : "#version 330 core\n";

    std::string vsSrc;
    std::string fsFboSrc;
    if (!config.shaderOverrideDir.empty() &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_vs.glsl", vsSrc) &&
        LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_fbo_fs.glsl", fsFboSrc))
    {
        if (device_->IsDebugEnabled())
        {
            std::fprintf(stderr, "[GS-GL] Loaded override GLSL shaders from '%s'.\n",
                         config.shaderOverrideDir.c_str());
        }
    }
    else
    {
        vsSrc = versionHeader + kVertexShaderBody;
        fsFboSrc = versionHeader + kFragmentCommonHelpers + kFragmentFboMain;
    }

    const GSGlUint vs = CompileShader(gs_gl_const::kVertexShader, vsSrc, "GSGlVS");
    const GSGlUint fsFbo = CompileShader(gs_gl_const::kFragmentShader, fsFboSrc, "GSGlFboFS");
    if (vs == 0u || fsFbo == 0u)
    {
        if (vs != 0u)
        {
            gl.DeleteShader(vs);
        }
        if (fsFbo != 0u)
        {
            gl.DeleteShader(fsFbo);
        }
        Shutdown();
        return false;
    }

    fboProgram_ = LinkProgram(vs, fsFbo, "GSGlFboProgram");
    gl.DeleteShader(fsFbo);
    if (fboProgram_ == 0u)
    {
        gl.DeleteShader(vs);
        Shutdown();
        return false;
    }
    QueryUniformLocs(fboProgram_, fboLocs_);

    // 绑定固定采样器单元：u_tex0 -> t0, u_clutTex -> t1
    gl.UseProgram(fboProgram_);
    if (fboLocs_.uTex0 >= 0)
    {
        gl.Uniform1i(fboLocs_.uTex0, 0);
    }
    if (fboLocs_.uClutTex >= 0)
    {
        gl.Uniform1i(fboLocs_.uClutTex, 1);
    }

    // 可选 ImageStore 路径（仅 GLSL 430 + imageLoadStore 且显式请求 Image43 时编译）
    if (config.requestedPath == GSGlPathMode::Image43 &&
        usesGlsl430_ &&
        device_->Caps().hasImageLoadStore)
    {
        std::string fsImgSrc;
        if (config.shaderOverrideDir.empty() ||
            !LoadOptionalOverrideFile(config.shaderOverrideDir, "gs_gl_image43_fs.glsl", fsImgSrc))
        {
            fsImgSrc = std::string("#version 430 core\n") + kFragmentCommonHelpers + kFragmentImage43Main;
        }

        const GSGlUint fsImg = CompileShader(gs_gl_const::kFragmentShader, fsImgSrc, "GSGlImage43FS");
        if (fsImg != 0u)
        {
            imageProgram_ = LinkProgram(vs, fsImg, "GSGlImage43Program");
            gl.DeleteShader(fsImg);
            if (imageProgram_ != 0u)
            {
                QueryUniformLocs(imageProgram_, imageLocs_);
                gl.UseProgram(imageProgram_);
                if (imageLocs_.uTex0 >= 0)
                {
                    gl.Uniform1i(imageLocs_.uTex0, 0);
                }
                if (imageLocs_.uClutTex >= 0)
                {
                    gl.Uniform1i(imageLocs_.uClutTex, 1);
                }
            }
        }
    }

    gl.UseProgram(0u);
    gl.DeleteShader(vs);

    InvalidateUniformCache();
    if (device_->CheckAndHandleContextLoss())
    {
        Shutdown();
        return false;
    }
    return true;
}

void GSGlShaders::Shutdown() noexcept
{
    if (device_ != nullptr && !device_->IsDeviceLost())
    {
        GSGlScopedMakeCurrent guard(*device_);
        if (guard.IsBound())
        {
            const GSGlProcs &gl = device_->Procs();
            if (imageProgram_ != 0u)
            {
                gl.DeleteProgram(imageProgram_);
                imageProgram_ = 0u;
            }
            if (fboProgram_ != 0u)
            {
                gl.DeleteProgram(fboProgram_);
                fboProgram_ = 0u;
            }
        }
    }
    fboProgram_ = 0u;
    imageProgram_ = 0u;
    fboLocs_ = GSGlUniformLocs{};
    imageLocs_ = GSGlUniformLocs{};
    usesGlsl430_ = false;
    supportsDualSourceBlend_ = false;
    InvalidateUniformCache();
    device_ = nullptr;
}

GSGlUint GSGlShaders::ProgramForMode(GSGlWriteMode mode) const noexcept
{
    if (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u)
    {
        return imageProgram_;
    }
    return fboProgram_;
}

bool GSGlShaders::BindAndApplyUniforms(GSGlStateTracker &tracker,
                                       GSGlWriteMode mode,
                                       const GSGlBatchUniformParams &p) noexcept
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const bool useImage = (mode == GSGlWriteMode::ImageStore && imageProgram_ != 0u);
    const GSGlUint prog = useImage ? imageProgram_ : fboProgram_;
    const GSGlUniformLocs &loc = useImage ? imageLocs_ : fboLocs_;
    if (prog == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    tracker.UseProgram(gl, prog);

    const bool forceAll = (!uniformShadowValid_ || lastUniformProgram_ != prog);
    const GSGlBatchUniformParams &s = uniformShadow_;

    if (loc.uRtSize >= 0 && (forceAll || s.rtWidth != p.rtWidth || s.rtHeight != p.rtHeight))
    {
        gl.Uniform2f(loc.uRtSize, p.rtWidth, p.rtHeight);
    }
    if (loc.uXyOffset >= 0 && (forceAll || s.xyOffsetX != p.xyOffsetX || s.xyOffsetY != p.xyOffsetY))
    {
        gl.Uniform2f(loc.uXyOffset, p.xyOffsetX, p.xyOffsetY);
    }
    if (loc.uTexFlags >= 0 &&
        (forceAll || s.fst != p.fst || s.tme != p.tme || s.texPathKind != p.texPathKind || s.filterLinear != p.filterLinear))
    {
        gl.Uniform4ui(loc.uTexFlags, p.fst, p.tme, p.texPathKind, p.filterLinear);
    }
    if (loc.uTexFunc >= 0 &&
        (forceAll || s.tfx != p.tfx || s.tcc != p.tcc || s.wms != p.wms || s.wmt != p.wmt))
    {
        gl.Uniform4ui(loc.uTexFunc, p.tfx, p.tcc, p.wms, p.wmt);
    }
    if (loc.uAlphaTest >= 0 &&
        (forceAll || s.ate != p.ate || s.atst != p.atst || s.aref != p.aref || s.afail != p.afail))
    {
        gl.Uniform4ui(loc.uAlphaTest, p.ate, p.atst, p.aref, p.afail);
    }
    if (loc.uMiscFlags >= 0 &&
        (forceAll || s.fge != p.fge || s.colclamp != p.colclamp ||
         s.enableDepth != p.enableDepth || s.alphaScale2x != p.alphaScale2x))
    {
        gl.Uniform4ui(loc.uMiscFlags, p.fge, p.colclamp, p.enableDepth, p.alphaScale2x);
    }
    if (loc.uFogAndZ >= 0 &&
        (forceAll || s.fogR != p.fogR || s.fogG != p.fogG || s.fogB != p.fogB || s.zScale != p.zScale))
    {
        gl.Uniform4f(loc.uFogAndZ, p.fogR, p.fogG, p.fogB, p.zScale);
    }
    if (useImage && loc.uFrameInfo >= 0 &&
        (forceAll || s.fbpBlocks != p.fbpBlocks || s.fbwUnits != p.fbwUnits || s.fpsm != p.fpsm))
    {
        gl.Uniform4ui(loc.uFrameInfo, p.fbpBlocks, p.fbwUnits, p.fpsm, 0u);
    }

    lastUniformProgram_ = prog;
    uniformShadow_ = p;
    uniformShadowValid_ = true;
    return true;
}

void GSGlShaders::InvalidateUniformCache() noexcept
{
    lastUniformProgram_ = 0u;
    uniformShadowValid_ = false;
    uniformShadow_ = GSGlBatchUniformParams{};
}

GSGlUint GSGlShaders::CompileShader(GSGlEnum stage, const std::string &source, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint shader = gl.CreateShader(stage);
    if (shader == 0u)
    {
        return 0u;
    }

    const GSGlChar *srcPtr = source.c_str();
    const GSGlInt srcLen = static_cast<GSGlInt>(source.size());
    gl.ShaderSource(shader, 1, &srcPtr, &srcLen);
    gl.CompileShader(shader);

    GSGlInt compiled = 0;
    gl.GetShaderiv(shader, gs_gl_const::kCompileStatus, &compiled);
    if (compiled == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetShaderiv(shader, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetShaderInfoLog(shader, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Shader compile failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteShader(shader);
        return 0u;
    }
    return shader;
}

GSGlUint GSGlShaders::LinkProgram(GSGlUint vs, GSGlUint fs, const char *label) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    const GSGlUint prog = gl.CreateProgram();
    if (prog == 0u)
    {
        return 0u;
    }

    gl.AttachShader(prog, vs);
    gl.AttachShader(prog, fs);
    gl.LinkProgram(prog);

    GSGlInt linked = 0;
    gl.GetProgramiv(prog, gs_gl_const::kLinkStatus, &linked);
    if (linked == 0)
    {
        if (device_->IsDebugEnabled())
        {
            GSGlInt logLen = 0;
            gl.GetProgramiv(prog, gs_gl_const::kInfoLogLength, &logLen);
            std::vector<char> logBuf(static_cast<size_t>(logLen > 1 ? logLen : 1), '\0');
            if (logLen > 1)
            {
                GSGlSizei written = 0;
                gl.GetProgramInfoLog(prog, logLen, &written, logBuf.data());
            }
            std::fprintf(stderr, "[GS-GL] Program link failed (%s): %s\n", label, logBuf.data());
        }
        gl.DeleteProgram(prog);
        return 0u;
    }
    return prog;
}

void GSGlShaders::QueryUniformLocs(GSGlUint program, GSGlUniformLocs &outLocs) const noexcept
{
    const GSGlProcs &gl = device_->Procs();
    outLocs.uRtSize = gl.GetUniformLocation(program, "u_rtSize");
    outLocs.uXyOffset = gl.GetUniformLocation(program, "u_xyOffset");
    outLocs.uTexFlags = gl.GetUniformLocation(program, "u_texFlags");
    outLocs.uTexFunc = gl.GetUniformLocation(program, "u_texFunc");
    outLocs.uAlphaTest = gl.GetUniformLocation(program, "u_alphaTest");
    outLocs.uMiscFlags = gl.GetUniformLocation(program, "u_miscFlags");
    outLocs.uFogAndZ = gl.GetUniformLocation(program, "u_fogAndZ");
    outLocs.uFrameInfo = gl.GetUniformLocation(program, "u_frameInfo");
    outLocs.uTex0 = gl.GetUniformLocation(program, "u_tex0");
    outLocs.uClutTex = gl.GetUniformLocation(program, "u_clutTex");
}

bool GSGlShaders::LoadOptionalOverrideFile(const std::string &dir,
                                           const char *filename,
                                           std::string &outText) const
{
    const std::string fullPath = dir + "/" + filename;
    std::ifstream ifs(fullPath, std::ios::in | std::ios::binary);
    if (!ifs.is_open())
    {
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    outText = oss.str();
    return !outText.empty();
}
----- END FILE -----



----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.h -----
#pragma once

#include "gs_gl_device.h"
#include "gs_gl_pages.h"
#include "runtime/gs/gs_types.h"

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

enum class GSGlTexPathKind : uint8_t
{
    DirectColor = 0,        // 直接色纹理（CT32/CT24/CT16/CT16S）解码为 RGBA8
    Paletted = 1,           // 调色板纹理（T8/T4/T8H/T4HL/T4HH）：索引存 R8 + 256x1 RGBA CLUT
    RenderTargetSample = 2, // 采样活跃 RT 的 color/depth 纹理（配合 TextureBarrier 或副本隔离）
    Reinterpret = 3,        // 重解释（地址映射 + 位重组，跨 PSM 别名）
};

enum class GSGlWriteMode : uint8_t
{
    FboBlit = 0,    // GL 3.3 Core 基线：离屏 FBO 光栅化 + 按需 resolve/blit
    // [待实测 / 未验证路径，默认 OFF] 依赖 GL 4.2+ ARB_shader_image_load_store
    ImageStore = 1,
};

struct GSGlDirectTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;
    uint8_t ta0 = 0u;
    uint8_t ta1 = 0u;
    uint8_t aem = 0u;

    bool operator==(const GSGlDirectTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th &&
               ta0 == o.ta0 && ta1 == o.ta1 && aem == o.aem;
    }
};

struct GSGlDirectTexKeyHash
{
    size_t operator()(const GSGlDirectTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.ta0) | (static_cast<uint64_t>(k.ta1) << 8u) |
                                   (static_cast<uint64_t>(k.aem) << 16u));
        return static_cast<size_t>(h);
    }
};

struct GSGlPaletteTexKey
{
    uint32_t tbp0 = 0u;
    uint8_t tbw = 0u;
    uint8_t psm = 0u;
    uint8_t tw = 0u;
    uint8_t th = 0u;

    bool operator==(const GSGlPaletteTexKey &o) const noexcept
    {
        return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th;
    }
};

struct GSGlPaletteTexKeyHash
{
    size_t operator()(const GSGlPaletteTexKey &k) const noexcept
    {
        uint64_t h = k.tbp0;
        h = (h * 1315423911ull) ^ (static_cast<uint64_t>(k.tbw) | (static_cast<uint64_t>(k.psm) << 8u) |
                                   (static_cast<uint64_t>(k.tw) << 16u) | (static_cast<uint64_t>(k.th) << 24u));
        return static_cast<size_t>(h);
    }
};

struct GSGlRtKey
{
    uint32_t fbp = 0u;
    uint32_t fbw = 0u;
    uint8_t psm = 0u;

    bool operator==(const GSGlRtKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm;
    }
};

struct GSGlRtKeyHash
{
    size_t operator()(const GSGlRtKey &k) const noexcept
    {
        return static_cast<size_t>((static_cast<uint64_t>(k.fbp) << 24u) ^
                                   (static_cast<uint64_t>(k.fbw) << 8u) ^ k.psm);
    }
};

// 深度缓冲按 ZBP 归属（对照 R2-17：单 RT 最多保留 4 份深度纹理，切已知 ZBP 仅重绑，超 4 份复用并计数）
struct GSGlDepthSlot
{
    uint32_t zbp = 0u;
    uint8_t zpsm = 0u;
    bool valid = false;
    GSGlUint depthTex = 0u;
    uint64_t lastUsedTick = 0u;
};

struct GSGlRenderTarget
{
    static constexpr size_t kMaxDepthSlots = 4u;

    GSGlRtKey key{};
    uint32_t width = 0u;
    uint32_t height = 0u;
    GSGlUint fbo = 0u;
    GSGlUint colorTex = 0u;
    GSGlUint selfSampleCopyTex = 0u; // 无 TextureBarrier 时的自采样隔离副本

    std::array<GSGlDepthSlot, kMaxDepthSlots> depthSlots{};
    uint32_t activeDepthSlot = 0xFFFFFFFFu;
    uint64_t depthSlotReuseCount = 0u;

    // RT 独立脏页集与 GPU 写围栏（严禁只靠 hostNewer_ 推断 RT 脏页）
    GSGlPageSet rtDirtyPages{};
    uint32_t dirtyMinX = 0u;
    uint32_t dirtyMinY = 0u;
    uint32_t dirtyMaxX = 0u;
    uint32_t dirtyMaxY = 0u;
    GSGlSync lastWriteFence = nullptr;
    uint64_t lastUsedTick = 0u;
};

struct GSGlResolvedTexture
{
    GSGlTexPathKind pathKind = GSGlTexPathKind::DirectColor;
    GSGlUint unit0Tex = 0u;       // t0: RGBA8 / R8 索引 / RT Color / TBO
    GSGlUint unit1ClutTex = 0u;   // t1: 256x1 RGBA8 CLUT（仅 Paletted 使用）
    uint64_t clutEpoch = 0u;      // 并入上层 texCacheKey，防止跨 CLUT 错误合批
    uint8_t clutSlot = 0u;
    bool usesTextureBuffer = false;
    bool needsTextureBarrier = false;
    uint32_t width = 1u;
    uint32_t height = 1u;
};

struct GSGlVramStats
{
    uint64_t hostToGpuBytes = 0u;
    uint64_t gpuToHostBytes = 0u;
    uint64_t directTexUploads = 0u;
    uint64_t paletteTexUploads = 0u;
    uint64_t clutUploads = 0u;
    uint64_t rtSampleBinds = 0u;
    uint64_t reinterpretResolves = 0u;
    uint64_t depthSlotReuses = 0u;
    uint64_t pboReadbacks = 0u;
    uint64_t pboSyncWaits = 0u;
};

class GSGlVram
{
public:
    GSGlVram() = default;
    ~GSGlVram();

    GSGlVram(const GSGlVram &) = delete;
    GSGlVram &operator=(const GSGlVram &) = delete;

    bool Initialize(GSGlDevice &device, const GSGlConfig &config, uint8_t *hostVram, uint32_t vramSize);
    void Shutdown() noexcept;
    void Reset();

    GSGlWriteMode ActiveWriteMode() const noexcept { return writeMode_; }
    uint64_t ClutEpoch() const noexcept { return clutEpoch_; }
    uint8_t ActiveClutSlot() const noexcept { return activeClutSlot_; }
    const GSGlVramStats &Stats() const noexcept { return stats_; }
    void ResetStats() noexcept { stats_ = GSGlVramStats{}; }

    // 脏页标记（严格按真实 bbox/页交集）
    void MarkHostDirtyPages(const GSGlPageSet &pages) noexcept;
    void MarkHostDirtyAll() noexcept;
    void MarkRtDirtyRect(GSGlRenderTarget &rt, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) noexcept;
    void OnTextureFlush() noexcept;

    // CLUT 更新：仅刷新 256x1 RGBA8 纹理槽与 clutEpoch_，不重解码 R8 索引纹理
    void UpdateClut(const GSTex0Reg &tex0, const GSTexClutReg &texclut, const uint32_t *rgba256);

    // 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);

    // 纹理四条路径解析与 t0/t1 绑定（禁止同一资源同时绑只读与可写）
    bool ResolveAndBindTexture(const GSTex0Reg &tex0,
                               const GSTexaReg &texa,
                               bool linearFilter,
                               const GSGlRenderTarget *currentlyBoundDrawRt,
                               GSGlResolvedTexture &outResolved);

    // 4 MiB TBO 增量页上传与 imageStore 绑定（Image43 路径专用）
    void PushHostDirtyPagesToTbo(const GSGlPageSet &neededPages);
    bool BindVramForImageStore(GSGlUint imageUnit);
    void UnbindTextureAndImageSlots() noexcept;

    // GPU -> Host 读回边界（插 fence 做 RT -> staging/PBO -> host resolve）
    void PullGpuPagesToHost(const GSGlPageSet &neededPages);
    void PullAllGpuDirtyToHost();

    // 双 PBO + GLsync 异步显示矩形读回（Present 专用，避免每帧 4 MiB 回拷）
    bool SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height);
    bool TryHarvestPresentReadback(bool allowBlockingWait,
                                   uint32_t &outWidth,
                                   uint32_t &outHeight,
                                   std::vector<uint8_t> &outRgbaPixels);

    bool HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept;
    bool HasHostDirtyOverlap(const GSGlPageSet &pages) const noexcept;

private:
    struct DirectTexEntry
    {
        GSGlUint tex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PaletteTexEntry
    {
        GSGlUint indexTex = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlPageSet coveredPages{};
        uint64_t uploadedEpoch = 0u;
    };

    struct PresentPboSlot
    {
        GSGlUint pbo = 0u;
        uint32_t capacityBytes = 0u;
        uint32_t width = 0u;
        uint32_t height = 0u;
        GSGlSync fence = nullptr;
        bool inFlight = false;
    };

    bool AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm);
    void SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt);
    void ResolveRenderTargetToHost(GSGlRenderTarget &rt);
    void DestroyRenderTarget(GSGlRenderTarget &rt) noexcept;
    void EvictOldestRenderTargetIfNeeded();

    void DecodeDirectRectToRgba8(const GSTex0Reg &tex0,
                                 const GSTexaReg &texa,
                                 uint32_t width,
                                 uint32_t height,
                                 std::vector<uint8_t> &outRgba) const;
    void DecodePalettedRectToR8(const GSTex0Reg &tex0,
                                uint32_t width,
                                uint32_t height,
                                std::vector<uint8_t> &outIndices) const;
    void EncodeRgba8RectToHostVram(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   const uint8_t *rgbaPixels);
    void DecodeHostVramRectToRgba8(const GSGlRenderTarget &rt,
                                   uint32_t x0,
                                   uint32_t y0,
                                   uint32_t w,
                                   uint32_t h,
                                   std::vector<uint8_t> &outRgba) const;

    GSGlDevice *device_ = nullptr;
    uint8_t *hostVram_ = nullptr;
    uint32_t vramSize_ = 0u;
    GSGlWriteMode writeMode_ = GSGlWriteMode::FboBlit;
    bool enablePboReadback_ = true;

    // 4 MiB VRAM TBO 承载
    GSGlUint vramBuf_ = 0u;
    GSGlUint vramTbo_ = 0u;
    bool vramTboBoundRead_ = false;
    bool vramImageBoundWrite_ = false;

    // CLUT 256x1 RGBA8 纹理槽
    GSGlUint clutTex_ = 0u;
    std::array<uint32_t, 256u> clutShadow_{};
    bool clutDirty_ = true;
    uint64_t clutEpoch_ = 1u;
    uint8_t activeClutSlot_ = 0u;

    // 脏页簿记与缓存失效序号
    GSGlPageSet hostNewer_{};
    GSGlPageSet gpuNewer_{};
    uint64_t hostWriteEpoch_ = 1u;
    uint64_t useTick_ = 0u;

    // 纹理与 RT 缓存
    std::unordered_map<GSGlDirectTexKey, DirectTexEntry, GSGlDirectTexKeyHash> directTexCache_;
    std::unordered_map<GSGlPaletteTexKey, PaletteTexEntry, GSGlPaletteTexKeyHash> paletteTexCache_;
    std::unordered_map<GSGlRtKey, GSGlRenderTarget, GSGlRtKeyHash> rtCache_;
    static constexpr size_t kMaxCachedRts = 8u;

    // 同步读回用复写缓冲与双 PBO 异步 Present 读回槽
    GSGlUint stagingReadbackPbo_ = 0u;
    uint32_t stagingReadbackCapacity_ = 0u;
    std::array<PresentPboSlot, 2u> presentPbos_{};
    uint32_t presentWriteSlot_ = 0u;

    // 临时 CPU 编解码复用缓冲（避免热路径反复分配）
    mutable std::vector<uint8_t> scratchRgba_;
    mutable std::vector<uint8_t> scratchR8_;
    GSGlVramStats stats_{};
};
----- END FILE -----



----- FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_device.h -----
#pragma once

#include "runtime/gs/glhw/gs_gl_config.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>

#ifdef _WIN32
#define GS_GL_APIENTRY __stdcall
#else
#define GS_GL_APIENTRY
#endif

// -----------------------------------------------------------------------------
// 独立于 glad/GLEW 与 <GL/gl.h> 的最小 GL 类型与常量定义（避免污染平台宏）
// -----------------------------------------------------------------------------
using GSGlEnum = uint32_t;
using GSGlBoolean = uint8_t;
using GSGlBitfield = uint32_t;
using GSGlInt = int32_t;
using GSGlUint = uint32_t;
using GSGlSizei = int32_t;
using GSGlUbyte = uint8_t;
using GSGlFloat = float;
using GSGlChar = char;
using GSGlIntptr = std::intptr_t;
using GSGlSizeiptr = std::ptrdiff_t;
using GSGlUint64 = uint64_t;
struct GSGlSyncOpaque;
using GSGlSync = GSGlSyncOpaque *;

namespace gs_gl_const
{
inline constexpr GSGlEnum kNoError = 0x0000u;
inline constexpr GSGlEnum kOutOfMemory = 0x0505u;
inline constexpr GSGlEnum kContextLost = 0x0507u;

inline constexpr GSGlEnum kVendor = 0x1F00u;
inline constexpr GSGlEnum kRenderer = 0x1F01u;
inline constexpr GSGlEnum kVersion = 0x1F02u;
inline constexpr GSGlEnum kShadingLanguageVersion = 0x8B8Cu;
inline constexpr GSGlEnum kMajorVersion = 0x821Bu;
inline constexpr GSGlEnum kMinorVersion = 0x821Cu;
inline constexpr GSGlEnum kNumExtensions = 0x821Du;
inline constexpr GSGlEnum kExtensions = 0x1F03u;
inline constexpr GSGlEnum kMaxTextureSize = 0x0D33u;
inline constexpr GSGlEnum kMaxTextureBufferSize = 0x8C2Bu;

inline constexpr GSGlEnum kColorBufferBit = 0x00004000u;
inline constexpr GSGlEnum kDepthBufferBit = 0x00000100u;
inline constexpr GSGlEnum kTriangles = 0x0004u;
inline constexpr GSGlEnum kScissorTest = 0x0C11u;
inline constexpr GSGlEnum kBlend = 0x0BE2u;
inline constexpr GSGlEnum kDepthTest = 0x0B71u;
inline constexpr GSGlEnum kFramebufferSrgb = 0x8DB9u;

inline constexpr GSGlEnum kUnsignedByte = 0x1401u;
inline constexpr GSGlEnum kFloat = 0x1406u;
inline constexpr GSGlEnum kRgba = 0x1908u;
inline constexpr GSGlEnum kBgra = 0x80E1u;
inline constexpr GSGlEnum kRgba8 = 0x8058u;
inline constexpr GSGlEnum kR32Ui = 0x8236u;

inline constexpr GSGlEnum kTexture2D = 0x0DE1u;
inline constexpr GSGlEnum kTextureBuffer = 0x8C2Au;
inline constexpr GSGlEnum kTexture0 = 0x84C0u;
inline constexpr GSGlEnum kArrayBuffer = 0x8892u;
inline constexpr GSGlEnum kPixelPackBuffer = 0x88EBu;

inline constexpr GSGlEnum kStreamDraw = 0x88E0u;
inline constexpr GSGlEnum kDynamicDraw = 0x88E8u;
inline constexpr GSGlEnum kStreamRead = 0x88E1u;

inline constexpr GSGlBitfield kMapReadBit = 0x0001u;
inline constexpr GSGlBitfield kMapWriteBit = 0x0002u;
inline constexpr GSGlBitfield kMapInvalidateRangeBit = 0x0004u;
inline constexpr GSGlBitfield kMapUnsynchronizedBit = 0x0020u;
inline constexpr GSGlBitfield kMapPersistentBit = 0x0040u;
inline constexpr GSGlBitfield kMapCoherentBit = 0x0080u;

inline constexpr GSGlEnum kSyncGpuCommandsComplete = 0x9117u;
inline constexpr GSGlBitfield kSyncFlushCommandsBit = 0x00000001u;
inline constexpr GSGlEnum kAlreadySignaled = 0x911Au;
inline constexpr GSGlEnum kConditionSatisfied = 0x911Cu;
inline constexpr GSGlEnum kTimeoutExpired = 0x911Bu;
inline constexpr GSGlEnum kWaitFailed = 0x911Du;

inline constexpr GSGlEnum kFramebuffer = 0x8D40u;
inline constexpr GSGlEnum kReadFramebuffer = 0x8CA8u;
inline constexpr GSGlEnum kDrawFramebuffer = 0x8CA9u;
inline constexpr GSGlEnum kColorAttachment0 = 0x8CE0u;
inline constexpr GSGlEnum kFramebufferComplete = 0x8CD5u;

inline constexpr GSGlEnum kVertexShader = 0x8B31u;
inline constexpr GSGlEnum kFragmentShader = 0x8B30u;
inline constexpr GSGlEnum kCompileStatus = 0x8B81u;
inline constexpr GSGlEnum kLinkStatus = 0x8B82u;
inline constexpr GSGlEnum kInfoLogLength = 0x8B84u;

inline constexpr GSGlBitfield kShaderImageAccessBarrierBit = 0x00000020u;
inline constexpr GSGlBitfield kTextureFetchBarrierBit = 0x00000008u;
} // namespace gs_gl_const

// -----------------------------------------------------------------------------
// GL 能力分级结构（供着色器路径与环形缓冲路径选择；探测失败一律保守降级）
// -----------------------------------------------------------------------------
struct GSGlCaps
{
    uint32_t majorVersion = 0u;
    uint32_t minorVersion = 0u;
    uint32_t maxTextureSize = 0u;
    uint32_t maxTextureBufferSize = 0u;

    bool isHardwareRenderer = false;
    bool adoptedExistingContext = false;

    bool hasWglCreateContext = false;
    bool hasWglCreateContextProfile = false;
    bool hasFramebufferSrgb = false;
    bool hasSync = false;

    // 可选高版本能力（同时要求扩展/版本满足且函数指针非空）
    bool hasImageLoadStore = false;         // GL 4.2+ 或 GL_ARB_shader_image_load_store
    bool hasPersistentCoherentMap = false;  // GL 4.4+ 或 GL_ARB_buffer_storage
    bool hasTextureBarrier = false;         // GL 4.5+ / GL_ARB_texture_barrier / GL_NV_texture_barrier
    bool hasGraphicsResetStatus = false;    // GL 4.5+ / GL_ARB_robustness / GL_KHR_robustness

    std::string vendor;
    std::string renderer;
    std::string versionString;
    std::string glslVersionString;

    uint32_t PackedVersion() const noexcept
    {
        return majorVersion * 100u + minorVersion * 10u;
    }

    bool SupportsGlsl430() const noexcept
    {
        return (majorVersion > 4u) || (majorVersion == 4u && minorVersion >= 3u);
    }

    bool SupportsGl33Baseline() const noexcept
    {
        return isHardwareRenderer && hasSync &&
               ((majorVersion > 3u) || (majorVersion == 3u && minorVersion >= 3u));
    }
};

// -----------------------------------------------------------------------------
// 手写 GL 函数指针表（仅链接 opengl32，经 GetProcAddress / wglGetProcAddress 解析）
// -----------------------------------------------------------------------------
struct GSGlProcs
{
    // GL 1.1 Core
    GSGlEnum(GS_GL_APIENTRY *GetError)() = nullptr;
    const GSGlUbyte *(GS_GL_APIENTRY *GetString)(GSGlEnum name) = nullptr;
    void(GS_GL_APIENTRY *GetIntegerv)(GSGlEnum pname, GSGlInt *data) = nullptr;
    void(GS_GL_APIENTRY *Enable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Disable)(GSGlEnum cap) = nullptr;
    void(GS_GL_APIENTRY *Viewport)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *Scissor)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height) = nullptr;
    void(GS_GL_APIENTRY *ClearColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;
    void(GS_GL_APIENTRY *Clear)(GSGlBitfield mask) = nullptr;
    void(GS_GL_APIENTRY *ColorMask)(GSGlBoolean r, GSGlBoolean g, GSGlBoolean b, GSGlBoolean a) = nullptr;
    void(GS_GL_APIENTRY *DepthMask)(GSGlBoolean flag) = nullptr;
    void(GS_GL_APIENTRY *DepthFunc)(GSGlEnum func) = nullptr;
    void(GS_GL_APIENTRY *BlendFunc)(GSGlEnum sfactor, GSGlEnum dfactor) = nullptr;
    void(GS_GL_APIENTRY *DrawArrays)(GSGlEnum mode, GSGlInt first, GSGlSizei count) = nullptr;
    void(GS_GL_APIENTRY *ReadPixels)(GSGlInt x, GSGlInt y, GSGlSizei width, GSGlSizei height,
                                     GSGlEnum format, GSGlEnum type, void *pixels) = nullptr;
    void(GS_GL_APIENTRY *Finish)() = nullptr;
    void(GS_GL_APIENTRY *Flush)() = nullptr;
    void(GS_GL_APIENTRY *GenTextures)(GSGlSizei n, GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *DeleteTextures)(GSGlSizei n, const GSGlUint *textures) = nullptr;
    void(GS_GL_APIENTRY *BindTexture)(GSGlEnum target, GSGlUint texture) = nullptr;
    void(GS_GL_APIENTRY *TexParameteri)(GSGlEnum target, GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *TexImage2D)(GSGlEnum target, GSGlInt level, GSGlInt internalformat,
                                     GSGlSizei width, GSGlSizei height, GSGlInt border,
                                     GSGlEnum format, GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *TexSubImage2D)(GSGlEnum target, GSGlInt level, GSGlInt xoffset, GSGlInt yoffset,
                                        GSGlSizei width, GSGlSizei height, GSGlEnum format,
                                        GSGlEnum type, const void *pixels) = nullptr;
    void(GS_GL_APIENTRY *PixelStorei)(GSGlEnum pname, GSGlInt param) = nullptr;
    void(GS_GL_APIENTRY *ReadBuffer)(GSGlEnum src) = nullptr;
    void(GS_GL_APIENTRY *DrawBuffer)(GSGlEnum buf) = nullptr;

    // GL 1.3 - 3.3 Core
    const GSGlUbyte *(GS_GL_APIENTRY *GetStringi)(GSGlEnum name, GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *ActiveTexture)(GSGlEnum texture) = nullptr;
    void(GS_GL_APIENTRY *BlendFuncSeparate)(GSGlEnum srcRGB, GSGlEnum dstRGB,
                                            GSGlEnum srcAlpha, GSGlEnum dstAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendEquationSeparate)(GSGlEnum modeRGB, GSGlEnum modeAlpha) = nullptr;
    void(GS_GL_APIENTRY *BlendColor)(GSGlFloat r, GSGlFloat g, GSGlFloat b, GSGlFloat a) = nullptr;

    void(GS_GL_APIENTRY *GenBuffers)(GSGlSizei n, GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteBuffers)(GSGlSizei n, const GSGlUint *buffers) = nullptr;
    void(GS_GL_APIENTRY *BindBuffer)(GSGlEnum target, GSGlUint buffer) = nullptr;
    void(GS_GL_APIENTRY *BufferData)(GSGlEnum target, GSGlSizeiptr size, const void *data, GSGlEnum usage) = nullptr;
    void(GS_GL_APIENTRY *BufferSubData)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr size, const void *data) = nullptr;
    void *(GS_GL_APIENTRY *MapBufferRange)(GSGlEnum target, GSGlIntptr offset, GSGlSizeiptr length,
                                           GSGlBitfield access) = nullptr;
    GSGlBoolean(GS_GL_APIENTRY *UnmapBuffer)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *TexBuffer)(GSGlEnum target, GSGlEnum internalformat, GSGlUint buffer) = nullptr;

    void(GS_GL_APIENTRY *GenVertexArrays)(GSGlSizei n, GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *DeleteVertexArrays)(GSGlSizei n, const GSGlUint *arrays) = nullptr;
    void(GS_GL_APIENTRY *BindVertexArray)(GSGlUint array) = nullptr;
    void(GS_GL_APIENTRY *EnableVertexAttribArray)(GSGlUint index) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                              GSGlBoolean normalized, GSGlSizei stride,
                                              const void *pointer) = nullptr;
    void(GS_GL_APIENTRY *VertexAttribIPointer)(GSGlUint index, GSGlInt size, GSGlEnum type,
                                               GSGlSizei stride, const void *pointer) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateShader)(GSGlEnum type) = nullptr;
    void(GS_GL_APIENTRY *DeleteShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *ShaderSource)(GSGlUint shader, GSGlSizei count, const GSGlChar *const *string,
                                       const GSGlInt *length) = nullptr;
    void(GS_GL_APIENTRY *CompileShader)(GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *GetShaderiv)(GSGlUint shader, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetShaderInfoLog)(GSGlUint shader, GSGlSizei bufSize, GSGlSizei *length,
                                           GSGlChar *infoLog) = nullptr;

    GSGlUint(GS_GL_APIENTRY *CreateProgram)() = nullptr;
    void(GS_GL_APIENTRY *DeleteProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *AttachShader)(GSGlUint program, GSGlUint shader) = nullptr;
    void(GS_GL_APIENTRY *LinkProgram)(GSGlUint program) = nullptr;
    void(GS_GL_APIENTRY *GetProgramiv)(GSGlUint program, GSGlEnum pname, GSGlInt *params) = nullptr;
    void(GS_GL_APIENTRY *GetProgramInfoLog)(GSGlUint program, GSGlSizei bufSize, GSGlSizei *length,
                                            GSGlChar *infoLog) = nullptr;
    void(GS_GL_APIENTRY *UseProgram)(GSGlUint program) = nullptr;
    GSGlInt(GS_GL_APIENTRY *GetUniformLocation)(GSGlUint program, const GSGlChar *name) = nullptr;
    void(GS_GL_APIENTRY *Uniform1i)(GSGlInt location, GSGlInt v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1ui)(GSGlInt location, GSGlUint v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform1f)(GSGlInt location, GSGlFloat v0) = nullptr;
    void(GS_GL_APIENTRY *Uniform2f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1) = nullptr;
    void(GS_GL_APIENTRY *Uniform4f)(GSGlInt location, GSGlFloat v0, GSGlFloat v1, GSGlFloat v2, GSGlFloat v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4ui)(GSGlInt location, GSGlUint v0, GSGlUint v1, GSGlUint v2, GSGlUint v3) = nullptr;
    void(GS_GL_APIENTRY *Uniform4iv)(GSGlInt location, GSGlSizei count, const GSGlInt *value) = nullptr;

    void(GS_GL_APIENTRY *GenFramebuffers)(GSGlSizei n, GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *DeleteFramebuffers)(GSGlSizei n, const GSGlUint *framebuffers) = nullptr;
    void(GS_GL_APIENTRY *BindFramebuffer)(GSGlEnum target, GSGlUint framebuffer) = nullptr;
    void(GS_GL_APIENTRY *FramebufferTexture2D)(GSGlEnum target, GSGlEnum attachment,
                                               GSGlEnum textarget, GSGlUint texture, GSGlInt level) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *CheckFramebufferStatus)(GSGlEnum target) = nullptr;
    void(GS_GL_APIENTRY *BlitFramebuffer)(GSGlInt srcX0, GSGlInt srcY0, GSGlInt srcX1, GSGlInt srcY1,
                                          GSGlInt dstX0, GSGlInt dstY0, GSGlInt dstX1, GSGlInt dstY1,
                                          GSGlBitfield mask, GSGlEnum filter) = nullptr;

    GSGlSync(GS_GL_APIENTRY *FenceSync)(GSGlEnum condition, GSGlBitfield flags) = nullptr;
    GSGlEnum(GS_GL_APIENTRY *ClientWaitSync)(GSGlSync sync, GSGlBitfield flags, GSGlUint64 timeout) = nullptr;
    void(GS_GL_APIENTRY *DeleteSync)(GSGlSync sync) = nullptr;

    // 可选 GL 4.2 - 4.5 / 扩展入口（加载失败时保持 nullptr，对应能力位降级为 false）
    void(GS_GL_APIENTRY *BindImageTexture)(GSGlUint unit, GSGlUint texture, GSGlInt level,
                                           GSGlBoolean layered, GSGlInt layer,
                                           GSGlEnum access, GSGlEnum format) = nullptr;
    void(GS_GL_APIENTRY *MemoryBarrier)(GSGlBitfield barriers) = nullptr;
    void(GS_GL_APIENTRY *BufferStorage)(GSGlEnum target, GSGlSizeiptr size, const void *data,
                                        GSGlBitfield flags) = nullptr;
    void(GS_GL_APIENTRY *TextureBarrier)() = nullptr;
    GSGlEnum(GS_GL_APIENTRY *GetGraphicsResetStatus)() = nullptr;
};

class GSGlDevice;

// -----------------------------------------------------------------------------
// RAII 上下文绑定守卫：在持锁前提下临时绑定本设备 HGLRC，离开作用域恢复先前的 DC/RC
// -----------------------------------------------------------------------------
class GSGlScopedMakeCurrent
{
public:
    explicit GSGlScopedMakeCurrent(GSGlDevice &device) noexcept;
    ~GSGlScopedMakeCurrent() noexcept;

    GSGlScopedMakeCurrent(const GSGlScopedMakeCurrent &) = delete;
    GSGlScopedMakeCurrent &operator=(const GSGlScopedMakeCurrent &) = delete;

    bool IsBound() const noexcept { return bound_; }

private:
    GSGlDevice *device_ = nullptr;
    void *prevDc_ = nullptr;
    void *prevRc_ = nullptr;
    bool changed_ = false;
    bool bound_ = false;
};

// -----------------------------------------------------------------------------
// GL 设备与 WGL 上下文封装（对应架构中的 GSGlContext / GSGlDevice）
// 能力分级：GL 4.6 → 4.5 → 4.4 → 4.3 → 4.2 → 3.3 Core 逐级尝试；
// 拿不到硬件渲染器（如 Microsoft GDI Generic 1.1）立即判失败，由调用方粘性回退 GSCpuBackend。
// -----------------------------------------------------------------------------
class GSGlDevice
{
public:
    GSGlDevice() = default;
    ~GSGlDevice();

    GSGlDevice(const GSGlDevice &) = delete;
    GSGlDevice &operator=(const GSGlDevice &) = delete;
    GSGlDevice(GSGlDevice &&) = delete;
    GSGlDevice &operator=(GSGlDevice &&) = delete;

    // 初始化顺序：读取一次性诊断 env -> 故障注入检查 -> 复用(opt-in)或创建离屏 WGL Core 上下文
    // -> 解析 GL 函数指针 -> 硬件渲染器校验与能力位分级。任一步失败自动清理所有半初始化句柄。
    bool Initialize(const GSGlConfig &config);

    // 销毁前提：调用方必须先切换至 CPU 后端并排空队列，且不得在持锁状态下 join 外部线程。
    void Shutdown() noexcept;

    bool IsReady() const noexcept { return glReady_ && !deviceLost_.load(std::memory_order_acquire); }
    bool IsDeviceLost() const noexcept { return deviceLost_.load(std::memory_order_acquire); }
    bool IsDebugEnabled() const noexcept { return debugEnabled_; }
    bool ShouldFailShadersTest() const noexcept { return failShadersTest_; }

    // 粘性标记设备丢失，后续所有提交由上层退回 GSCpuBackend
    void MarkDeviceLost(const char *reason) noexcept;
    bool CheckAndHandleContextLoss() noexcept;

    const GSGlCaps &Caps() const noexcept { return caps_; }
    const GSGlProcs &Procs() const noexcept { return procs_; }
    std::thread::id OwnerThreadId() const noexcept { return ownerThreadId_; }

    // 解析单个 GL 函数指针（wglGetProcAddress 优先，失败时回退 opengl32.dll GetProcAddress）
    void *ResolveGlProc(const char *name) const noexcept;

private:
    friend class GSGlScopedMakeCurrent;

    bool MakeCurrentInternal(void *&outPrevDc, void *&outPrevRc, bool &outChanged) noexcept;
    void RestoreCurrentInternal(void *prevDc, void *prevRc, bool changed) noexcept;

    bool TryAdoptCurrentContext() noexcept;
    bool CreateOffscreenCoreContext() noexcept;
    bool LoadGlProcs() noexcept;
    bool ProbeCapabilities() noexcept;
    void LogCapabilities() const noexcept;
    void CleanupPlatformHandles() noexcept;

    // 平台不透明句柄（Windows 下对应 HMODULE / HWND / HDC / HGLRC）
    void *opengl32Module_ = nullptr;
    void *hwnd_ = nullptr;
    void *hdc_ = nullptr;
    void *hglrc_ = nullptr;
    bool ownsContext_ = false;

    std::thread::id ownerThreadId_{};
    bool glReady_ = false;
    std::atomic<bool> deviceLost_{false};

    // 诊断与故障注入状态（Initialize 阶段一次性解析，热路径只读 bool）
    bool debugEnabled_ = false;
    bool failContextTest_ = false;
    bool failShadersTest_ = false;
    bool optInReuseCurrentContext_ = false;

    GSGlCaps caps_{};
    GSGlProcs procs_{};
};
----- END FILE -----


## 背景口径
- PS2 XYOFFSET 为 12.4 定点（整数位域 >>4 = 像素）；PS2 画布坐标基准 2048。
- 目标硬件 HD4400 仅 GL 4.3；GLSL 430 能力（imageStore / buffer_storage 持久映射）为未验证路径，默认 OFF。
- 现仓库 glhw 准入只放行单一 TRIANGLE 3 顶点；strip/fan/sprite 目前保序回退 CPU（state.cpp 注释明确展开未真机验证）。
- 上一轮已裁决：深度门在反深度归一化完成前禁放 GEQUAL(2)/GREATER(3)；ZMSK 极性以仓库 eval 为准。

## 请逐项给出裁决 + 完整补丁（函数级不省略）

### a) xyoffset 顶点变换层扣减
现状：state.cpp 已算 `ofxPx = ofx >> 4 / ofyPx = ofy >> 4`、bbox 在扣减后坐标系计算、键里存 `xyOffX/xyOffY`；但 `FlushPendingLocked()` 填 uniform 时写死 `u.xyOffsetX = 0.0f; u.xyOffsetY = 0.0f`，VS 里 `pxPos = a_pos.xy - u_xyOffset`。
请给：
1. uniform 填值的完整修正（从键取 ofx/ofy，12.4 定点→浮点像素；半像素取整口径说明；与 CPU 后端 `DrawTriangle` 同一口径对照）；
2. 视口/RT 换算：RT 宽高 = fbw*64，而 PS2 坐标基准 2048；VS 用 `u_rtSize` 做 NDC 归一化是否正确？xyoffset 扣减应在 NDC 换算之前还是之后？scissor 坐标（PS2 闭区间）在扣减后坐标系如何裁剪才不漏画/不多画？
3. 若 ofx/ofy 为负或超出 RT 边界，给出保守回退 CPU 的判定条件。

### b) strip / fan / SPRITE 展开为三角形的落点
现状准入只放 TRIANGLE。请设计：
1. 三类图元展开为 LIST 三角形的顶点序（TRIANGLESTRIP / TRIANGLEFAN / SPRITE 各自规则）、退化三角形处理、 provoking vertex 颜色/Z/UV 取哪一点；
2. 在 glhw 中的具体落点（state.cpp 展开函数 / 队列 / DrawArrays 顶点数），给出可编译的完整补丁；
3. 未真机验证前的保守策略：保留旧路径开关（env/config 字段 + 默认行为），哪些状态仍强制回退 CPU。

### c) GLSL 330 vs 430 能力分级探测与选择
现状：`usesGlsl430_` 决定 `#version 430 core` / `#version 330 core`；ImageStore 路径仅 430 + imageLoadStore 且显式请求 Image43 时编译；持久映射需 GL_ARB_buffer_storage。
请给：
1. 启动期探测流程：GL 版本字符串、`glGetString(GL_EXTENSIONS)`（兼容/核心profile 差异）、`glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS)` 等必需项；探测失败/缺失时逐级降级到哪一档；
2. 选择表：330（FBO33 + PBO 读回）/ 430-FBO / 430-ImageStore 各自可用特性与不可用回退；
3. 补丁：探测函数、配置字段（默认值）、着色器编译分支完整代码；禁止在 HD4400 上假设 430 能力。

### d) FBO 深度附件与 host Z 同步时机
现状：`BindRenderTargetForDraw(rt, zbufPtr)` 绑定深度附件；`AttachDepthForZbp`；CPU 回退写 host VRAM Z。请明确：
1. 深度附件何时创建/复用/回收；RT 与 Z 缓冲按什么键配对；zbp/zpsm 变化时如何处理旧槽；
2. GPU 深度写入后，host Z 何时需要同步（哪些读回路径必须先拉回深度）；`enableDepthTest=false` 时深度附件是否仍绑定、`glDepthMask` 口径；
3. 完整补丁（含状态开关默认值）；现状已正确的部分明确标注。

### e) PBO + Fence 双缓冲异步收割（只限显示路径，回放比对模式关闭）
现状：`presentPbos_[2]` 双槽、`SubmitAsyncPresentReadback` / `TryHarvestPresentReadback`、`pboNonBlocking` 开关；staging PBO 用于按页拉回。请给实现要点与补丁：
1. 双槽轮换、FenceSync 等待口径（非阻塞先查 `GL_SYNC_STATUS_SIGNALED`，首帧/未就绪阻塞等待的条件）；
2. 哪些路径允许异步（仅 Present 显示矩形），哪些必须同步收割（Sync / ReadVram / SnapshotVram / 回放比对模式）；
3. 回放比对模式（host 逐像素对照）下如何强制关闭 PBO 异步、走同步 staging；
4. 异常/设备丢失时的回退顺序。

### f) 纹理镜像增量脏页拷贝（避免每批整块 4MiB CopyResource）
现状：Direct/Palette 纹理条目有 `coveredPages`、`uploadedEpoch`；`PushHostDirtyPagesToTbo` 推脏页。请给：
1. 脏页簿记：host 写纹理 → 标脏页的时机；纹理 epoch 与 RT 写 epoch 冲突判定（render-to-texture 写后读）；
2. 增量上传：只上传脏页覆盖区域（对应 TBO/纹理子区域），避免整块 4MiB；页步长/块偏移与 GSMem swizzle 对齐；
3. 失效与回收：CLUT 变更、TEXFLUSH、RT 复用为纹理时的镜像刷新口径；
4. 完整补丁（接口/字段/上传函数），标注默认开关。

### g) GL 上下文线程安全：独立隐藏窗口 HGLRC + 互斥 / 固定线程
现状：`GSGlDevice` 有 `ownerThreadId_`、`GSGlScopedMakeCurrent` RAII；后端 `mtx_` recursive_mutex。请评估并给补丁：
1. 当前线程模型是否足够：后端可被哪些线程调用；`MakeCurrent/ReleaseCurrent` 与锁的顺序；跨线程持有 HGLRC 的风险；
2. 固定线程方案（上下文绑定在专属工作线程，外部线程经队列提交）与互斥方案（外部线程持锁临时 MakeCurrent）的取舍；在 HD4400/raylib 前端下推荐哪一种；
3. 最小硬化补丁：线程归属检查、锁序约定、上下文丢失后的粘性回退；开关默认值。

## 输出约束
- 每个小问先给一句话裁决（现状已正确 / 需修正 / 待真机验证），再给补丁；
- 补丁文件用 `=== FILE: <相对 ps2xRuntime/ 路径> ===` 围栏；
- 不得引入游戏特化；所有新路径保留 CPU 回退与 env kill-switch。
