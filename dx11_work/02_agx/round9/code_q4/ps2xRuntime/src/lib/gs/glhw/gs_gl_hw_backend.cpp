// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSGlHwBackend::Present 完整函数体：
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

        if (!gpuDirtyInDisplay)
        {
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
            (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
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
            harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH, frame.pixels);
            const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

            if (!harvested && submitted && !cfg_.pboNonBlocking)
            {
                harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
            }

            if (harvested)
            {
                frame.width = outW;
                frame.height = outH;
                frame.displayFbp = disp.displayFbp;
                frame.sourceFbp = disp.source.fbp;
                frame.usedPreferred = disp.usedPreferred;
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

        if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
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
    }(); // 释放 mtx_ 后再触发录像/截图，且收敛全部 5 个出口

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}