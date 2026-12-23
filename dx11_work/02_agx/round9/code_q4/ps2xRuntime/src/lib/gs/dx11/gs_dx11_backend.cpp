// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSDx11Backend::Present 完整函数体：
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame frame{};
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        if (dxReady_ && !deviceLost_)
        {
            FlushPending();
            if (vram_)
            {
                const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
                if (config_.regionPresentPull)
                {
                    const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                    if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                    else vram_->PullGpuMasked(dispPages);
                }
                else
                {
                    if (useAsyncPull) vram_->PullGpuAsync();
                    else vram_->PullGpu();
                }
                if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");
                if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
                {
                    const bool ok = useAsyncPull
                                        ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                        : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                    if (!ok) OnDeviceLost("Present hwrt resolve lost");
                }
                if (!useAsyncPull && !config_.regionPresentPull &&
                    !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                    (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
                {
                    gpuWroteSinceSync_ = false;
                }
            }
            if (vertexRing_) vertexRing_->EndFrame();
            if (constRing_) constRing_->EndFrame();
        }
        frame = cpu_ ? cpu_->Present(request) : PresentationFrame{};
    } // 离开 mtx_ 后提交，避免与录像器控制锁形成锁序反转
    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(frame);
    }
    return frame;
}