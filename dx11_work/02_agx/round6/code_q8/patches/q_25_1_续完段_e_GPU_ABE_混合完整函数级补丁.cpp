// 1) GSGlHwBackend::Submit 中替换 EvaluateGlBatch 调用：
    const GSGlEvalResult eval = EvaluateGlBatch(batch,
                                                cfg_,
                                                vram_->ActiveClutSlot(),
                                                vram_->ClutEpoch(),
                                                texCacheEpoch_,
                                                shaders_->IsDualSourceActive());

// 2) GSGlHwBackend::FlushPendingLocked 中替换 u.alphaScale2x 赋值：
    const bool usesSrcAlphaFactor =
        (pending_->blend.kind == GSGlAlphaKind::SrcAlphaInvSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::AdditiveSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::ReverseSubSrcAlpha ||
         pending_->blend.kind == GSGlAlphaKind::InvSrcAlphaBlend ||
         pending_->blend.kind == GSGlAlphaKind::MulSrcAlpha);
    // 仅单源混合且使用 As 因子时需在 ShadeGsFragment 中 2x 放大 Alpha；
    // 双源混合由 o_blendAlpha.a 独立承载 2x，避免污染 CT32 FBO Alpha 通道
    u.alphaScale2x = (usesSrcAlphaFactor && !shaders_->IsDualSourceActive()) ? 1u : 0u;