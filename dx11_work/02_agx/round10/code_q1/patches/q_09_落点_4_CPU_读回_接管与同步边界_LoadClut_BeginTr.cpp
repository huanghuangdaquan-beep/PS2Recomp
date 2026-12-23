// 落点 4b：BeginTransfer()（完整函数替换）
void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ && (command.direction == 1u || command.direction == 2u))
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        // R7-2：Host→Local 标全盘 hostNewer 前，先排干在途异步槽、GPU 脏页与 DSV 脏槽
        if (vram_ && dxReady_ && !deviceLost_ &&
            (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() ||
             !vram_->GpuZPages().isEmpty() || depthDsvDirty_))
        {
            vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("BeginTransfer device lost");
        }
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}