// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp (完整替换 ResolvePresentationRect 与 Present) ===
GSGlDisplayRect ResolvePresentationRect(const GSPresentationRequest &request) noexcept
{
    GSGlDisplayRect out{};
    const bool en1 = (request.pmode & 0x1ull) != 0ull;
    const bool en2 = (request.pmode & 0x2ull) != 0ull;
    const uint64_t activeDisplay = en1 ? request.display1 : (en2 ? request.display2 : request.display1);
    const uint64_t activeDispfb = en1 ? request.dispfb1 : (en2 ? request.dispfb2 : request.dispfb1);

    // 与 GSCpuBackend::Present 同口径：优先尊重显式 preferredSource，其次按 EN1/EN2 解码 DISPFB
    if (request.hasPreferredSource)
    {
        out.source = request.preferredSource;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = request.preferredDestFbp;
        out.usedPreferred = true;
    }
    else if (en1 || en2)
    {
        out.source = DecodeDispfbReg(activeDispfb);
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }
    else
    {
        const GSFrameReg &ctxFrame =
            (request.contextFrames[0].fbw != 0u) ? request.contextFrames[0] : request.contextFrames[1];
        out.source = ctxFrame;
        if (out.source.fbw == 0u)
        {
            out.source.fbw = 10u;
        }
        out.displayFbp = out.source.fbp;
        out.usedPreferred = false;
    }

    const uint32_t fallbackW = std::max(64u, out.source.fbw * 64u);
    DecodeDisplayRegDims(activeDisplay, fallbackW, out.width, out.height);
    out.width = std::min(out.width, fallbackW);
    return out;
}

PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
    std::lock_guard<std::recursive_mutex> lock(mtx_);

    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    FlushPendingLocked();
    if (IsFallbackOnlyLocked())
    {
        return cpu_->Present(request);
    }

    const GSGlDisplayRect disp = ResolvePresentationRect(request);
    const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                        std::max(1u, disp.source.fbw),
                                                        disp.source.psm,
                                                        0u,
                                                        0u,
                                                        disp.width,
                                                        disp.height);

    const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
    const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

    // 路径 A：显示区完全在 CPU 侧 -> 释放全部在途 PBO fence 防泄漏，直接由 cpu_ 产出 RGBA
    if (!gpuDirtyInDisplay)
    {
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->DiscardPendingPresentReadbacks();
            }
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 B：混合脏页 / 关闭 PBO / 非 CT32|CT24 -> 释放全部在途 PBO fence，仅拉回显示矩形相交页到 hostVram_
    if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
        (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (guard.IsBound())
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
        }
        else
        {
            OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
        }
        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();
        return cpu_->Present(request);
    }

    // 路径 C：显示区完全由 GPU FBO 持有 -> 双 PBO + GL_SYNC_FENCE 读回显示矩形
    PresentationFrame frame{};
    bool harvested = false;
    bool crossSourceDiscarded = false;
    {
        GSGlScopedMakeCurrent guard(*ctx_);
        if (!guard.IsBound())
        {
            OnDeviceLostLocked("Present PBO MakeCurrent failed");
            return cpu_->Present(request);
        }

        GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
        // RT 不可用或尺寸小于显示矩形：退回 Path B 避免静默裁剪导致与 CPU 帧几何失配
        if (rt == nullptr || rt->width < disp.width || rt->height < disp.height)
        {
            vram_->DiscardPendingPresentReadbacks();
            vram_->PullGpuPagesToHost(dispPages);
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        // 先尝试非阻塞收割同源旧槽（同时检测跨源弃槽），再按当前请求 fbp 提交本帧异步 PBO ReadPixels
        uint32_t outW = 0u;
        uint32_t outH = 0u;
        harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH,
                                                     frame.pixels, &crossSourceDiscarded);
        const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

        // 1) 阻塞模式（默认）：未收割时阻塞等待本帧槽；
        // 2) 非阻塞模式 + 跨源切换：若开启 PS2X_GL_PBO_CROSS_SOURCE_SYNC=1 则阻塞收割本帧新槽，
        //    否则走下方保守拉回分支，绝不返回旧源或未同步黑帧。
        const bool needBlockingHarvest =
            !harvested && submitted &&
            (!cfg_.pboNonBlocking || (crossSourceDiscarded && cfg_.pboCrossSourceBlockingHarvest));
        if (needBlockingHarvest)
        {
            harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
        }

        if (harvested && outW == disp.width && outH == disp.height)
        {
            frame.width = outW;
            frame.height = outH;
            frame.displayFbp = disp.displayFbp;
            frame.sourceFbp = disp.source.fbp;
            frame.usedPreferred = disp.usedPreferred;
        }
        else
        {
            harvested = false;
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

    // 阻塞模式失败、跨源切帧未收割或非阻塞首帧落空：拉回显示区脏页并由 cpu_->Present 产出，
    // 同时回填权威 sourceFbp/displayFbp，彻底杜绝 B7 f2_fbp=0 错源。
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
    PresentationFrame cpuFrame = cpu_->Present(request);
    cpuFrame.sourceFbp = disp.source.fbp;
    cpuFrame.displayFbp = disp.displayFbp;
    cpuFrame.usedPreferred = disp.usedPreferred;
    return cpuFrame;
    }();

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}