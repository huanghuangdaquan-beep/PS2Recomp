#include <cmath>

void GSGlVram::MarkRtDepthDirtyRect(GSGlRenderTarget &rt,
                                    uint32_t x0,
                                    uint32_t y0,
                                    uint32_t x1,
                                    uint32_t y1) noexcept
{
    if (rt.activeDepthSlot >= GSGlRenderTarget::kMaxDepthSlots || x1 <= x0 || y1 <= y0)
    {
        return;
    }
    GSGlDepthSlot &slot = rt.depthSlots[rt.activeDepthSlot];
    if (!slot.valid || slot.depthTex == 0u)
    {
        return;
    }

    const uint32_t cx0 = std::min(x0, rt.width);
    const uint32_t cy0 = std::min(y0, rt.height);
    const uint32_t cx1 = std::min(x1, rt.width);
    const uint32_t cy1 = std::min(y1, rt.height);
    if (cx1 <= cx0 || cy1 <= cy0)
    {
        return;
    }

    // zbp 为页单位，ComputeGsPagesForRect 首参为 block 单位（zbp * 32u）
    const GSGlPageSet zPages = ComputeGsPagesForRect(slot.zbp * 32u, rt.key.fbw, slot.zpsm, cx0, cy0, cx1, cy1);
    if (!slot.zDirtyPages.Any())
    {
        slot.dirtyMinX = cx0;
        slot.dirtyMinY = cy0;
        slot.dirtyMaxX = cx1;
        slot.dirtyMaxY = cy1;
    }
    else
    {
        slot.dirtyMinX = std::min(slot.dirtyMinX, cx0);
        slot.dirtyMinY = std::min(slot.dirtyMinY, cy0);
        slot.dirtyMaxX = std::max(slot.dirtyMaxX, cx1);
        slot.dirtyMaxY = std::max(slot.dirtyMaxY, cy1);
    }

    slot.zDirtyPages.UnionWith(zPages);
    gpuDepthNewer_.UnionWith(zPages);
    hostNewer_.Subtract(zPages);
}

void GSGlVram::DetachDepthAttachment(GSGlRenderTarget &rt) noexcept
{
    if (rt.activeDepthSlot == 0xFFFFFFFFu)
    {
        return;
    }
    // 设备丢失时仅更新主机状态，绝不再发 GL 调用
    if (device_ != nullptr && device_->IsReady() && rt.fbo != 0u)
    {
        const GSGlProcs &gl = device_->Procs();
        gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
        gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment, gs_gl_const::kTexture2D, 0u, 0);
    }
    rt.activeDepthSlot = 0xFFFFFFFFu;
}

bool GSGlVram::AttachDepthForZbp(GSGlRenderTarget &rt, uint32_t zbp, uint8_t zpsm)
{
    const GSGlProcs &gl = device_->Procs();

    // 1) 命中已知 (zbp, zpsm) 槽：仅重绑，零分配
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        GSGlDepthSlot &slot = rt.depthSlots[i];
        if (slot.valid && slot.zbp == zbp && slot.zpsm == zpsm && slot.depthTex != 0u)
        {
            slot.lastUsedTick = ++useTick_;
            if (rt.activeDepthSlot != i)
            {
                gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                                        gs_gl_const::kTexture2D, slot.depthTex, 0);
                rt.activeDepthSlot = i;
            }
            return true;
        }
    }

    // 2) 查找空闲槽
    uint32_t targetSlot = GSGlRenderTarget::kMaxDepthSlots;
    for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
    {
        if (!rt.depthSlots[i].valid)
        {
            targetSlot = i;
            break;
        }
    }

    // 3) 4 槽已满：LRU 复用前必须先将旧槽 Z 脏页回写 hostVram_
    if (targetSlot == GSGlRenderTarget::kMaxDepthSlots)
    {
        uint64_t oldestTick = ~0ull;
        targetSlot = 0u;
        for (uint32_t i = 0u; i < GSGlRenderTarget::kMaxDepthSlots; ++i)
        {
            if (rt.depthSlots[i].lastUsedTick < oldestTick)
            {
                oldestTick = rt.depthSlots[i].lastUsedTick;
                targetSlot = i;
            }
        }
        GSGlDepthSlot &evictSlot = rt.depthSlots[targetSlot];
        if (evictSlot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, evictSlot);
            // 回读结束后恢复绘制 FBO 绑定
            gl.BindFramebuffer(gs_gl_const::kFramebuffer, rt.fbo);
        }
        ++rt.depthSlotReuseCount;
        ++stats_.depthSlotReuses;
    }

    GSGlDepthSlot &slot = rt.depthSlots[targetSlot];
    if (slot.depthTex == 0u)
    {
        gl.GenTextures(1, &slot.depthTex);
        if (slot.depthTex == 0u)
        {
            return false;
        }
        gl.BindTexture(gs_gl_const::kTexture2D, slot.depthTex);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMinFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureMagFilter, kGlNearest);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapS, kGlClampToEdge);
        gl.TexParameteri(gs_gl_const::kTexture2D, kGlTextureWrapT, kGlClampToEdge);
        gl.TexImage2D(gs_gl_const::kTexture2D, 0, static_cast<GSGlInt>(kGlDepthComponent32F),
                      static_cast<GSGlSizei>(rt.width), static_cast<GSGlSizei>(rt.height), 0,
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);
        gl.BindTexture(gs_gl_const::kTexture2D, 0u);
    }

    slot.zbp = zbp;
    slot.zpsm = zpsm;
    slot.valid = true;
    slot.lastUsedTick = ++useTick_;
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;

    gl.FramebufferTexture2D(gs_gl_const::kFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    rt.activeDepthSlot = targetSlot;
    return true;
}

