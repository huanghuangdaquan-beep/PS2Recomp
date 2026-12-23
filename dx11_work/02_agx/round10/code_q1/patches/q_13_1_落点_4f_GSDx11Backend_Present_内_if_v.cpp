if (vram_)
        {
            // Q1：asyncPull 且非回放比对时走非阻塞异步回读；enableCompare/回放比对强制同步。
            const bool useAsyncPull = config_.asyncPull && !config_.enableCompare;
            if (config_.regionPresentPull)
            {
                const GSDx11PageSet dispPages = ComputeDisplayPages(displayRegs_);
                if (useAsyncPull) vram_->PullGpuMaskedAsync(dispPages);
                else vram_->PullGpuMasked(dispPages);
            }
            else
            {
                if (useAsyncPull) vram_->PullGpuAsync();
                else vram_->PullGpu();
            }
            if (device_ && !device_->Ready()) OnDeviceLost("Present device lost");

            // R6-D14：HW_RT (RTV/DSV) resolve 仅在装配且有脏/在途槽时触发；默认未装配，路径不变。
            if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
            {
                const bool ok = useAsyncPull
                                    ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                    : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                if (!ok) OnDeviceLost("Present hwrt resolve lost");
            }

            // Q5-①：Present 产出帧前将脏 DSV 槽同步回读并按 PS2 Z24 swizzle 写回 hostVram（保留高 8 位）；
            // 失败仅由 depthTarget_ 内部粘性回退至 CPU，绝不触发整卡 OnDeviceLost。
            (void)ResolveDepthSlotsIfDirtyLocked();

            // R7-1：异步回读、区域回读或仍存在脏 DSV 槽时不得清 gpuWroteSinceSync_；
            // 仅同步路径且排干后无在途槽、无残留脏页、无 DSV 脏槽才清标记。
            if (!useAsyncPull && !config_.regionPresentPull && !depthDsvDirty_ &&
                !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
            {
                gpuWroteSinceSync_ = false;
            }
        }