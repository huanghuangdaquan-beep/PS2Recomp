// 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GLsync 读回显示矩形
    const bool useNonBlocking = cfg_.pboNonBlocking && !cfg_.replayCompareMode;

    PresentationFrame frame{};
    bool harvested = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        if (rt == nullptr)
        {
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        uint32_t outW = 0u;
        uint32_t outH = 0u;
        if (useNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(false, outW, outH, frame.pixels);
        }
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        if (!harvested && submitted && !useNonBlocking)
        {
            harvested = vram_->TryHarvestPresentReadback(true, outW, outH, frame.pixels);
        }

        if (harvested)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
            if (clut_)
            {
                clut_->lastValidPresentFrame = frame;
            }
        }
    }

    const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
    (void)frameWallAfterHarvest;

    ++presentFrameCounter_;
    MaybeEmitDiagnosticsLocked();

    if (harvested && static_cast<bool>(frame))
    {
        return frame;
    }

    // 非阻塞未就绪：已有同尺寸/同源有效帧则复用；首帧或分辨率切换则同步拉回显示页走 CPU，绝不出黑帧
    if (useNonBlocking && clut_ && static_cast<bool>(clut_->lastValidPresentFrame) &&
        clut_->lastValidPresentFrame.width == disp.width &&
        clut_->lastValidPresentFrame.height == disp.height &&
        clut_->lastValidPresentFrame.sourceFbp == disp.source.fbp)
    {
        return clut_->lastValidPresentFrame;
    }

    if (!IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
        }
    }
    return cpu_->Present(request);