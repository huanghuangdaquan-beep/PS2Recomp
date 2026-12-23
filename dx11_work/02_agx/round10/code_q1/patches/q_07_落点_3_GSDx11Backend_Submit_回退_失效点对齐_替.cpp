// 落点 3c：Submit() 内 if (!texOk) 分支（完整替换该 if 块）
        if (!texOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            if (device_ && !device_->Ready()) OnDeviceLost("Submit direct-tex fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            InvalidateAllVramCachesLocked();
            return;
        }