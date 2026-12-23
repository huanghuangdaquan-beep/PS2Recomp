// 落点：gs_gl_vram.cpp ResolveRenderTargetToHost 中 `++hostWriteEpoch_;` 之后、`rt.rtDirtyPages.Clear();` 之前
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (rt.rtDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }