// === PATCH: ps2xRuntime/src/lib/gs/glhw/gs_gl_vram.cpp (完整替换 TryHarvestPresentReadback) ===
bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t sourceFbp,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels,
                                         bool *outCrossSourceDiscarded)
{
    if (outCrossSourceDiscarded != nullptr)
    {
        *outCrossSourceDiscarded = false;
    }
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        if (!slot.inFlight || slot.fence == nullptr)
        {
            return false;
        }
        // B7：跨源（fbp 已切换）旧槽立即销毁 fence 并清槽，同时通知 Present 本帧发生跨源切换
        if (slot.sourceFbp != sourceFbp)
        {
            gl.DeleteSync(slot.fence);
            slot.fence = nullptr;
            slot.inFlight = false;
            slot.width = 0u;
            slot.height = 0u;
            slot.sourceFbp = 0xFFFFFFFFu;
            if (outCrossSourceDiscarded != nullptr)
            {
                *outCrossSourceDiscarded = true;
            }
            return false;
        }

        GSGlEnum waitRes = gl.ClientWaitSync(slot.fence, 0u, 0ull);
        if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            waitRes = gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
            device_->CheckAndHandleContextLoss();
            return false;
        }

        outRgbaPixels.resize(byteCount);
        std::memcpy(outRgbaPixels.data(), mapped, byteCount);
        gl.UnmapBuffer(gs_gl_const::kPixelPackBuffer);
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);

        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
        slot.inFlight = false;

        outWidth = slot.width;
        outHeight = slot.height;
        stats_.gpuToHostBytes += byteCount;
        return true;
    };

    if (allowBlockingWait)
    {
        // 阻塞模式：收割本帧刚提交槽 ^1u；同步清理旧槽残留 fence 防泄漏
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
            staleSlot.width = 0u;
            staleSlot.height = 0u;
            staleSlot.sourceFbp = 0xFFFFFFFFu;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞模式：先尝试上一帧旧槽；旧槽未命中再探另一槽（同时清掉跨源残留 fence）
    PresentPboSlot &oldSlot = presentPbos_[presentWriteSlot_];
    if (harvestSlot(oldSlot, false))
    {
        return true;
    }
    PresentPboSlot &newSlot = presentPbos_[presentWriteSlot_ ^ 1u];
    return harvestSlot(newSlot, false);
}