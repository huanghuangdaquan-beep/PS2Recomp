bool GSGlVram::SubmitAsyncPresentReadback(GSGlRenderTarget &rt, uint32_t width, uint32_t height)
{
    if (device_ == nullptr || !device_->IsReady() || width == 0u || height == 0u)
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();
    const uint32_t clampedW = std::min(width, rt.width);
    const uint32_t clampedH = std::min(height, rt.height);
    const uint32_t neededBytes = clampedW * clampedH * 4u;

    PresentPboSlot &slot = presentPbos_[presentWriteSlot_];
    const bool wasInFlight = slot.inFlight;
    if (slot.fence != nullptr)
    {
        gl.DeleteSync(slot.fence);
        slot.fence = nullptr;
    }
    slot.inFlight = false;

    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, rt.fbo);
    gl.ReadBuffer(gs_gl_const::kColorAttachment0);
    gl.PixelStorei(kGlPackAlignment, 4);

    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
    // 覆写仍在途槽或容量不足时 orphan 缓冲区，避免与 GPU 异步写入冲突
    if (slot.capacityBytes < neededBytes || wasInFlight)
    {
        gl.BufferData(gs_gl_const::kPixelPackBuffer, static_cast<GSGlSizeiptr>(neededBytes),
                      nullptr, gs_gl_const::kStreamRead);
        slot.capacityBytes = neededBytes;
    }

    gl.ReadPixels(0, 0, static_cast<GSGlSizei>(clampedW), static_cast<GSGlSizei>(clampedH),
                  gs_gl_const::kRgba, gs_gl_const::kUnsignedByte, nullptr);
    gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
    gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);

    slot.width = clampedW;
    slot.height = clampedH;
    slot.fence = gl.FenceSync(gs_gl_const::kSyncGpuCommandsComplete, 0u);
    slot.inFlight = (slot.fence != nullptr);
    // 立即推流命令队列，确保驱动推进 fence 信号
    gl.Flush();

    presentWriteSlot_ ^= 1u;
    ++stats_.pboReadbacks;
    return slot.inFlight;
}

bool GSGlVram::TryHarvestPresentReadback(bool allowBlockingWait,
                                         uint32_t &outWidth,
                                         uint32_t &outHeight,
                                         std::vector<uint8_t> &outRgbaPixels)
{
    if (device_ == nullptr || !device_->IsReady())
    {
        return false;
    }

    const GSGlProcs &gl = device_->Procs();

    auto cleanupAllFencesOnLoss = [&]() noexcept
    {
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, 0u);
        gl.BindFramebuffer(gs_gl_const::kReadFramebuffer, 0u);
        for (PresentPboSlot &s : presentPbos_)
        {
            if (s.fence != nullptr && gl.DeleteSync != nullptr)
            {
                gl.DeleteSync(s.fence);
                s.fence = nullptr;
            }
            s.inFlight = false;
            s.width = 0u;
            s.height = 0u;
        }
    };

    auto isSignaledNonBlocking = [&](GSGlSync fence) noexcept -> bool
    {
        if (gl.GetSynciv != nullptr)
        {
            GSGlInt status = static_cast<GSGlInt>(gs_gl_const::kUnsignaled);
            GSGlSizei len = 0;
            gl.GetSynciv(fence, gs_gl_const::kSyncStatus, 1, &len, &status);
            return (len == 1 && static_cast<GSGlEnum>(status) == gs_gl_const::kSignaled);
        }
        const GSGlEnum res = gl.ClientWaitSync(fence, 0u, 0ull);
        return (res == gs_gl_const::kAlreadySignaled || res == gs_gl_const::kConditionSatisfied);
    };

    auto harvestSlot = [&](PresentPboSlot &slot, bool blocking) -> bool
    {
        // 空槽或未在途绝不 Map，杜绝读空 PBO
        if (!slot.inFlight || slot.fence == nullptr || slot.width == 0u || slot.height == 0u)
        {
            return false;
        }

        if (!isSignaledNonBlocking(slot.fence))
        {
            if (!blocking)
            {
                return false;
            }
            ++stats_.pboSyncWaits;
            // 阻塞/回放比对路径：先 GPU 端 glWaitSync 保序，再 CPU 端 glClientWaitSync 保证主机读可见
            if (gl.WaitSync != nullptr)
            {
                gl.WaitSync(slot.fence, 0u, gs_gl_const::kTimeoutIgnored);
            }
            const GSGlEnum waitRes =
                gl.ClientWaitSync(slot.fence, gs_gl_const::kSyncFlushCommandsBit, kSyncWaitTimeoutNs);
            if (waitRes != gs_gl_const::kAlreadySignaled && waitRes != gs_gl_const::kConditionSatisfied)
            {
                if (waitRes == gs_gl_const::kWaitFailed)
                {
                    cleanupAllFencesOnLoss();
                    device_->MarkDeviceLost("Present PBO ClientWaitSync returned GL_WAIT_FAILED");
                }
                return false;
            }
        }

        const uint32_t byteCount = slot.width * slot.height * 4u;
        gl.BindBuffer(gs_gl_const::kPixelPackBuffer, slot.pbo);
        const void *mapped = gl.MapBufferRange(gs_gl_const::kPixelPackBuffer, 0,
                                               static_cast<GSGlSizeiptr>(byteCount), gs_gl_const::kMapReadBit);
        if (mapped == nullptr)
        {
            cleanupAllFencesOnLoss();
            if (!device_->CheckAndHandleContextLoss())
            {
                device_->MarkDeviceLost("Present PBO MapBufferRange returned nullptr");
            }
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
        PresentPboSlot &freshSlot = presentPbos_[presentWriteSlot_ ^ 1u];
        PresentPboSlot &staleSlot = presentPbos_[presentWriteSlot_];
        if (staleSlot.inFlight && staleSlot.fence != nullptr)
        {
            gl.DeleteSync(staleSlot.fence);
            staleSlot.fence = nullptr;
            staleSlot.inFlight = false;
        }
        return harvestSlot(freshSlot, true);
    }

    // 非阻塞双槽：优先收割上一帧旧槽，未就绪再探测本帧槽
    if (harvestSlot(presentPbos_[presentWriteSlot_], false))
    {
        return true;
    }
    return harvestSlot(presentPbos_[presentWriteSlot_ ^ 1u], false);
}