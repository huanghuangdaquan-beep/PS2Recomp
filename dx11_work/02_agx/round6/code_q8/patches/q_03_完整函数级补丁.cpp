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
    depthValid_ = false;
}

void GSGlStateTracker::SetDepthState(const GSGlProcs &gl,
                                     bool enableTest,
                                     GSGlEnum depthFunc,
                                     bool writeMask) noexcept
{
    // 双向状态追踪：允许从无深度批次安全切回有深度批次，避免单向禁用后深度永远失效
    if (!depthValid_ || depthTestEnabled_ != enableTest)
    {
        if (enableTest)
        {
            gl.Enable(gs_gl_const::kDepthTest);
        }
        else
        {
            gl.Disable(gs_gl_const::kDepthTest);
        }
        depthTestEnabled_ = enableTest;
    }
    if (enableTest && (!depthValid_ || depthFunc_ != depthFunc))
    {
        gl.DepthFunc(depthFunc);
        depthFunc_ = depthFunc;
    }
    if (!depthValid_ || depthWriteMask_ != writeMask)
    {
        gl.DepthMask(writeMask ? 1u : 0u);
        depthWriteMask_ = writeMask;
    }
    depthValid_ = true;
}

void GSGlStateTracker::SetDepthDisabled(const GSGlProcs &gl) noexcept
{
    SetDepthState(gl, false, gs_gl_const::kAlways, false);
}