PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (dxReady_ && !deviceLost_)
    {
        FlushPending();
        if (vram_)
        {
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            // ① 先处理 UAV (gpuBuf_) 回读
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

            // ② 再处理 HW_RT (RTV/DSV) resolve：仅非比对+异步模式允许双槽异步，其余强制同步
            if (dxReady_ && !deviceLost_ && hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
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
    return cpu_ ? cpu_->Present(request) : PresentationFrame{};
}