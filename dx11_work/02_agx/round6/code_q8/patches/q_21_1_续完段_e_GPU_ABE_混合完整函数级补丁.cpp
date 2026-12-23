GSGlBlendMapping MapGsAlphaBlend(bool abe,
                                 const GSGlDecodedAlpha &alpha,
                                 bool enableExpandedGpuAbe,
                                 bool useDualSource) noexcept
{
    GSGlBlendMapping m{};
    if (!abe)
    {
        m.kind = GSGlAlphaKind::Disabled;
        return m;
    }

    // 开关 PS2X_GL_GPU_ABE=0（默认）：严格保持旧路径 5 组单源映射，旧路径零改动
    if (!enableExpandedGpuAbe)
    {
        const float fixLegacy = std::min(1.0f, static_cast<float>(alpha.fix) * (1.0f / 128.0f));
        if (alpha.a == 0u && alpha.b == 1u && alpha.c == 0u && alpha.d == 1u)
        {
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
            m.kind = GSGlAlphaKind::FixAlphaBlend;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlOneMinusConstantAlpha;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixLegacy;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.c == 2u && alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::AdditiveFixAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixLegacy;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.c == 0u && alpha.d == 1u)
        {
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

    // 开关 PS2X_GL_GPU_ABE=1：完整 13 组精确硬件化映射 + fix>0x80 / Ad / 双倍项严格回退 CPU
    // 1) A == B 退化为纯 D（与 C 无关，不引入 Ad 或 >1.0 增益误差）
    if (alpha.a == alpha.b)
    {
        m.eqRgb = kGlFuncAdd;
        m.eqAlpha = kGlFuncAdd;
        m.srcAlpha = kGlOne;
        m.dstAlpha = kGlZero;
        if (alpha.d == 0u)
        {
            m.kind = GSGlAlphaKind::CopySrc;
            m.srcRgb = kGlOne;
            m.dstRgb = kGlZero;
            return m;
        }
        if (alpha.d == 1u)
        {
            m.kind = GSGlAlphaKind::KeepDst;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlOne;
            return m;
        }
        if (alpha.d == 2u)
        {
            m.kind = GSGlAlphaKind::ZeroOut;
            m.srcRgb = kGlZero;
            m.dstRgb = kGlZero;
            return m;
        }
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 2) C == 1 (Ad)：GL DST_ALPHA 无 2x 倍率，必须回退 CPU
    if (alpha.c == 1u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 3) C == 2 (FIX) 且 fix > 0x80：PS2 表示 >1.0 增益，GL BlendColor 会截断到 1.0 -> 必须回退 CPU
    if (alpha.c == 2u && alpha.fix > 0x80u)
    {
        m.kind = GSGlAlphaKind::Unsupported;
        return m;
    }

    // 双源混合时用 GL_SRC1_ALPHA 读取 o_blendAlpha.a，避免 o_color.a 被 2x 放大污染 FBO
    const GSGlEnum srcA = useDualSource ? gs_gl_const::kSrc1Alpha : kGlSrcAlpha;
    const GSGlEnum invSrcA = useDualSource ? gs_gl_const::kOneMinusSrc1Alpha : kGlOneMinusSrcAlpha;
    const float fixNorm = static_cast<float>(alpha.fix) * (1.0f / 128.0f);

    // 4) As 系列 (C == 0)
    if (alpha.c == 0u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
        {
            // (Cs - Cd) * As + Cd
            m.kind = GSGlAlphaKind::SrcAlphaInvSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = invSrcA;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
        {
            // Cs * As + Cd
            m.kind = GSGlAlphaKind::AdditiveSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            // Cd - Cs * As
            m.kind = GSGlAlphaKind::ReverseSubSrcAlpha;
            m.eqRgb = kGlFuncReverseSubtract;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            // (Cd - Cs) * As + Cs = Cs * (1 - As) + Cd * As
            m.kind = GSGlAlphaKind::InvSrcAlphaBlend;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = invSrcA;
            m.dstRgb = srcA;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            // Cs * As
            m.kind = GSGlAlphaKind::MulSrcAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = srcA;
            m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            return m;
        }
    }

    // 5) FIX 系列 (C == 2, fix <= 0x80)
    if (alpha.c == 2u)
    {
        if (alpha.a == 0u && alpha.b == 1u && alpha.d == 1u)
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
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 1u)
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
        if (alpha.a == 2u && alpha.b == 0u && alpha.d == 1u)
        {
            // Cd - Cs * FIX
            m.kind = GSGlAlphaKind::ReverseSubFixAlpha;
            m.eqRgb = kGlFuncReverseSubtract;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlOne;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 1u && alpha.b == 0u && alpha.d == 0u)
        {
            // (Cd - Cs) * FIX + Cs = Cs * (1 - FIX) + Cd * FIX
            m.kind = GSGlAlphaKind::InvFixAlphaBlend;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlOneMinusConstantAlpha;
            m.dstRgb = kGlConstantAlpha;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
        if (alpha.a == 0u && alpha.b == 2u && alpha.d == 2u)
        {
            // Cs * FIX
            m.kind = GSGlAlphaKind::MulFixAlpha;
            m.eqRgb = kGlFuncAdd;
            m.eqAlpha = kGlFuncAdd;
            m.srcRgb = kGlConstantAlpha;
            m.dstRgb = kGlZero;
            m.srcAlpha = kGlOne;
            m.dstAlpha = kGlZero;
            m.constAlpha = fixNorm;
            return m;
        }
    }

    // 其余组合（含 (0,1,*,0)、(1,2,*,1)、(0,2,*,0) 等双倍项）GL 单次混合无法精确表达 -> 回退 CPU
    m.kind = GSGlAlphaKind::Unsupported;
    return m;
}

// 落点：gs_gl_state.cpp EvaluateGlBatch 第 5 节完整替换（位于 PABE/FBA 拒绝检查之后）
    // 5) Alpha 混合与 PABE/FBA 检查
    if (st.prim.abe && (st.pabe != 0u || ctx.fba != 0u))
    {
        // PABE 逐像素条件混合与 FBA 写 Alpha 置顶位均必须回退 CPU
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    if (st.prim.abe && config.forceCpuAbe)
    {
        // A/B 排障 kill-switch：PS2X_GL_ABE_FORCE_CPU=1 强制全部透明图元回退 CPU
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    // 仅当 Shader 实际链接了双源程序时才启用 SRC1_ALPHA，防止状态与 Shader 错配
    const bool useDualSrc = config.enableGpuAbe && config.enableDualSourceBlend && dualSourceActive;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, config.enableGpuAbe, useDualSrc);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }