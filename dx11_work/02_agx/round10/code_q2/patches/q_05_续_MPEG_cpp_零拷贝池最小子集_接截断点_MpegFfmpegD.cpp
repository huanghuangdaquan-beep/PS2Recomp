void enqueueMpegDecodedFrameForTesting(uint32_t mpegAddr)
    {
        constexpr int kTestFrameWidth = 16;
        constexpr int kTestFrameHeight = 16;
        MpegDecodedFrame frame;
        frame.width = kTestFrameWidth;
        frame.height = kTestFrameHeight;
        frame.rgba.resize(static_cast<size_t>(kTestFrameWidth * kTestFrameHeight * 4), 0x80u);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        playback.sawInput = true;
        playback.decodedFrames.push_back(std::move(frame));
        playback.frameOrder.push_back(MpegFrameOrderEntry{false, kTestFrameWidth, kTestFrameHeight, 0, -1});
    }

    void sceMpegFlush(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.queuedPictureCount();
            if (playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
            wakePictureWaiter = playback.queuedPictureCount() != framesBefore || playback.streamEnded || playback.decoderFailed;
        }
        if (wakePictureWaiter)
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        setReturnS32(ctx, 0);
    }

    void sceMpegAddBs(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);
        size_t copied = 0u;
        bool wakePictureWaiter = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            const size_t framesBefore = playback.queuedPictureCount();
            while (copied < byteCount)
            {
                const uint32_t curAddr = dataAddr + static_cast<uint32_t>(copied);
                const uint32_t offset = curAddr & PS2_RAM_MASK;
                const size_t chunk = std::min<size_t>(static_cast<size_t>(byteCount) - copied, PS2_RAM_SIZE - offset);
                const uint8_t *src = getConstMemPtr(rdram, curAddr);
                if (!src || chunk == 0u) break;
                feedElementaryStream(playback, src, chunk);
                copied += chunk;
            }
            wakePictureWaiter = playback.queuedPictureCount() != framesBefore || playback.streamEnded || playback.decoderFailed;
        }
        if (wakePictureWaiter)
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        setReturnS32(ctx, static_cast<int32_t>(copied));
    }

    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr); it != g_mpeg_stub_state.playbackByMpeg.end())
                it->second.clearDecodedQueues();
        }
        static const uint32_t kRefGlobalAddrs[] = {0x171800u, 0x17180Cu, 0x171818u, 0x171804u, 0x171810u, 0x17181Cu};
        for (uint32_t addr : kRefGlobalAddrs)
        {
            uint8_t *p = getMemPtr(rdram, addr);
            if (!p) continue;
            uint32_t ptr = *reinterpret_cast<uint32_t *>(p);
            if (ptr != 0u)
            {
                if (uint8_t *q = getMemPtr(rdram, ptr + 0x28u))
                    *reinterpret_cast<uint32_t *>(q) = 0u;
            }
        }
        setReturnU32(ctx, 1u);
    }

    void sceMpegDelete(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            if (auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr); it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                maybeEmitMpegPerfLog(mpegAddr, it->second.zeroCopyPool.get(), it->second.perf, true);
                it->second.clearDecodedQueues();
            }
            g_mpeg_stub_state.callbacksByMpeg.erase(mpegAddr);
            g_mpeg_stub_state.playbackByMpeg.erase(mpegAddr);
        }
        runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_WAIT_DELETE);
        setReturnU32(ctx, 0u);
    }

    void sceMpegDemuxPss(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t byteCount = getRegU32(ctx, 6);
        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u, decodedBefore = 0u, decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false, backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.queuedPictureCount();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestBytes(mpegAddr, playback, rdram, dataAddr, byteCount, callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.queuedPictureCount();
            traceIdx = g_mpeg_stub_state.demuxPssTraceCount++;
        }
        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPss:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr << std::dec
                              << " decoded=" << decodedCount << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
        }
        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegDemuxPssRing(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t dataAddr = getRegU32(ctx, 5);
        const uint32_t availableBytes = getRegU32(ctx, 6);
        const uint32_t ringBaseAddr = getRegU32(ctx, 7);
        const uint32_t ringSize = readAbiArg4(rdram, ctx);
        std::vector<MpegStreamCallbackEvent> callbackEvents;
        std::vector<uint32_t> completedMpegIds;
        size_t consumed = 0u, decodedBefore = 0u, decodedCount = 0u;
        uint32_t traceIdx = 0u;
        bool eofChanged = false, backpressured = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            decodedBefore = playback.queuedPictureCount();
            backpressured = mpegDemuxBackpressured(playback);
            if (!backpressured)
            {
                consumed = appendGuestRingBytes(mpegAddr, playback, rdram, dataAddr, availableBytes, ringBaseAddr, ringSize, callbackEvents);
                recordCdStreamBytesDemuxedUnlocked(consumed, completedMpegIds, eofChanged);
            }
            decodedCount = playback.queuedPictureCount();
            traceIdx = g_mpeg_stub_state.demuxRingTraceCount++;
        }
        if (backpressured)
        {
            if (traceIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    std::cerr << "[MPEG:DemuxPssRing:BACKPRESSURE] mpeg=0x" << std::hex << mpegAddr << std::dec
                              << " decoded=" << decodedCount << " avail=" << availableBytes << std::endl;
                });
            }
            setReturnS32(ctx, 0);
            return;
        }
        const bool currentStreamCompleted = std::find(completedMpegIds.begin(), completedMpegIds.end(), mpegAddr) != completedMpegIds.end();
        if (decodedCount != decodedBefore || eofChanged || currentStreamCompleted)
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        for (const uint32_t completedMpegId : completedMpegIds)
        {
            if (completedMpegId != mpegAddr)
                runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, completedMpegId, KE_OK);
        }
        dispatchStreamCallbacksUnlocked(rdram, ctx, runtime, callbackEvents);
        setReturnS32(ctx, static_cast<int32_t>(consumed));
    }

    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        uint32_t width = kStubMovieWidth, height = kStubMovieHeight, frameCount = 0u;
        bool haveFrame = false, convertedFromPool = false;
        MpegDecodedFrame legacyFrame;
        std::vector<uint8_t> poolRgbaOut;
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (!playback.hasQueuedPictures() &&
                !g_mpeg_stub_state.currentCdStreamEofSeen &&
                !playback.streamEnded &&
                !playback.decoderFailed)
            {
                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg, kMpegPictureWaitType, mpegAddr,
                    [rdram, runtime](R5900Context &resumeContext)
                    {
                        if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0) return;
                        sceMpegGetPicture(rdram, &resumeContext, runtime);
                    });
                return;
            }

            if (playback.hasQueuedPictures())
            {
                const uint64_t currentTickQ32 = runtime->eeScheduler().currentVSyncTick() << 32u;
                const MpegFrameOrderEntry &nextMeta = playback.frameOrder.front();
                const uint64_t frameIntervalQ32 = decodedFrameIntervalQ32(playback, nextMeta);
                uint64_t presentationTargetQ32 = presentationTickForFrame(playback, nextMeta, currentTickQ32);

                if (currentTickQ32 > presentationTargetQ32 && currentTickQ32 - presentationTargetQ32 >= frameIntervalQ32)
                {
                    const uint64_t correction = currentTickQ32 - presentationTargetQ32;
                    presentationTargetQ32 = currentTickQ32;
                    if (nextMeta.pts90k >= 0 && playback.firstPresentedPts90k >= 0)
                        playback.ptsPresentationBaseTickQ32 += correction;
                    playback.nextPictureTickQ32 = currentTickQ32;
                }
                if (currentTickQ32 < presentationTargetQ32)
                {
                    const uint64_t eligibleTick = (presentationTargetQ32 + kPictureClockOne - 1u) >> 32u;
                    lock.unlock();
                    runtime->eeScheduler().waitVSync(
                        eligibleTick - 1u, -1,
                        [rdram, runtime](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0) return;
                            sceMpegGetPicture(rdram, &resumeContext, runtime);
                        });
                    return;
                }

                const MpegFrameOrderEntry meta = playback.frameOrder.front();
                playback.frameOrder.pop_front();

                if (meta.fromZeroCopyPool && playback.zeroCopyPool)
                {
                    const size_t needBytes = static_cast<size_t>(meta.width) * static_cast<size_t>(meta.height) * 4u;
                    playback.rgbaScratch.resize(needBytes);
                    bool ok = playback.zeroCopyPool->convertFrontToRgba32(
                        playback.rgbaScratch.data(), meta.width * 4, meta.width, meta.height, 0x80u);
#if PS2X_HAS_FFMPEG
                    if (!ok)
                    {
                        // 转换失败时直接从队首 AVFrame 走旧 sws_getContext 兜底，不丢帧
                        ++playback.perf.convertFallbackFrames;
                        ok = fallbackConvertAvFrameToRgba(playback.zeroCopyPool->peekFront(), playback.rgbaScratch);
                    }
#endif
                    playback.zeroCopyPool->popFront();
                    if (ok)
                    {
                        std::swap(poolRgbaOut, playback.rgbaScratch); // 零拷贝移出，锁外写 RDRAM
                        convertedFromPool = true;
                        haveFrame = true;
                    }
                }
                else if (!playback.decodedFrames.empty())
                {
                    legacyFrame = std::move(playback.decodedFrames.front());
                    playback.decodedFrames.pop_front();
                    haveFrame = true;
                }

                playback.width = static_cast<uint32_t>(meta.width);
                playback.height = static_cast<uint32_t>(meta.height);
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
                playback.picturesServed += 1u;
                playback.nextPictureTickQ32 = presentationTargetQ32 + frameIntervalQ32;
                playback.presentationEndTickQ32 = playback.nextPictureTickQ32;
            }
            else
            {
                width = playback.width;
                height = playback.height;
                frameCount = playback.picturesServed;
            }
        }

        mpegGuestWrite32(rdram, mpegAddr + 0x00u, width);
        mpegGuestWrite32(rdram, mpegAddr + 0x04u, height);
        mpegGuestWrite32(rdram, mpegAddr + 0x08u, frameCount);
        if (uint8_t *base = getMemPtr(rdram, mpegAddr))
        {
            const uint32_t iVar1 = *reinterpret_cast<uint32_t *>(base + 0x40);
            if (uint8_t *inner = getMemPtr(rdram, iVar1))
            {
                *reinterpret_cast<uint32_t *>(inner + 0xb0) = 1;
                *reinterpret_cast<uint32_t *>(inner + 0xd8) = (getRegU32(ctx, 5) & 0x0FFFFFFFu) | 0x20000000u;
                *reinterpret_cast<uint32_t *>(inner + 0xe4) = getRegU32(ctx, 6);
                *reinterpret_cast<uint32_t *>(inner + 0xdc) = 0;
                *reinterpret_cast<uint32_t *>(inner + 0xe0) = 0;
            }
        }

        const auto t0 = std::chrono::steady_clock::now();
        if (haveFrame)
        {
            if (convertedFromPool)
                writeRgbaBufferToGuest(rdram, imageAddr, poolRgbaOut.data(), width, height);
            else
                writeRgbaBufferToGuest(rdram, imageAddr, legacyFrame.rgba.data(),
                                       static_cast<uint32_t>(legacyFrame.width), static_cast<uint32_t>(legacyFrame.height));
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }
        const uint64_t uploadUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());

        if (haveFrame)
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (convertedFromPool && playback.rgbaScratch.capacity() < poolRgbaOut.capacity())
                std::swap(playback.rgbaScratch, poolRgbaOut); // 归还容量，后续帧零堆分配
            ++playback.perf.guestUploadFrames;
            playback.perf.guestUploadTotalUs += uploadUs;
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool.get(), playback.perf, false);
        }
        setReturnS32(ctx, 0);
    }

    static void handleGetPictureRaw8Common(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, bool hasRegionArgs)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        const uint32_t mbX = hasRegionArgs ? getRegU32(ctx, 6) : 0u;
        const uint32_t mbY = hasRegionArgs ? getRegU32(ctx, 7) : 0u;
        const uint32_t mbW = hasRegionArgs ? readAbiArg4(rdram, ctx) : 0u;
        const uint32_t mbH = hasRegionArgs ? readStackArg(rdram, ctx, 0x14u) : 0u;

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        if (!playback.hasQueuedPictures())
        {
            setReturnS32(ctx, 0);
            return;
        }
        const MpegFrameOrderEntry meta = playback.frameOrder.front();
        const uint32_t reqMbW = (hasRegionArgs && mbW > 0u) ? mbW : (align16(static_cast<uint32_t>(meta.width)) / 16u);
        const uint32_t reqMbH = (hasRegionArgs && mbH > 0u) ? mbH : (align16(static_cast<uint32_t>(meta.height)) / 16u);
        const size_t dstBytes = static_cast<size_t>(reqMbW) * static_cast<size_t>(reqMbH) * 384u;
        uint8_t *dst = getMemPtr(rdram, imageAddr);

        const auto t0 = std::chrono::steady_clock::now();
        bool raw8Ok = false;
        if (meta.fromZeroCopyPool && playback.zeroCopyPool && dst && dstBytes > 0u)
        {
            raw8Ok = playback.zeroCopyPool->extractFrontRaw8(dst, dstBytes, mbX, mbY, reqMbW, reqMbH);
            playback.zeroCopyPool->popFront();
            playback.frameOrder.pop_front();
        }
        else if (!meta.fromZeroCopyPool && !playback.decodedFrames.empty())
        {
            playback.decodedFrames.pop_front();
            playback.frameOrder.pop_front();
            if (dst && dstBytes > 0u) std::memset(dst, 0x80, dstBytes);
            ++playback.perf.convertFallbackFrames;
        }
        else
        {
            playback.frameOrder.pop_front();
        }

        if (raw8Ok)
        {
            ++playback.perf.guestUploadRaw8Frames;
            playback.perf.guestUploadTotalUs += static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            playback.width = static_cast<uint32_t>(meta.width);
            playback.height = static_cast<uint32_t>(meta.height);
            playback.picturesServed += 1u;
            mpegGuestWrite32(rdram, mpegAddr + 0x00u, playback.width);
            mpegGuestWrite32(rdram, mpegAddr + 0x04u, playback.height);
            mpegGuestWrite32(rdram, mpegAddr + 0x08u, playback.picturesServed);
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool.get(), playback.perf, false);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegGetPictureRAW8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) { handleGetPictureRaw8Common(rdram, ctx, runtime, false); }
    void sceMpegGetPictureRAW8xy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime) { handleGetPictureRaw8Common(rdram, ctx, runtime, true); }

    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        const bool producerEnded = g_mpeg_stub_state.currentCdStreamEofSeen &&
                                   playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration;
        const bool ended = producerEnded && (playback.streamEnded || (playback.decoderFailed && playback.sawInput));
        const uint64_t presentationEnd = playback.presentationEndTickQ32;
        const uint64_t currentTickQ32 = runtime != nullptr ? (runtime->eeScheduler().currentVSyncTick() << 32u) : std::numeric_limits<uint64_t>::max();
        const bool presentationComplete = presentationEnd == std::numeric_limits<uint64_t>::max() || currentTickQ32 >= presentationEnd;
        setReturnS32(ctx, (ended && !playback.hasQueuedPictures() && presentationComplete) ? 1 : 0);
    }

    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram; (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        setReturnS32(ctx, getPlaybackState(mpegAddr).hasQueuedPictures() ? 0 : 1);
    }

    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t param_1 = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(param_1);
            maybeEmitMpegPerfLog(param_1, playback.zeroCopyPool.get(), playback.perf, true);
            playback.clearDecodedQueues();
            MpegPlaybackState resetState = makeFreshPlaybackStatePreservingConfig(playback);
            if (playback.streamEnded || playback.decoderFailed)
            {
                resetState.sawInput = true;
                resetState.streamEnded = true;
                resetState.cdStreamGeneration = playback.cdStreamGeneration;
            }
            playback = std::move(resetState);
        }
        uint8_t *base = getMemPtr(rdram, param_1);
        if (!base) return;
        uint32_t inner = *reinterpret_cast<uint32_t *>(base + 0x40);
        if (inner == 0u) return;
        mpegGuestWrite32(rdram, param_1 + 0x00u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x04u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08u, 0u);
        mpegGuestWrite32(rdram, inner + 0x00, 0u);
        mpegGuestWrite32(rdram, inner + 0x04, 0u);
        mpegGuestWrite32(rdram, inner + 0x08, 0u);
        mpegGuestWrite32(rdram, inner + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, inner + 0xAC, 0u);
        mpegGuestWrite32(rdram, 0x171904u, 0u);
    }