bool GSDx11Backend::ResolveDepthSlotsIfDirtyLocked() const noexcept
{
    // 仅在存在脏 DSV 槽且深度模块就绪时执行回读；模块粘性回退时不触发整卡 OnDeviceLost
    if (!depthDsvDirty_ || !depthTarget_ || !depthTarget_->Ready())
    {
        depthDsvDirty_ = false;
        return true;
    }
    const bool ok = depthTarget_->ResolveDirtySlotsToHostVram();
    depthDsvDirty_ = false;
    return ok;
}

void GSDx11Backend::InvalidateAllVramCachesLocked() noexcept
{
    clutMemoValid_ = false;
    if (clutState_) clutState_->InvalidateVramCache();
    if (nonIndexedTex_) nonIndexedTex_->InvalidateVramCache();
    if (depthTarget_) depthTarget_->InvalidateVramCache();
}