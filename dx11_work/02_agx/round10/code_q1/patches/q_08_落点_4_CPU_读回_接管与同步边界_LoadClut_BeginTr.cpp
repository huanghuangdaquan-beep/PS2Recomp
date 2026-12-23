// 落点 4a：LoadClut() 中 PullGpu 后补 DSV 脏槽回读（替换原 if (vram_ && dxReady_ && !deviceLost_) 块）
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("LoadClut device lost");
    }