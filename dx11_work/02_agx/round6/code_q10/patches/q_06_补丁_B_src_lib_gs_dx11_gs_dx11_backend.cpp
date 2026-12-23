void GSDx11Backend::PullAllGpuToHost(const char *trigger, bool markHostNewer) noexcept
{
    if (!vram_ || !dxReady_ || deviceLost_) return;

    // 严格顺序 ①：先排干 UAV 在途异步槽与脏页，防止旧 UAV 帧倒灌覆盖后续 HW_RT resolve 结果
    vram_->PullGpu();
    if (device_ && !device_->Ready())
    {
        OnDeviceLost(trigger);
        return;
    }

    // 严格顺序 ②：再同步 resolve HW_RT (RTV/DSV) → staging → EVENT → hostVram_（不依赖 hostNewer_）
    if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync(trigger, *vram_, markHostNewer))
        {
            OnDeviceLost(trigger);
            return;
        }
    }
}

bool GSDx11Backend::TransitionHwRtToUav(const char *trigger) noexcept
{
    if (!dxReady_ || deviceLost_ || !vram_) return false;
    if (!hwRtResolve_ || (!hwRtResolve_->IsTargetActive() && !hwRtResolve_->HasDirtyOrInFlight()))
    {
        return true;
    }

    // UAV 回退分支纪律：① 同步 resolve RTV/DSV 回 host 并标脏对应页至 hostNewer_
    if (hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync(trigger, *vram_, /*markHostNewer=*/true))
        {
            OnDeviceLost(trigger);
            return false;
        }
    }

    // ② 解绑 RTV/DSV 并退出活跃 HW_RT 态
    if (ID3D11DeviceContext *ctx = device_ ? device_->Context() : nullptr; ctx != nullptr)
    {
        ctx->OMSetRenderTargets(0u, nullptr, nullptr);
    }
    hwRtResolve_->InvalidateActiveTarget();

    // ③ 显式 PushGpu() 把 resolve 回来的最新像素推回 gpuBuf_ 并同步 mirrorDirty_，再由后续 BindAndDraw 重绑 UAV
    vram_->PushGpu();
    return device_ && device_->Ready();
}

bool GSDx11Backend::ActivateHwTarget(const GSDx11HwRtTargetKey &key,
                                     ID3D11Texture2D *colorTex,
                                     ID3D11Texture2D *depthTex) noexcept
{
    if (!dxReady_ || deviceLost_ || !vram_ || !hwRtResolve_) return false;

    // 同目标直接复用：零 resolve、零 PushGpu，避免重复同步拖慢提交
    if (hwRtResolve_->IsTargetActive() && hwRtResolve_->ActiveKey() == key)
    {
        return true;
    }

    // FBP 切换纪律：① 旧目标有脏写或在途槽时先同步 resolve（内含清脏位，杜绝重复 resolve）
    if (hwRtResolve_->HasDirtyOrInFlight())
    {
        if (!hwRtResolve_->ResolveSync("FbpSwitch", *vram_, /*markHostNewer=*/true))
        {
            OnDeviceLost("FbpSwitch resolve failed");
            return false;
        }
        // ② 显式 PushGpu() 同步旧 FBP 像素至 gpuBuf_ 与 mirrorDirty_，彻底替代脆弱的 texOverlap 兜底
        vram_->PushGpu();
    }

    // ③ 切入新目标前排干残留 UAV 脏页，保证新 RTV 装载时与 gpuBuf_ 口径一致
    if (vram_->HasInFlightPull() || !vram_->GpuColorPages().isEmpty() || !vram_->GpuZPages().isEmpty())
    {
        vram_->PullGpu();
        if (device_ && !device_->Ready())
        {
            OnDeviceLost("FbpSwitch pre-pull device lost");
            return false;
        }
    }

    return hwRtResolve_->SetActiveTarget(key, colorTex, depthTex);
}