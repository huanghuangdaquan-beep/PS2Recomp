void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    const bool hwRtPending = (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight());
    if (vram_ && dxReady_ && !deviceLost_ &&
        (hwRtPending || vram_->HasInFlightPull() ||
         !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty()))
    {
        PullAllGpuToHost("UploadImage");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (hwRtResolve_) hwRtResolve_->InvalidateActiveTarget();
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
}