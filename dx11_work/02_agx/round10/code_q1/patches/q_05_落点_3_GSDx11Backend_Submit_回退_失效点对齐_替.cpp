// 落点 3a：Submit() 内 if (!res.accepted) 分支（完整替换该 if 块）
    if (!res.accepted)
    {
        FlushPending();
        if (vram_) vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        // Q1：回退路径同步收割后检查设备粘性丢失，失败即走 OnDeviceLost 接管 CPU
        if (device_ && !device_->Ready()) OnDeviceLost("Submit fallback device lost");
        ++fallbackCount_;
        const size_t rIdx = static_cast<size_t>(res.reason);
        if (rIdx < rejectCounts_.size()) ++rejectCounts_[rIdx];
        if (cpu_) cpu_->Submit(batch);
        if (vram_) vram_->HostNewer().setAll(); // 保守标脏，防止漏传 CPU 回退像素
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
        return;
    }