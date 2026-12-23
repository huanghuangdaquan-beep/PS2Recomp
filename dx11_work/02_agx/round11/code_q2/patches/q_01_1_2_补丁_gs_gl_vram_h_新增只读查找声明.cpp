// 渲染目标获取与按 ZBP 绑定深度附着
    GSGlRenderTarget *AcquireRenderTarget(const GSFrameReg &frame, uint32_t minHeight);
    // 只读查找已有渲染目标（Present Path C 专用，避免在显示高度大于现有 RT 时重建未初始化 FBO）
    GSGlRenderTarget *FindRenderTarget(const GSFrameReg &frame) noexcept;
    bool BindRenderTargetForDraw(GSGlRenderTarget &rt, const GSZbufReg *optionalZbuf);