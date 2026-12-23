bool GSDx11Backend::ClearFramebuffer(const GSContext &context, uint32_t rgba)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // GPU 清屏路径未验默认关，一期直接走 CPU 权威实现
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        // CPU 写 VRAM 前先将脏 DSV 槽回读 hostVram，避免丢失先前的 Z24 写入
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("ClearFramebuffer device lost");
    }
    const bool ok = cpu_ ? cpu_->ClearFramebuffer(context, rgba) : false;
    if (ok && vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        // 对齐 CLUT / 非索引纹理 / 深度槽失效口径
        InvalidateAllVramCachesLocked();
    }
    return ok;
}

uint32_t GSDx11Backend::ConsumeLocalToHostBytes(uint8_t *dst, uint32_t maxBytes)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("ConsumeLocalToHost device lost");
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ConsumeLocalToHostBytes(dst, maxBytes) : 0u;
}

uint32_t GSDx11Backend::ReadVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    // R7-6：读回前先排空待提交批次，避免读到尚未落 GPU 的状态。
    const_cast<GSDx11Backend *>(this)->FlushPending();
    // v2/A4 + Q5-①：先 PullGpu 与回读脏 DSV 槽，再走 cpu_ 的 PS2 swizzle 地址解析
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend *>(this)->OnDeviceLost("ReadVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->Flush();
    return cpu_ ? cpu_->ReadVram(psm, base, bw, x, y) : 0u;
}

void GSDx11Backend::WriteVram(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value)
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) OnDeviceLost("WriteVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    // v2/A4：写路径经 cpu_ swizzle 落到 host VRAM，再整页标脏并统一失效所有纹理/深度缓存
    if (cpu_) cpu_->WriteVram(psm, base, bw, x, y, value);
    if (vram_)
    {
        vram_->HostNewer().setAll();
        ++vramWriteEpoch_;
        InvalidateAllVramCachesLocked();
    }
}

void GSDx11Backend::SnapshotVram(std::vector<uint8_t> &out) const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    const_cast<GSDx11Backend *>(this)->FlushPending();
    if (vram_ && dxReady_ && !deviceLost_)
    {
        vram_->PullGpu();
        (void)ResolveDepthSlotsIfDirtyLocked();
        if (device_ && !device_->Ready()) const_cast<GSDx11Backend *>(this)->OnDeviceLost("SnapshotVram device lost");
        if (!depthDsvDirty_) gpuWroteSinceSync_ = false;
    }
    if (cpu_) cpu_->SnapshotVram(out);
}