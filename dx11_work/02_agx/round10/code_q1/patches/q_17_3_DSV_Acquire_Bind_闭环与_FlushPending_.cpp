// FlushPending() else 分支逐图元失败块（与上同口径）
            if (!BindAndDrawBatch(pending_[i]))
            {
                const bool deviceBroken = !device_ || !device_->Ready() || device_->CheckDeviceRemoved();
                if (deviceBroken) OnDeviceLost("BindAndDrawBatch failed");
                else if (vram_) { vram_->PullGpu(); (void)ResolveDepthSlotsIfDirtyLocked(); }
                for (size_t j = i; j < pending_.size(); ++j)
                {
                    if (cpu_) cpu_->Submit(pending_[j].batch);
                    ++fallbackCount_;
                }
                if (vram_) vram_->HostNewer().setAll();
                ++vramWriteEpoch_;
                InvalidateAllVramCachesLocked();
                drewOk = false;
                break;
            }