void GSGlVram::ResolveDepthSlotToHost(GSGlRenderTarget &rt, GSGlDepthSlot &slot)
{
    if (!slot.zDirtyPages.Any() || slot.depthTex == 0u ||
        device_ == nullptr || !device_->IsReady() || hostVram_ == nullptr)
    {
        return;
    }

    const uint32_t x0 = slot.dirtyMinX;
    const uint32_t y0 = slot.dirtyMinY;
    const uint32_t w = (slot.dirtyMaxX > x0) ? (std::min(rt.width, slot.dirtyMaxX) - x0) : 0u;
    const uint32_t h = (slot.dirtyMaxY > y0) ? (std::min(rt.height, slot.dirtyMaxY) - y0) : 0u;
    if (w == 0u || h == 0u)
    {
        slot.zDirtyPages.Clear();
        return;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t byteCount = w * h * static_cast<uint32_t>(sizeof(float));

    // 步骤 1：绑定 kReadFramebuffer 并挂接目标深度槽
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, slot.depthTex, 0);
    gl.PixelStorei(kGlPackAlignment, 4);

    bool readOk = false;
    if (enablePboReadback_ && stagingReadbackPbo_ != 0u)
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, stagingReadbackPbo_);
        if (stagingReadbackCapacity_ < byteCount)
        {
            gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(byteCount),
                          nullptr, gs_gl_const::kStreamRead);
            stagingReadbackCapacity_ = byteCount;
        }
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, nullptr);

        GSGlSync fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
        if (fence != nullptr)
        {
            gl.ClientWaitSync(fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            gl.DeleteSync(fence);
        }

        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped != nullptr)
        {
            EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, static_cast<const float *>(mapped));
            gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
            stats_.gpuToHostBytes += byteCount;
            readOk = true;
        }
        else
        {
            device_->CheckAndHandleContextLoss();
        }
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    }

    if (!readOk && !device_->IsDeviceLost())
    {
        // PBO 关闭或映射失败时的同步直读回退
        scratchDepth_.resize(static_cast<size_t>(w) * static_cast<size_t>(h));
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.ReadPixels(static_cast<GSGlInt>(x0), static_cast<GSGlInt>(y0),
                      static_cast<GSGlSizei>(w), static_cast<GSGlSizei>(h),
                      kGlDepthComponent, gs_gl_const::kFloat, scratchDepth_.data());
        EncodeFloatDepthRectToHostVram(rt, slot, x0, y0, w, h, scratchDepth_.data());
        stats_.gpuToHostBytes += byteCount;
    }

    // 步骤 2：恢复原 activeDepthSlot 附着（若无则解绑为 0），再解绑 kReadFramebuffer
    const GSGlUint restoreTex = (rt.activeDepthSlot < GSGlRenderTarget::kMaxDepthSlots &&
                                 rt.depthSlots[rt.activeDepthSlot].valid)
                                    ? rt.depthSlots[rt.activeDepthSlot].depthTex
                                    : 0u;
    gl.FramebufferTexture2D(gs_gl_const::kReadFramebuffer, kGlDepthAttachment,
                            gs_gl_const::kTexture2D, restoreTex, 0);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    // 步骤 3：推进 hostWriteEpoch_ 与逐页写序号，清深度脏页位
    ++hostWriteEpoch_;
    for (uint32_t p = 0u; p < kGsTotalPages; ++p)
    {
        if (slot.zDirtyPages.Test(p))
        {
            pageWriteEpoch_[p] = hostWriteEpoch_;
        }
    }
    gpuDepthNewer_.Subtract(slot.zDirtyPages);
    slot.zDirtyPages.Clear();
    slot.dirtyMinX = slot.dirtyMinY = slot.dirtyMaxX = slot.dirtyMaxY = 0u;
}

