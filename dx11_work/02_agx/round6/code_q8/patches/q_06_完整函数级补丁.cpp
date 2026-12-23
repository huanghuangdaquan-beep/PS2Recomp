// FlushPendingLocked 中替换原 if (!cfg_.enableDepthTest || k.zte == 0u) 段：
    const bool depthActive = (cfg_.enableDepthTest && k.zte != 0u);
    if (depthActive)
    {
        // 遵循仓库保守口径：仅 zmask==1 且 ztst==1(ALWAYS) 放行，启用真实深度附件写入
        clut_->stateTracker.SetDepthState(gl, true, gs_gl_const::kAlways, k.zmask != 0u);
    }
    else
    {
        clut_->stateTracker.SetDepthDisabled(gl);
        vram_->DetachDepthAttachment(*rt);
    }

    ring_->BindForVertexDraw(slice.vbo, slice.byteOffset);
    gl.DrawArrays(gs_gl_const::kTriangles, 0, static_cast<GSGlSizei>(vertCount));

    ring_->FenceCurrentSegment();
    vram_->MarkRtDirtyRect(*rt,
                           pending_->batchBbox.x0,
                           pending_->batchBbox.y0,
                           pending_->batchBbox.x1,
                           pending_->batchBbox.y1);
    if (depthActive && k.zmask != 0u)
    {
        vram_->MarkRtDepthDirtyRect(*rt,
                                    pending_->batchBbox.x0,
                                    pending_->batchBbox.y0,
                                    pending_->batchBbox.x1,
                                    pending_->batchBbox.y1);
    }

    // ClearFramebuffer 末尾紧接 vram_->MarkRtDirtyRect(*rt, x0, y0, x1, y1); 之后追加：
    if (zbufPtr != nullptr)
    {
        vram_->MarkRtDepthDirtyRect(*rt, x0, y0, x1, y1);
    }