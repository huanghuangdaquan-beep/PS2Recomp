// 落点 2：ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp
// (a) Initialize 中补充：
enableFullRtHostSync_ = config.enableFullRtHostSync;

// (b) 替换 SyncHostDirtyToRenderTarget：
void GSGlVram::SyncHostDirtyToRenderTarget(GSGlRenderTarget &rt)
{
    const GSGlPageSet rtPages = ComputeGsPagesForRect(rt.key.fbp * 32u, rt.key.fbw, rt.key.psm,
                                                      0u, 0u, rt.width, rt.height);
    const GSGlPageSet dirty = hostNewer_.Intersection(rtPages);
    if (!dirty.Any())
    {
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    gl.PixelStorei(kGlUnpackAlignment, 4);
    gl.BindTexture(gs_gl_const::kTexture2D, rt.colorTex);

    // 排障开关：仅在显式开启且 RT 无 GPU 脏页时允许整张 RT 上传，避免覆盖前一次 GPU 像素
    if (enableFullRtHostSync_ && !rt.rtDirtyPages.Any())
    {
        DecodeHostVramRectToRgba8(rt, 0u, 0u, rt.width, rt.height, scratchRgba_);
        gl.TexSubImage2D(gs_gl_const::kTexture2D, 0, 0, 0,
                         static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height),
                         gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
        stats_.hostToGpuBytes += scratchRgba_.size();
    }
    else
    {
        // B3：仅按命中的 8KB 页子矩形上传，严格保护同 RT 上其他页的 GPU 绘制像素
        const GSGlPageGeom geom = GetGsPageGeom(rt.key.psm);
        const uint32_t stridePx = std::max(1u, rt.key.fbw) * 64u;
        const uint32_t pagesPerRow = std::max(1u, (stridePx + geom.pageWidthPx - 1u) / geom.pageWidthPx);
        const uint32_t basePage = rt.key.fbp & (kGsTotalPages - 1u);
        const uint32_t numPx = (rt.width + geom.pageWidthPx - 1u) / geom.pageWidthPx;
        const uint32_t numPy = (rt.height + geom.pageHeightPx - 1u) / geom.pageHeightPx;

        for (uint32_t py = 0u; py < numPy; ++py)
        {
            const uint32_t y0 = py * geom.pageHeightPx;
            const uint32_t y1 = std::min(rt.height, y0 + geom.pageHeightPx);
            const uint32_t rowBase = basePage + py * pagesPerRow;
            for (uint32_t px = 0u; px < numPx; ++px)
            {
                const uint32_t pageIdx = (rowBase + px) & (kGsTotalPages - 1u);
                if (!dirty.Test(pageIdx))
                {
                    continue;
                }
                const uint32_t x0 = px * geom.pageWidthPx;
                const uint32_t x1 = std::min(rt.width, x0 + geom.pageWidthPx);
                const uint32_t pw = x1 - x0;
                const uint32_t ph = y1 - y0;
                DecodeHostVramRectToRgba8(rt, x0, y0, pw, ph, scratchRgba_);
                gl.TexSubImage2D(gs_gl_const::kTexture2D, 0,
                                 static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                                 static_cast<GSGlSizei>(pw), static_cast<GSGlSizei>(ph),
                                 gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, scratchRgba_.data());
                stats_.hostToGpuBytes += scratchRgba_.size();
            }
        }
    }

    gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    hostNewer_.Subtract(dirty);
}

// (c) ResolveAndBindTexture 的 if (exactRtMatch) 首行补充（采样源 RT 双 Pull）：
if (exactRtMatch)
{
    // B3：采样源 RT 若存在 host 局部写入脏页，先拉齐到 RT 纹理再采样/blit
    SyncHostDirtyToRenderTarget(*overlappingRt);
    ...
}