void GSGlVram::ResolveAllDirtyDepthSlotsForRt(GSGlRenderTarget &rt)
{
    for (GSGlDepthSlot &slot : rt.depthSlots)
    {
        if (slot.valid && slot.zDirtyPages.Any())
        {
            ResolveDepthSlotToHost(rt, slot);
        }
    }
}

void GSGlVram::EncodeFloatDepthRectToHostVram(const GSGlRenderTarget &rt,
                                              const GSGlDepthSlot &slot,
                                              uint32_t x0,
                                              uint32_t y0,
                                              uint32_t w,
                                              uint32_t h,
                                              const float *depthPixels)
{
    using namespace GSMem;
    const double zMax = (slot.zpsm == GS_PSM_Z16 || slot.zpsm == GS_PSM_Z16S)
                            ? 65535.0
                            : ((slot.zpsm == GS_PSM_Z24) ? 16777215.0 : 4294967295.0);
    const uint32_t zBw = std::max<uint32_t>(1u, rt.key.fbw);

    for (uint32_t row = 0u; row < h; ++row)
    {
        for (uint32_t col = 0u; col < w; ++col)
        {
            const float zf = std::clamp(depthPixels[static_cast<size_t>(row) * w + col], 0.0f, 1.0f);
            const uint32_t zInt = static_cast<uint32_t>(std::llround(static_cast<double>(zf) * zMax));
            const uint32_t gx = x0 + col;
            const uint32_t gy = y0 + row;
            switch (slot.zpsm)
            {
            case GS_PSM_Z32:
                WriteZ32(hostVram_, slot.zbp, zBw, gx, gy, zInt);
                break;
            case GS_PSM_Z24:
                WriteZ24(hostVram_, slot.zbp, zBw, gx, gy, zInt & 0x00FFFFFFu);
                break;
            case GS_PSM_Z16:
                WriteZ16(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            case GS_PSM_Z16S:
                WriteZ16S(hostVram_, slot.zbp, zBw, gx, gy, static_cast<uint16_t>(zInt & 0xFFFFu));
                break;
            default:
                break;
            }
        }
    }
}

void GSGlVram::PullGpuPagesToHost(const GSGlPageSet &neededPages)
{
    if (device_ == nullptr || !device_->IsReady() || !neededPages.Any())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Intersects(neededPages))
        {
            ResolveRenderTargetToHost(kv.second);
        }
        for (GSGlDepthSlot &slot : kv.second.depthSlots)
        {
            if (slot.valid && slot.zDirtyPages.Intersects(neededPages))
            {
                ResolveDepthSlotToHost(kv.second, slot);
            }
        }
    }
}

void GSGlVram::PullAllGpuDirtyToHost()
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return;
    }
    for (auto &kv : rtCache_)
    {
        if (kv.second.rtDirtyPages.Any())
        {
            ResolveRenderTargetToHost(kv.second);
        }
        ResolveAllDirtyDepthSlotsForRt(kv.second);
    }
}

bool GSGlVram::HasGpuDirtyOverlap(const GSGlPageSet &pages) const noexcept
{
    return gpuNewer_.Intersects(pages) || gpuDepthNewer_.Intersects(pages);
}