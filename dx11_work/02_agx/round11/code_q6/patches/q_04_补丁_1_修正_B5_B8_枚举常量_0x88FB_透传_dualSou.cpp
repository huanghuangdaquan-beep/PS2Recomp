// 5) Alpha 混合检查
    const GSGlDecodedAlpha alpha = DecodeGsAlphaReg(ctx.alpha);
    const bool writesAlpha = (res.colorMaskBits & 0x08u) != 0u;
    // 只有配置开启且着色器实际成功编译/链接了双源 FS 时，才允许使用 GL_SRC1_ALPHA
    const bool effectiveDualSrc = config.enableDualSourceBlend && dualSourceActive;
    res.blend = MapGsAlphaBlend(st.prim.abe, alpha, effectiveDualSrc);
    if (res.blend.kind == GSGlAlphaKind::Unsupported)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    const bool isSrcAlphaBlend = (res.blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
                                  res.blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha);
    // B5：CT32 写 Alpha 的 SrcAlpha* 混合在未启用有效双源混合时必须保序回退 CPU，防目的 Alpha 被翻倍破坏
    if (isSrcAlphaBlend && writesAlpha && !effectiveDualSrc)
    {
        res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
        return res;
    }
    // PS2 源 Alpha > 0x80(128) 时系数 > 1.0，硬件 GL_SRC1_ALPHA 饱和在 1.0 无法精确表达，回退 CPU
    if (isSrcAlphaBlend && !st.prim.tme)
    {
        for (uint32_t i = 0u; i < batch.vertexCount; ++i)
        {
            if (batch.vertices[i].a > 0x80u)
            {
                res.rejectReason = GSGlRejectReason::UnsupportedAlphaBlend;
                return res;
            }
        }
    }