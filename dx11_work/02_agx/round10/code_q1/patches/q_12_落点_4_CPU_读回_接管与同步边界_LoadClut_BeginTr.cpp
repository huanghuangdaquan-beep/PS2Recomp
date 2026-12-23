// 落点 4e：Sync()（完整函数替换）
void GSDx11Backend::Sync(GSSyncReason reason)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    if (reason == GSSyncReason::Reset)
    {
        Reset();
        if (cpu_) cpu_->Sync(reason);
        return;
    }
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_ &&
        (reason == GSSyncReason::Finish || reason == GSSyncReason::LocalToHost ||
         reason == GSSyncReason::Presentation || reason == GSSyncReason::DebugReadback))
    {
        // R7-1 + Q5-①：存在在途异步槽、GPU 脏页或 DSV 脏槽时必须排干回读
        const bool needPull = gpuWroteSinceSync_ || depthDsvDirty_ || vram_->HasInFlightPull() ||
                              !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty();
        if (needPull)
        {
            vram_->PullGpu();
            // 复用 PullGpu 后的 GPU 顺序同步窗口，将脏 DSV 槽按 Z24 swizzle 回写 hostVram（保留高 8 位）
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("Sync device lost");
            if (!vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() &&
                vram_->GpuZPages().isEmpty() && !depthDsvDirty_)
            {
                gpuWroteSinceSync_ = false;
            }
        }
    }
    if (cpu_) cpu_->Sync(reason);
}