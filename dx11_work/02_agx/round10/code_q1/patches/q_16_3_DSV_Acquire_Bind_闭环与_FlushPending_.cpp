// 落点：FlushPending() 内两处绘制失败块替换（区分单模块粘性回退与整卡 OnDeviceLost）
            if (!BindAndDrawGroup(pending_, i, e - i))
            {
                const bool deviceBroken = !device_ || !device_->Ready() || device_->CheckDeviceRemoved();
                if (deviceBroken) OnDeviceLost("BindAndDrawGroup failed");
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