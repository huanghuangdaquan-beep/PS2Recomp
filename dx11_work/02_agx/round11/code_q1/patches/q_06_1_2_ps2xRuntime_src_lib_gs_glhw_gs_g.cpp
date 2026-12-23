// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 GSGlVram::ResolveRenderTargetToHost) ===
void GSGlVram::ResolveRenderTargetToHost(GSGlRenderTarget &rt)
{
    if (!rt.rtDirtyPages.Any() || device_ == nullptr || !device_->IsReady())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t x0 = rt.dirtyMinX;
    const uint32_t y0 = rt.dirtyMinY;
    const uint32_t w = (rt.dirtyMaxX > rt.dirtyMinX) ? (rt.dirtyMaxX - rt.dirtyMinX) : 0u;
    const uint32_t h = (rt.dirtyMaxY > rt.dirtyMinY) ? (rt.dirtyMaxY - rt.dirtyMinY) : 0u;
    if (w == 0u || h == 0u)
    {
        rt.rtDirtyPages.Clear();
        return;
    }

    const uint32_t byteCount = w * h * 4u;

    // 经 RT -> staging PBO -> GLsync fence -> host resolve（不调用 glFinish）
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
    if (stagingReadbackCapacity_ < byteCount)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                      nullptr, gs_gl_const::kStreamRead);
        stagingReadbackCapacity_ = byteCount;
    }

    gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                  static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);

    if (rt.lastWriteFence != nullptr)
    {
        gl.DeleteSync(rt.lastWriteFence);
    }
    rt.lastWriteFence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    if (rt.lastWriteFence != nullptr)
    {
        gl.ClientWaitSync(rt.lastWriteFence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
        gl.DeleteSync(rt.lastWriteFence);
        rt.lastWriteFence = nullptr;
    }

    const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                           static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
    GSGlPageSet writtenPages{};
    if (mapped != nullptr)
    {
        EncodeRgba8RectToHostVram(rt, x0, y0, w, h, static_cast<const uint8_t *>(mapped));
        writtenPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                             x0, y0, x0 + w, y0 + h);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        stats_.gpuToHostBytes += byteCount;
    }
    else
    {
        device_->CheckAndHandleContextLoss();
    }

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // RT 与 hostVram_ 此时已双向一致：清 gpuNewer_ 与 writtenPages 的 hostNewer_，
    // 仅通过递增 pageWriteEpoch_ 通知纹理缓存（Direct/Paletted）按最新 VRAM 重传。
    gpuNewer_.Subtract(rt.rtDirtyPages);
    hostNewer_.Subtract(writtenPages);
    rt.rtDirtyPages.Clear();
    rt.dirtyMinX = rt.dirtyMinY = rt.dirtyMaxX = rt.dirtyMaxY = 0u;
    if (writtenPages.Any())
    {
        ++hostWriteEpoch_;
        StampPageWriteEpochs(writtenPages, hostWriteEpoch_);
    }
}