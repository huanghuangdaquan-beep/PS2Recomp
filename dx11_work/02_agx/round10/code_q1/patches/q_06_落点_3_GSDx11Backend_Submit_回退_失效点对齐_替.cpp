// 落点 3b：Submit() 内 if (!clutOk) 分支（完整替换该 if 块）
        if (!clutOk)
        {
            FlushPending();
            if (vram_) vram_->PullGpu();
            (void)ResolveDepthSlotsIfDirtyLocked();
            // R7-6：CLUT/索引纹理回退回拷后补设备粘性丢失检查。
            if (device_ && !device_->Ready()) OnDeviceLost("Submit clut fallback device lost");
            ++fallbackCount_;
            if (cpu_) cpu_->Submit(batch);
            if (vram_) vram_->HostNewer().setAll();
            ++vramWriteEpoch_;
            InvalidateAllVramCachesLocked();
            return;
        }