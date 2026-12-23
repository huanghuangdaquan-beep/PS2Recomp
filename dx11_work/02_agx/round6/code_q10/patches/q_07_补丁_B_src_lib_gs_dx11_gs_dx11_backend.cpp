void GSDx11Backend::BeginTransfer(const GSTransferCommand &command)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        const bool hwRtPending = (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight());
        if (command.direction == 1u || command.direction == 2u)
        {
            PullAllGpuToHost("BeginTransfer");
        }
        else if (command.direction == 0u &&
                 (hwRtPending || vram_->HasInFlightPull() ||
                  !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
        {
            // Host→Local 标全脏前必须先排干 UAV 与 HW_RT，防止旧 hostVram_ 覆盖未收割像素
            PullAllGpuToHost("BeginTransfer");
        }
    }
    if (command.direction == 0u || command.direction == 2u)
    {
        if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
        if (vram_) vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        clutMemoValid_ = false;
        if (clutState_) clutState_->InvalidateVramCache();
    }
    if (cpu_) cpu_->BeginTransfer(command);
}