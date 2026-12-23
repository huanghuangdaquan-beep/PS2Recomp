bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode,
                                       uint32_t *outDecodedRows) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    const bool partialDecode = (rowsToDecode != nullptr && !rowsToDecode->fullFrame);
    const size_t expectedBytes = static_cast<size_t>(kHostFrameWidth) * kHostFrameHeight * 4u;
    if (!partialDecode || outPixels.size() != expectedBytes)
    {
        // 全帧解码或首帧槽未就绪：清零宿主缓冲，避免残留。
        outPixels.assign(expectedBytes, 0u);
    }

    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;
    uint32_t decodedRows = 0u;

    for (uint32_t y = 0; y < height; ++y)
    {
        // 行级跳过：未脏行直接保留持久槽中的上一帧 RGBA 内容。
        if (partialDecode && !rowsToDecode->TestRow(y))
            continue;
        ++decodedRows;

        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    if (outDecodedRows)
        *outDecodedRows = decodedRows;
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    ps2x::gs::cpu::GSDirtyDelta frameDirtyDelta;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        if (!m_capturedVram.empty() && (captureIsCurrent || behind))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
            if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
            {
                frameDirtyDelta = *m_capturedDirtyDelta;
                m_capturedDirtyDelta->Clear();
            }
        }
        else if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
        {
            // 非捕获路径：把之前未消费的捕获增量并入，防止同步/异步切换时漏脏行。
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    // snapshotBackend 仅作无状态 swizzle 解码器，权威簿记留在活后端 m_dirtyPresent 中。
    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));

    std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
    return snapshotBackend.PresentFromLocalMemory(
        shown,
        m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
        m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr,
        m_dirtyPresentReadEnabled);
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request,
                                                       ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache,
                                                       const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta,
                                                       bool enableDirtyRead)
{
    const auto t0 = std::chrono::steady_clock::now();
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
    (void)smode2;

    // 写侧簿记开启时，即便本帧回退全帧也先合入 delta，保证其余槽的脏状态持续累积不丢失。
    if (dirtyCache && dirtyDelta)
        dirtyCache->ApplyDirtyDelta(*dirtyDelta);

    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    uint32_t decodedRowsTotal = 0u;
    bool decodedFullFrame = true;

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          bool allowDirtySlot,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;

        auto tryCopyWithOptionalDirty = [&](const GSFrameReg &srcFrame,
                                            bool baseIsPages,
                                            uint32_t srcOx,
                                            uint32_t srcOy,
                                            std::vector<uint8_t> &dstPixels) -> bool
        {
            // 分派点：仅当 PS2X_CPU_DIRTY_PRESENT=1 且 PS2X_CPU_DIRTY_PRESENT_READ=1 时启用行级解码。
            if (enableDirtyRead && allowDirtySlot && dirtyCache && dirtyCache->IsEnabled())
            {
                ps2x::gs::cpu::GSCpuPresentCacheKey key{};
                key.fbp = baseIsPages ? GSInternal::framePageBaseToBlock(srcFrame.fbp) : srcFrame.fbp;
                key.fbw = srcFrame.fbw ? srcFrame.fbw : (kHostFrameWidth / 64u);
                key.psm = srcFrame.psm;
                key.alphaNormalize = preserveAlpha ? 0u : 1u;
                key.dualCrt = 0u;
                key.interlaceMode = interlaceMode;
                key.dbx = srcOx;
                key.dby = srcOy;
                key.width = width;
                key.height = height;
                key.hostWidth = kHostFrameWidth;
                key.hostHeight = kHostFrameHeight;
                key.bgcolor = request.bgcolor;
                key.pmode = request.pmode;

                ps2x::gs::cpu::GSDirtyScanlineMask rowsMask{};
                if (auto *slot = dirtyCache->BeginPresentSlot(key, rowsMask))
                {
                    uint32_t decRows = 0u;
                    if (!CopyFrameToHostRgba(srcFrame, width, height, slot->rgba, preserveAlpha, true,
                                             baseIsPages, srcOx, srcOy, &rowsMask, &decRows))
                    {
                        dirtyCache->AbortPresentSlot(slot);
                        return false;
                    }
                    // 解码写回 slot->rgba 成功后原子清位。
                    dirtyCache->CommitPresentSlot(slot);
                    decodedRowsTotal += decRows;
                    decodedFullFrame = rowsMask.fullFrame;
                    dstPixels = slot->rgba;
                    return true;
                }
            }
            // 旧全帧解码路径（默认分支，行为零改动）。
            uint32_t decRows = 0u;
            if (!CopyFrameToHostRgba(srcFrame, width, height, dstPixels, preserveAlpha, true,
                                     baseIsPages, srcOx, srcOy, nullptr, &decRows))
                return false;
            decodedRowsTotal += decRows;
            decodedFullFrame = true;
            return true;
        };

        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            tryCopyWithOptionalDirty(request.preferredSource, false, 0u, 0u, pixels))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !tryCopyWithOptionalDirty(displayFrame, true, origin.x, origin.y, pixels))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, height) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, height, candidatePixels, preserveAlpha, true, true, 0u, 0u))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, height) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                decodedFullFrame = true;
                break;
            }
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        // 双 CRT 合成保守走全帧解码（allowDirtySlot=false）。
        if (copySource(displayFrame1, origin1, width1, height1, false, true, false, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, false, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint8_t bgR = static_cast<uint8_t>(request.bgcolor);
            const uint8_t bgG = static_cast<uint8_t>(request.bgcolor >> 8u);
            const uint8_t bgB = static_cast<uint8_t>(request.bgcolor >> 16u);
            for (uint32_t y = 0; y < result.height; ++y)
                for (uint32_t x = 0; x < result.width; ++x)
                {
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    dst[0] = bgR;
                    dst[1] = bgG;
                    dst[2] = bgB;
                    dst[3] = pmode.alp;
                }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            const uint64_t elapsedNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            recordDirtyPresentStats(true, result.height, decodedRowsTotal, elapsedNs);
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, true, selected, result.pixels, result.usedPreferred))
        return {};
    // 单 CRT 路径 preserveAlpha=false 已在 CopyFrameToHostRgba 中把解码行 alpha 置 255，干净行沿用上帧 255。
    if (decodedFullFrame)
        normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    recordDirtyPresentStats(decodedFullFrame, result.height, decodedRowsTotal, elapsedNs);
    return result;
}