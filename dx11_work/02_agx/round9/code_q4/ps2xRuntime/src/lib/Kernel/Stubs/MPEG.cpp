// -----------------------------------------------------------------------------
// 补丁段 2：替换 MpegFfmpegDecoder 的 feed / flush / sendPacket / receiveFrames / convertFrame
// 落点：ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp — class MpegFfmpegDecoder（含 #else 桩）
// -----------------------------------------------------------------------------
        struct MpegDecodeSink
        {
            std::deque<MpegDecodedFrame> *legacyFrames = nullptr;
            std::deque<MpegFrameOrderEntry> *frameOrder = nullptr;
            ps2x::MpegZeroCopyPipeline *zeroCopyPool = nullptr;
            MpegPerfCounters *perf = nullptr;
        };

#if PS2X_HAS_FFMPEG
        // 替换 MpegFfmpegDecoder::feed
        bool feed(const uint8_t *data, size_t size, MpegDecodeSink &sink, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return true;
            }
            // 运行期 DLL 探针防线：核心视频库缺失时直接返回 false，由上层走安全回退
            if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
            {
                return false;
            }
            if (!ensureInitialized())
            {
                return false;
            }

            const uint8_t *cursor = data;
            size_t remaining = size;
            int64_t parserPts = pts90k >= 0 ? pts90k : AV_NOPTS_VALUE;
            int64_t parserDts = dts90k >= 0 ? dts90k : AV_NOPTS_VALUE;
            while (remaining > 0)
            {
                uint8_t *packetData = nullptr;
                int packetSize = 0;
                const int chunk = static_cast<int>(std::min<size_t>(
                    remaining, static_cast<size_t>(std::numeric_limits<int>::max())));
                const int used = av_parser_parse2(
                    m_parser, m_codecCtx, &packetData, &packetSize,
                    cursor, chunk, parserPts, parserDts, 0);
                if (used < 0)
                {
                    std::cerr << "[MPEG] parser failed: " << ffmpegErrorString(used) << std::endl;
                    return false;
                }
                if (used == 0 && packetSize == 0)
                {
                    break;
                }

                cursor += used;
                remaining -= static_cast<size_t>(used);
                if (used > 0)
                {
                    parserPts = AV_NOPTS_VALUE;
                    parserDts = AV_NOPTS_VALUE;
                }
                if (packetSize > 0)
                {
                    if (!sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                    {
                        return false;
                    }
                }
            }
            return true;
        }

        // 替换 MpegFfmpegDecoder::flush
        bool flush(MpegDecodeSink &sink)
        {
            if (!m_initialized || m_drained)
            {
                return true;
            }
            if (!ps2x::getFfmpegRuntimeConfig().dllProbe.hasCoreVideo())
            {
                m_drained = true;
                return false;
            }
            if (m_parser)
            {
                uint8_t *packetData = nullptr;
                int packetSize = 0;
                (void)av_parser_parse2(
                    m_parser, m_codecCtx, &packetData, &packetSize,
                    nullptr, 0, AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
                if (packetSize > 0 && !sendPacket(packetData, static_cast<size_t>(packetSize), sink, m_parser->pts, m_parser->dts))
                {
                    return false;
                }
            }
            const int sendRet = avcodec_send_packet(m_codecCtx, nullptr);
            if (sendRet < 0 && sendRet != AVERROR_EOF)
            {
                std::cerr << "[MPEG] decoder flush failed: " << ffmpegErrorString(sendRet) << std::endl;
                return false;
            }
            const bool ok = receiveFrames(sink);
            m_drained = true;
            return ok;
        }

        // 替换 MpegFfmpegDecoder::sendPacket
        bool sendPacket(const uint8_t *data,
                        size_t size,
                        MpegDecodeSink &sink,
                        int64_t pts = AV_NOPTS_VALUE,
                        int64_t dts = AV_NOPTS_VALUE)
        {
            if (!data || size == 0)
            {
                return true;
            }

            av_packet_unref(m_packet);
            const int allocRet = av_new_packet(m_packet, static_cast<int>(size));
            if (allocRet < 0)
            {
                std::cerr << "[MPEG] failed to allocate packet: " << ffmpegErrorString(allocRet) << std::endl;
                return false;
            }
            std::memcpy(m_packet->data, data, size);
            m_packet->pts = pts;
            m_packet->dts = dts;

            int ret = avcodec_send_packet(m_codecCtx, m_packet);
            if (ret == AVERROR(EAGAIN))
            {
                if (!receiveFrames(sink))
                {
                    av_packet_unref(m_packet);
                    return false;
                }
                ret = avcodec_send_packet(m_codecCtx, m_packet);
            }
            av_packet_unref(m_packet);
            if (ret < 0 && ret != AVERROR(EAGAIN))
            {
                static uint32_t s_rejectedPacketLogCount = 0u;
                if (s_rejectedPacketLogCount < 32u)
                {
                    std::cerr << "[MPEG] decoder rejected packet, dropping: "
                              << ffmpegErrorString(ret) << std::endl;
                    ++s_rejectedPacketLogCount;
                }
                return true;
            }
            return receiveFrames(sink);
        }

        // 替换 MpegFfmpegDecoder::receiveFrames：优先进 4 槽 AVFrame 环形池；不支持或池满回退旧 RGBA 队列
        bool receiveFrames(MpegDecodeSink &sink)
        {
            while (true)
            {
                const int ret = avcodec_receive_frame(m_codecCtx, m_frame);
                if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                {
                    return true;
                }
                if (ret < 0)
                {
                    static uint32_t s_receiveErrorLogCount = 0u;
                    if (s_receiveErrorLogCount < 32u)
                    {
                        std::cerr << "[MPEG] decoder receive failed, dropping: "
                                  << ffmpegErrorString(ret) << std::endl;
                        ++s_receiveErrorLogCount;
                    }
                    return true;
                }

                const int width = m_frame->width;
                const int height = m_frame->height;
                const int repeatPict = std::max(0, m_frame->repeat_pict);
                const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                           ? m_frame->best_effort_timestamp
                                           : -1;
                const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE
                                           ? m_frame->pkt_dts
                                           : -1;

                const AVPixelFormat srcFmt = static_cast<AVPixelFormat>(m_frame->format);
                const bool zeroCopyEligible =
                    sink.zeroCopyPool != nullptr &&
                    sink.zeroCopyPool->enabled() &&
                    width > 0 && height > 0 &&
                    (srcFmt == AV_PIX_FMT_YUV420P || srcFmt == AV_PIX_FMT_YUVJ420P);

                // pushDecodedFrame 内部通过 av_frame_move_ref 移入 4 槽环形池，满时返回 false 不覆盖旧槽
                if (zeroCopyEligible && sink.zeroCopyPool->pushDecodedFrame(m_frame, pts90k, dts90k))
                {
                    sink.frameOrder->push_back(MpegFrameOrderEntry{true, width, height, repeatPict, pts90k});
                    if (sink.perf)
                    {
                        ++sink.perf->queuedZeroCopy;
                    }
                    av_frame_unref(m_frame);
                    continue;
                }

                // 开关关闭、像素格式不支持或单次 feed 突发超过 4 槽：无缝回退旧 RGBA 分配队列并保持 FIFO
                if (!convertFrame(*sink.legacyFrames))
                {
                    av_frame_unref(m_frame);
                    return false;
                }
                sink.frameOrder->push_back(MpegFrameOrderEntry{false, width, height, repeatPict, pts90k});
                if (sink.perf)
                {
                    ++sink.perf->queuedLegacyFallback;
                }
                av_frame_unref(m_frame);
            }
        }

        // 保留并完整列出 MpegFfmpegDecoder::convertFrame（作为旧路径与格式不支持回退）
        bool convertFrame(std::deque<MpegDecodedFrame> &frames)
        {
            const int width = m_frame->width;
            const int height = m_frame->height;
            const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
            if (width <= 0 || height <= 0 || srcFormat == AV_PIX_FMT_NONE)
            {
                return false;
            }

            if (!m_swsCtx ||
                m_swsWidth != width ||
                m_swsHeight != height ||
                m_swsFormat != srcFormat)
            {
                if (m_swsCtx)
                {
                    sws_freeContext(m_swsCtx);
                    m_swsCtx = nullptr;
                }
                m_swsCtx = sws_getContext(
                    width, height, srcFormat,
                    width, height, AV_PIX_FMT_RGBA,
                    SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!m_swsCtx)
                {
                    std::cerr << "[MPEG] failed to create FFmpeg scaler." << std::endl;
                    return false;
                }
                m_swsWidth = width;
                m_swsHeight = height;
                m_swsFormat = srcFormat;
            }

            MpegDecodedFrame decoded;
            decoded.width = width;
            decoded.height = height;
            decoded.repeatPict = std::max(0, m_frame->repeat_pict);
            decoded.pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                 ? m_frame->best_effort_timestamp
                                 : -1;
            decoded.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

            uint8_t *dstData[4] = {decoded.rgba.data(), nullptr, nullptr, nullptr};
            int dstLinesize[4] = {width * 4, 0, 0, 0};
            const int scaledRows = sws_scale(
                m_swsCtx, m_frame->data, m_frame->linesize, 0, height, dstData, dstLinesize);
            if (scaledRows <= 0)
            {
                std::cerr << "[MPEG] FFmpeg scaler produced no rows." << std::endl;
                return false;
            }

            frames.push_back(std::move(decoded));
            return true;
        }
#else
        class MpegFfmpegDecoder
        {
        public:
            bool feed(const uint8_t *, size_t, MpegDecodeSink &, int64_t = -1, int64_t = -1)
            {
                static bool s_warnedNoFfmpeg = false;
                if (!s_warnedNoFfmpeg)
                {
                    std::cerr << "[MPEG] runtime built without FFmpeg; MPEG video decode is disabled." << std::endl;
                    s_warnedNoFfmpeg = true;
                }
                return false;
            }
            bool flush(MpegDecodeSink &) { return true; }
            void reset() {}
        };
#endif

// -----------------------------------------------------------------------------
// 补丁段 3：替换 MpegPlaybackState / 时序计算 / 背压 / 喂流 / 帧上传与全部生命周期 stub
// -----------------------------------------------------------------------------
        struct MpegPlaybackState
        {
            uint32_t picturesServed = 0u;
            uint32_t width = 320u;
            uint32_t height = 240u;
            uint32_t decodeMode = 0u;
            uint32_t imageBufferAddr = 0u;
            bool sawInput = false;
            bool sawSequenceEnd = false;
            bool streamEnded = false;
            bool decoderFailed = false;
            uint64_t cdStreamGeneration = 0u;
            bool waitingForVideoSequenceHeader = true;
            std::vector<uint8_t> videoSequenceSyncBuffer;
            std::vector<uint8_t> pssBuffer;
            std::vector<uint32_t> pssGuestAddrs;
            std::deque<MpegDecodedFrame> decodedFrames;
            std::deque<MpegFrameOrderEntry> frameOrder;
            ps2x::MpegZeroCopyPipeline zeroCopyPool;
            std::vector<uint8_t> rgbaScratch; // 零拷贝转 RGBA 复用缓冲，消除每帧 heap 分配
            MpegPerfCounters perf;
            std::unique_ptr<MpegFfmpegDecoder> decoder;
            uint8_t frameRateCode = 0u;
            uint8_t frameRateExtensionN = 0u;
            uint8_t frameRateExtensionD = 0u;
            bool hasFrameRateExtension = false;
            std::vector<uint8_t> videoTimingScanBuffer;
            uint64_t pictureIntervalQ32 = kDefaultPictureIntervalQ32;
            uint64_t nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
            uint64_t presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
            int64_t firstPresentedPts90k = -1;
            uint64_t ptsPresentationBaseTickQ32 = 0u;

            MpegDecodeSink makeSink()
            {
                return MpegDecodeSink{&decodedFrames, &frameOrder, &zeroCopyPool, &perf};
            }

            void clearDecodedQueues()
            {
                zeroCopyPool.resetQueue();
                decodedFrames.clear();
                frameOrder.clear();
            }
        };

        uint64_t decodedFrameIntervalQ32(const MpegPlaybackState &playback,
                                         const MpegFrameOrderEntry &frame)
        {
            const uint64_t base = playback.pictureIntervalQ32 != 0u
                                      ? playback.pictureIntervalQ32
                                      : kDefaultPictureIntervalQ32;
            const uint64_t fields = static_cast<uint64_t>(2 + std::max(0, frame.repeatPict));
            return std::max(kPictureClockOne, (base * fields + 1u) / 2u);
        }

        uint64_t presentationTickForFrame(MpegPlaybackState &playback,
                                          const MpegFrameOrderEntry &frame,
                                          uint64_t currentTickQ32)
        {
            if (frame.pts90k < 0)
            {
                if (playback.nextPictureTickQ32 == std::numeric_limits<uint64_t>::max())
                {
                    playback.nextPictureTickQ32 = currentTickQ32;
                }
                return playback.nextPictureTickQ32;
            }
            if (playback.firstPresentedPts90k < 0)
            {
                playback.firstPresentedPts90k = frame.pts90k;
                playback.ptsPresentationBaseTickQ32 = currentTickQ32;
                return currentTickQ32;
            }
            const int64_t delta = mpegPtsDelta90k(playback.firstPresentedPts90k, frame.pts90k);
            if (delta >= 0)
            {
                return playback.ptsPresentationBaseTickQ32 + mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(delta));
            }
            const uint64_t backwards = mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(-delta));
            return playback.ptsPresentationBaseTickQ32 > backwards
                       ? playback.ptsPresentationBaseTickQ32 - backwards
                       : 0u;
        }

        void flushDecoderIfEnded(MpegPlaybackState &playback)
        {
            if (playback.streamEnded && playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
        }

        void feedElementaryStream(MpegPlaybackState &playback, const uint8_t *data, size_t size, int64_t pts90k = -1, int64_t dts90k = -1)
        {
            if (!data || size == 0)
            {
                return;
            }

            playback.sawInput = true;
            updateMpegPictureTiming(playback, data, size);
            if (playback.waitingForVideoSequenceHeader)
            {
                playback.videoSequenceSyncBuffer.insert(playback.videoSequenceSyncBuffer.end(), data, data + size);
                constexpr size_t kMaxVideoSequenceSyncBytes = 2u * 1024u * 1024u;
                if (playback.videoSequenceSyncBuffer.size() > kMaxVideoSequenceSyncBytes)
                {
                    const size_t keepFrom = playback.videoSequenceSyncBuffer.size() - 3u;
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(keepFrom));
                }

                const size_t sequenceHeader = findMpegSequenceHeader(
                    playback.videoSequenceSyncBuffer.data(),
                    playback.videoSequenceSyncBuffer.size());
                if (sequenceHeader == kStartCodeNotFound)
                {
                    return;
                }
                if (sequenceHeader != 0u)
                {
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(sequenceHeader));
                }

                data = playback.videoSequenceSyncBuffer.data();
                size = playback.videoSequenceSyncBuffer.size();
                if (playback.pictureIntervalQ32 == 0u)
                {
                    playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
                }
                playback.nextPictureTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.presentationEndTickQ32 = std::numeric_limits<uint64_t>::max();
                playback.firstPresentedPts90k = -1;
                playback.ptsPresentationBaseTickQ32 = 0u;
                playback.waitingForVideoSequenceHeader = false;
                playback.decoderFailed = false;
                playback.decoder.reset();
                playback.clearDecodedQueues();
            }

            if (containsMpegSequenceEnd(data, size))
            {
                playback.sawSequenceEnd = true;
                playback.cdStreamGeneration = g_mpeg_stub_state.cdStreamGeneration;
            }

            if (!playback.decoder)
            {
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();
            }

            MpegDecodeSink sink = playback.makeSink();
            if (!playback.decoder->feed(data, size, sink, pts90k, dts90k))
            {
                playback.decoder.reset();
                playback.waitingForVideoSequenceHeader = true;
                playback.videoSequenceSyncBuffer.clear();
                playback.decoderFailed = false;
                return;
            }

            playback.videoSequenceSyncBuffer.clear();
            flushDecoderIfEnded(playback);
        }

        // 4 槽环形池满即施加背压返回 0 字节，绝不覆盖未消费槽位
        bool mpegDemuxBackpressured(MpegPlaybackState &playback)
        {
            if (g_mpeg_stub_state.currentCdStreamEofSeen)
            {
                return false;
            }
            const bool poolFull = playback.zeroCopyPool.enabled() && playback.zeroCopyPool.isFull();
            const bool hit = poolFull || playback.frameOrder.size() >= kMaxDecodedPicturesAhead;
            if (hit)
            {
                ++playback.perf.backpressureHits;
            }
            return hit;
        }

        void writeRgbaBufferToGuest(uint8_t *rdram, uint32_t destAddr,
                                    const uint8_t *rgba, uint32_t width, uint32_t height)
        {
            if (!rdram || destAddr == 0u || !rgba || width == 0u || height == 0u)
            {
                return;
            }
            const uint32_t outWidth = align16(width);
            const uint32_t outHeight = align16(height);
            const uint32_t macroblockColumns = outWidth / 16u;

            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset =
                    static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }
                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        const uint32_t srcX = mbx * 16u + x;
                        if (srcX < width && y < height)
                        {
                            const uint8_t *src = rgba + (static_cast<size_t>(y) * static_cast<size_t>(width) + srcX) * 4u;
                            dst[x * 4u + 0u] = src[0u];
                            dst[x * 4u + 1u] = src[1u];
                            dst[x * 4u + 2u] = src[2u];
                            dst[x * 4u + 3u] = 0x80u;
                        }
                        else
                        {
                            dst[x * 4u + 0u] = 0u;
                            dst[x * 4u + 1u] = 0u;
                            dst[x * 4u + 2u] = 0u;
                            dst[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
            }
        }
    } // anonymous namespace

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
            const size_t framesBefore = playback.frameOrder.size();
            if (playback.decoder)
            {
                MpegDecodeSink sink = playback.makeSink();
                playback.decoder->flush(sink);
            }
            wakePictureWaiter = playback.frameOrder.size() != framesBefore ||
                                playback.streamEnded ||
                                playback.decoderFailed;
        }
        if (wakePictureWaiter)
        {
            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegClearRefBuff(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
            if (it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                // 清空未消费帧槽位，但不销毁预分配环形池
                it->second.clearDecodedQueues();
            }
        }
        static const uint32_t kRefGlobalAddrs[] = {
            0x171800u, 0x17180Cu, 0x171818u, 0x171804u, 0x171810u, 0x17181Cu};
        for (uint32_t addr : kRefGlobalAddrs)
        {
            uint8_t *p = getMemPtr(rdram, addr);
            if (!p)
                continue;
            uint32_t ptr = *reinterpret_cast<uint32_t *>(p);
            if (ptr != 0u)
            {
                uint8_t *q = getMemPtr(rdram, ptr + 0x28u);
                if (q)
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
            auto it = g_mpeg_stub_state.playbackByMpeg.find(mpegAddr);
            if (it != g_mpeg_stub_state.playbackByMpeg.end())
            {
                maybeEmitMpegPerfLog(mpegAddr, it->second.zeroCopyPool, it->second.perf, true);
                it->second.clearDecodedQueues();
            }
            g_mpeg_stub_state.callbacksByMpeg.erase(mpegAddr);
            g_mpeg_stub_state.playbackByMpeg.erase(mpegAddr);
        }
        runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_WAIT_DELETE);
        setReturnU32(ctx, 0u);
    }

    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        const uint32_t imageAddr = getRegU32(ctx, 5);
        uint32_t width = kStubMovieWidth;
        uint32_t height = kStubMovieHeight;
        uint32_t frameCount = 0u;
        bool haveFrame = false;
        bool convertedFromPool = false;
        MpegDecodedFrame legacyFrame;
        std::vector<uint8_t> poolRgbaOut;
        {
            std::unique_lock<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            if (playback.frameOrder.empty() &&
                !g_mpeg_stub_state.currentCdStreamEofSeen &&
                !playback.streamEnded &&
                !playback.decoderFailed)
            {
                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,
                    [rdram, runtime](R5900Context &resumeContext)
                    {
                        if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                        {
                            return;
                        }
                        sceMpegGetPicture(rdram, &resumeContext, runtime);
                    });
                return;
            }

            if (!playback.frameOrder.empty())
            {
                const uint64_t currentTick = runtime->eeScheduler().currentVSyncTick();
                const uint64_t currentTickQ32 = currentTick << 32u;
                const MpegFrameOrderEntry &nextMeta = playback.frameOrder.front();
                const uint64_t frameIntervalQ32 = decodedFrameIntervalQ32(playback, nextMeta);
                uint64_t presentationTargetQ32 = presentationTickForFrame(playback, nextMeta, currentTickQ32);

                if (currentTickQ32 > presentationTargetQ32 && currentTickQ32 - presentationTargetQ32 >= frameIntervalQ32)
                {
                    const uint64_t correction = currentTickQ32 - presentationTargetQ32;
                    presentationTargetQ32 = currentTickQ32;
                    if (nextMeta.pts90k >= 0 && playback.firstPresentedPts90k >= 0)
                    {
                        playback.ptsPresentationBaseTickQ32 += correction;
                    }
                    playback.nextPictureTickQ32 = currentTickQ32;
                }

                if (currentTickQ32 < presentationTargetQ32)
                {
                    const uint64_t eligibleTick = (presentationTargetQ32 + kPictureClockOne - 1u) >> 32u;
                    lock.unlock();
                    runtime->eeScheduler().waitVSync(
                        eligibleTick - 1u,
                        -1,
                        [rdram, runtime](R5900Context &resumeContext)
                        {
                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)
                            {
                                return;
                            }
                            sceMpegGetPicture(rdram, &resumeContext, runtime);
                        });
                    return;
                }

                const MpegFrameOrderEntry meta = playback.frameOrder.front();
                playback.frameOrder.pop_front();

                if (meta.fromZeroCopyPool)
                {
                    // 零拷贝路径：复用 SwsContext 缓存一次性转 RGBA 到复用缓冲，随后释放槽位
                    const size_t needBytes = static_cast<size_t>(meta.width) * static_cast<size_t>(meta.height) * 4u;
                    playback.rgbaScratch.resize(needBytes);
                    const bool ok = playback.zeroCopyPool.convertFrontToRgba32(
                        playback.rgbaScratch.data(), meta.width * 4, meta.width, meta.height, 0x80u);
                    playback.zeroCopyPool.popFront();
                    if (ok)
                    {
                        poolRgbaOut = playback.rgbaScratch;
                        convertedFromPool = true;
                        haveFrame = true;
                    }
                    else
                    {
                        ++playback.perf.convertFallbackFrames;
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
            {
                writeRgbaBufferToGuest(rdram, imageAddr, poolRgbaOut.data(), width, height);
            }
            else
            {
                writeRgbaBufferToGuest(rdram, imageAddr, legacyFrame.rgba.data(),
                                       static_cast<uint32_t>(legacyFrame.width),
                                       static_cast<uint32_t>(legacyFrame.height));
            }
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
            ++playback.perf.guestUploadFrames;
            playback.perf.guestUploadTotalUs += uploadUs;
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool, playback.perf, false);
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
        if (playback.frameOrder.empty())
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
        if (meta.fromZeroCopyPool && dst && dstBytes > 0u)
        {
            // YUV420P AVFrame 直接打包 16x16 Y + 8x8 Cb + 8x8 Cr，跳过 sws_scale 与 RGBA 转换
            raw8Ok = playback.zeroCopyPool.extractFrontRaw8(dst, dstBytes, mbX, mbY, reqMbW, reqMbH);
            playback.zeroCopyPool.popFront();
            playback.frameOrder.pop_front();
        }
        else if (!meta.fromZeroCopyPool && !playback.decodedFrames.empty())
        {
            // 未开启零拷贝或无 FFmpeg 回退：消费旧帧并填充中性灰防 guest 读脏内存
            playback.decodedFrames.pop_front();
            playback.frameOrder.pop_front();
            if (dst && dstBytes > 0u)
            {
                std::memset(dst, 0x80, dstBytes);
            }
            ++playback.perf.convertFallbackFrames;
        }

        if (raw8Ok)
        {
            const uint64_t uploadUs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count());
            ++playback.perf.guestUploadRaw8Frames;
            playback.perf.guestUploadTotalUs += uploadUs;
            playback.width = static_cast<uint32_t>(meta.width);
            playback.height = static_cast<uint32_t>(meta.height);
            playback.picturesServed += 1u;
            mpegGuestWrite32(rdram, mpegAddr + 0x00u, playback.width);
            mpegGuestWrite32(rdram, mpegAddr + 0x04u, playback.height);
            mpegGuestWrite32(rdram, mpegAddr + 0x08u, playback.picturesServed);
            maybeEmitMpegPerfLog(mpegAddr, playback.zeroCopyPool, playback.perf, false);
        }
        setReturnS32(ctx, 0);
    }

    void sceMpegGetPictureRAW8(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        handleGetPictureRaw8Common(rdram, ctx, runtime, false);
    }

    void sceMpegGetPictureRAW8xy(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        handleGetPictureRaw8Common(rdram, ctx, runtime, true);
    }

    void sceMpegIsEnd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        const uint32_t mpegAddr = getRegU32(ctx, 4);

        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        g_mpeg_stub_state.initialized = true;
        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        const bool producerEnded =
            g_mpeg_stub_state.currentCdStreamEofSeen &&
            playback.cdStreamGeneration == g_mpeg_stub_state.cdStreamGeneration;
        const bool ended = producerEnded &&
                           (playback.streamEnded || (playback.decoderFailed && playback.sawInput));
        const uint64_t presentationEnd = playback.presentationEndTickQ32;
        const uint64_t currentTickQ32 = runtime != nullptr
                                            ? (runtime->eeScheduler().currentVSyncTick() << 32u)
                                            : std::numeric_limits<uint64_t>::max();
        const bool presentationComplete =
            presentationEnd == std::numeric_limits<uint64_t>::max() ||
            currentTickQ32 >= presentationEnd;

        setReturnS32(ctx, (ended && playback.frameOrder.empty() && presentationComplete) ? 1 : 0);
    }

    void sceMpegIsRefBuffEmpty(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t mpegAddr = getRegU32(ctx, 4);
        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
        const MpegPlaybackState &playback = getPlaybackState(mpegAddr);
        setReturnS32(ctx, playback.frameOrder.empty() ? 1 : 0);
    }

    void sceMpegReset(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)runtime;
        const uint32_t param_1 = getRegU32(ctx, 4);
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(param_1);
            maybeEmitMpegPerfLog(param_1, playback.zeroCopyPool, playback.perf, true);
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
        if (!base)
        {
            return;
        }
        uint32_t inner = *reinterpret_cast<uint32_t *>(base + 0x40);
        if (inner == 0u)
            return;
        mpegGuestWrite32(rdram, param_1 + 0x00u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x04u, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08u, 0u);
        mpegGuestWrite32(rdram, inner + 0x00, 0u);
        mpegGuestWrite32(rdram, inner + 0x04, 0u);
        mpegGuestWrite32(rdram, inner + 0x08, 0u);
        mpegGuestWrite32(rdram, param_1 + 0x08, 0u);
        mpegGuestWrite32(rdram, inner + 0x80, 0xFFFFFFFFu);
        mpegGuestWrite32(rdram, inner + 0xAC, 0u);
        mpegGuestWrite32(rdram, 0x171904u, 0u);
    }