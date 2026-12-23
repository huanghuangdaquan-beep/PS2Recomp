// 落点 4c：UploadImage()（完整函数替换）
void GSDx11Backend::UploadImage(const uint8_t *data, uint32_t sizeBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    // R7-2：整图上传前先排干在途异步槽、GPU 脏页与 DSV 脏槽，避免旧 hostVram_ 覆写
    if (vram_ && dxReady_ && !deviceLost_ &&
        (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() ||
         !vram_->GpuZPages().isEmpty() || depthDsvDirty_))
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("UploadImage device lost");
    }
    if (cpu_) cpu_->UploadImage(data, sizeBytes);
    if (vram_) vram_->HostNewer().setAll();
    ++vramWriteEpoch_;
    InvalidateAllVramCachesLocked();
}