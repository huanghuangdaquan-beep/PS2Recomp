生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 补全MPEG零拷贝解码与音频重采样流程
[Agent 状态] 实现MPEG零拷贝帧池与转换逻辑
[思考] 续写MPEG补丁清单第1部分
模型输出:
### 1. 补完 MPEG 零拷贝帧池补丁

=== FILE: ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp ===
```cpp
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
```

---

### 2. Audio swresample 挂接（`PS2X_AUDIO_SWR_RESAMPLE` 默认 0）

- **边界裁决**：`ps2xRuntime/src/lib/Kernel/Stubs/Audio.cpp` 仅做 `libsd` RPC/DMA 状态簿记，**零改动**，不改变 `sceSdRemote` 任何返回值语义；手写 VAG/ADPCM 解码、多路混音、4 点高斯插值、实时变调、ADSR/混响全部原样保留。
- **声道布局与帧计数口径**：输入/输出均为交织 `int16_t` PCM（`1` 声道 Mono / `2` 声道 Stereo L-R 交织）；有效输入样本按 `srcChannels` 向下对齐取整（`srcFrames = srcPcm.size() / srcChannels`），输出帧数为 `dstFrames = dstPcm.size() / dstChannels`，防止非整帧尾部导致声道错位。

=== FILE: ps2xRuntime/include/runtime/ps2_audio_output_remapper.h ===
```h
#pragma once

#include "runtime/ps2_audio_resampler.h"

#include <atomic>
#include <cstdint>
#include <vector>

namespace ps2x
{
    struct AudioRemapStats
    {
        uint64_t totalCalls = 0;
        uint64_t passThroughCalls = 0;
        uint64_t swrSuccessCalls = 0;
        uint64_t swrFallbackCalls = 0;
        uint64_t abVerifyPassed = 0;
        uint64_t abVerifyRejected = 0;
    };

    // 已解码/已混音 S16 PCM 宿主输出重映射器（仅做采样率与声道重映射，不替代手写解码与混音）。
    class Ps2AudioOutputRemapper
    {
    public:
        // 返回输出的音频帧数（每帧含 dstChannels 个 int16_t 样本）。
        static size_t remapMixedPcmS16(const std::vector<int16_t> &srcPcm,
                                       uint32_t srcRate, uint32_t srcChannels,
                                       uint32_t dstRate, uint32_t dstChannels,
                                       std::vector<int16_t> &dstPcm);

        static AudioRemapStats stats() noexcept;
        static void resetStats() noexcept;
    };
}
```

=== FILE: ps2xRuntime/src/lib/ps2_audio_output_remapper.cpp ===
```cpp
#include "runtime/ps2_audio_output_remapper.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace ps2x
{
    namespace
    {
        struct AtomicAudioRemapStats
        {
            std::atomic<uint64_t> totalCalls{0};
            std::atomic<uint64_t> passThroughCalls{0};
            std::atomic<uint64_t> swrSuccessCalls{0};
            std::atomic<uint64_t> swrFallbackCalls{0};
            std::atomic<uint64_t> abVerifyPassed{0};
            std::atomic<uint64_t> abVerifyRejected{0};
        };

        AtomicAudioRemapStats g_remapStats;

        // 校验静音异常（参考有声而 swr 静音）与立体声 L/R 交织异常
        bool detectSilenceOrInterleaveAnomaly(const std::vector<int16_t> &refPcm,
                                              const std::vector<int16_t> &swrPcm,
                                              uint32_t dstChannels) noexcept
        {
            if (refPcm.empty() || swrPcm.empty())
            {
                return !refPcm.empty();
            }
            const size_t n = std::min(refPcm.size(), swrPcm.size());
            double refEnergy = 0.0;
            double swrEnergy = 0.0;
            for (size_t i = 0; i < n; ++i)
            {
                const double r = static_cast<double>(refPcm[i]);
                const double s = static_cast<double>(swrPcm[i]);
                refEnergy += r * r;
                swrEnergy += s * s;
            }
            const double refRms = std::sqrt(refEnergy / static_cast<double>(n));
            const double swrRms = std::sqrt(swrEnergy / static_cast<double>(n));
            if (refRms > 32.0 && swrRms < 1.0)
            {
                return true;
            }
            if (dstChannels == 2u && n >= 4u)
            {
                double refL = 0.0, refR = 0.0, swrL = 0.0, swrR = 0.0;
                for (size_t i = 0; i + 1u < n; i += 2u)
                {
                    refL += std::abs(static_cast<double>(refPcm[i]));
                    refR += std::abs(static_cast<double>(refPcm[i + 1u]));
                    swrL += std::abs(static_cast<double>(swrPcm[i]));
                    swrR += std::abs(static_cast<double>(swrPcm[i + 1u]));
                }
                const double frames = static_cast<double>(n / 2u);
                if ((refL / frames > 32.0 && swrL / frames < 1.0) ||
                    (refR / frames > 32.0 && swrR / frames < 1.0))
                {
                    return true;
                }
            }
            return false;
        }
    }

    size_t Ps2AudioOutputRemapper::remapMixedPcmS16(const std::vector<int16_t> &srcPcm,
                                                    uint32_t srcRate, uint32_t srcChannels,
                                                    uint32_t dstRate, uint32_t dstChannels,
                                                    std::vector<int16_t> &dstPcm)
    {
        g_remapStats.totalCalls.fetch_add(1u, std::memory_order_relaxed);
        if (srcPcm.empty() || srcRate == 0u || srcChannels == 0u || dstRate == 0u || dstChannels == 0u)
        {
            dstPcm.clear();
            return 0u;
        }

        // 样本数按 srcChannels 整帧截齐，避免尾部半帧破坏声道交织
        const size_t alignedSrcSamples = (srcPcm.size() / srcChannels) * srcChannels;
        if (alignedSrcSamples == 0u)
        {
            dstPcm.clear();
            return 0u;
        }

        // 同采样率同声道直接零开销直通
        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            dstPcm.assign(srcPcm.begin(), srcPcm.begin() + static_cast<std::ptrdiff_t>(alignedSrcSamples));
            g_remapStats.passThroughCalls.fetch_add(1u, std::memory_order_relaxed);
            return alignedSrcSamples / dstChannels;
        }

        const std::vector<int16_t> *srcView = &srcPcm;
        std::vector<int16_t> alignedBuf;
        if (alignedSrcSamples != srcPcm.size())
        {
            alignedBuf.assign(srcPcm.begin(), srcPcm.begin() + static_cast<std::ptrdiff_t>(alignedSrcSamples));
            srcView = &alignedBuf;
        }

        const FfmpegRuntimeConfig &cfg = getFfmpegRuntimeConfig();
        const bool swrAllowed = cfg.audioSwrResample && cfg.dllProbe.hasCoreAudio();
        if (swrAllowed)
        {
            std::vector<int16_t> swrOut;
            if (Ps2AudioResampler::resampleS16(*srcView, srcRate, srcChannels, dstRate, dstChannels, swrOut))
            {
                const size_t alignedSwrSamples = (swrOut.size() / dstChannels) * dstChannels;
                swrOut.resize(alignedSwrSamples);

                // PS2X_AUDIO_SWR_AB_VERIFY=1（无 FFmpeg 或缺库时配置层强制 false）
                if (cfg.audioSwrAbVerify)
                {
                    std::vector<int16_t> refOut;
                    Ps2AudioResampler::resampleS16LinearReference(*srcView, srcRate, srcChannels, dstRate, dstChannels, refOut);
                    const AudioResampleAbMetrics ab = Ps2AudioResampler::verifyAb(refOut, swrOut);
                    const bool anomaly = detectSilenceOrInterleaveAnomaly(refOut, swrOut, dstChannels);
                    if (!ab.passed || anomaly)
                    {
                        g_remapStats.abVerifyRejected.fetch_add(1u, std::memory_order_relaxed);
                        g_remapStats.swrFallbackCalls.fetch_add(1u, std::memory_order_relaxed);
                        static std::atomic<uint32_t> s_abWarnCount{0u};
                        if (s_abWarnCount.fetch_add(1u, std::memory_order_relaxed) < 16u)
                        {
                            std::fprintf(stderr,
                                         "[Audio:SWR:AB] rejected (rmsDiff=%.2f maxDiff=%d anomaly=%d), using linear ref\n",
                                         ab.rmsDiff, ab.maxAbsDiff, anomaly ? 1 : 0);
                        }
                        dstPcm.swap(refOut);
                        return dstPcm.size() / dstChannels;
                    }
                    g_remapStats.abVerifyPassed.fetch_add(1u, std::memory_order_relaxed);
                }

                dstPcm.swap(swrOut);
                g_remapStats.swrSuccessCalls.fetch_add(1u, std::memory_order_relaxed);
                return dstPcm.size() / dstChannels;
            }
            g_remapStats.swrFallbackCalls.fetch_add(1u, std::memory_order_relaxed);
        }

        // 默认关、缺 swresample/avutil 或 swr 失败：回退手写线性重采样参考实现
        Ps2AudioResampler::resampleS16LinearReference(*srcView, srcRate, srcChannels, dstRate, dstChannels, dstPcm);
        const size_t alignedRefSamples = (dstPcm.size() / dstChannels) * dstChannels;
        dstPcm.resize(alignedRefSamples);
        return alignedRefSamples / dstChannels;
    }

    AudioRemapStats Ps2AudioOutputRemapper::stats() noexcept
    {
        AudioRemapStats s{};
        s.totalCalls = g_remapStats.totalCalls.load(std::memory_order_relaxed);
        s.passThroughCalls = g_remapStats.passThroughCalls.load(std::memory_order_relaxed);
        s.swrSuccessCalls = g_remapStats.swrSuccessCalls.load(std::memory_order_relaxed);
        s.swrFallbackCalls = g_remapStats.swrFallbackCalls.load(std::memory_order_relaxed);
        s.abVerifyPassed = g_remapStats.abVerifyPassed.load(std::memory_order_relaxed);
        s.abVerifyRejected = g_remapStats.abVerifyRejected.load(std::memory_order_relaxed);
        return s;
    }

    void Ps2AudioOutputRemapper::resetStats() noexcept
    {
        g_remapStats.totalCalls.store(0u, std::memory_order_relaxed);
        g_remapStats.passThroughCalls.store(0u, std::memory_order_relaxed);
        g_remapStats.swrSuccessCalls.store(0u, std::memory_order_relaxed);
        g_remapStats.swrFallbackCalls.store(0u, std::memory_order_relaxed);
        g_remapStats.abVerifyPassed.store(0u, std::memory_order_relaxed);
        g_remapStats.abVerifyRejected.store(0u, std::memory_order_relaxed);
    }
}
```

=== FILE: ps2xRuntime/src/lib/ps2_audio_output_hook.snippet.cpp ===
```cpp
// 落点：宿主音频输出文件（ps2_audio*.cpp）将已混音 SPU2 S16 PCM 送往 raylib AudioStream 前
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_audio_output_remapper.h"

void submitMixedSpu2PcmToHost(const std::vector<int16_t> &mixedS16,
                              uint32_t spu2SampleRate, uint32_t spu2Channels,
                              uint32_t hostSampleRate, uint32_t hostChannels)
{
    thread_local std::vector<int16_t> hostPcm;
    const size_t dstFrames = ps2x::Ps2AudioOutputRemapper::remapMixedPcmS16(
        mixedS16, spu2SampleRate, spu2Channels, hostSampleRate, hostChannels, hostPcm);
    if (dstFrames == 0u)
    {
        return;
    }
    // 录像开启时同步喂音频轨；未录像时为单次原子读空操作
    ps2x::GsCaptureHook::instance().onAudioPcmS16(hostPcm.data(), dstFrames);
    // 随后按原有逻辑提交 hostPcm.data() 与 dstFrames 至宿主音频设备（如 UpdateAudioStream）
}
```

---

### 3. 三后端 Present 录像/截图挂接（`PS2X_RECORD_MP4` / `PS2X_SCREENSHOT_DIR` 默认 0）

=== FILE: ps2xRuntime/include/runtime/gs/gs_capture_hook.h ===
```h
#pragma once

#include "runtime/gs/gs_backend.h"
#include "runtime/ps2_recorder.h"

#include <atomic>
#include <mutex>
#include <string>

namespace ps2x
{
    // 跨三后端（DX11 / GLHW / CPU）嵌套防重入守卫：
    // DX11 与 GLHW 内部可能委托 cpu_->Present()，仅最外层 Present() 触发一次抓屏提交。
    class GsCaptureHookScope
    {
    public:
        GsCaptureHookScope() noexcept;
        ~GsCaptureHookScope() noexcept;

        GsCaptureHookScope(const GsCaptureHookScope &) = delete;
        GsCaptureHookScope &operator=(const GsCaptureHookScope &) = delete;

        bool isOutermost() const noexcept { return m_isOutermost; }

    private:
        bool m_isOutermost = false;
    };

    // 统一录像与单帧截图协调器（线程安全、满 3 槽丢帧不阻塞 Present、析构自动冲刷 moov）。
    class GsCaptureHook
    {
    public:
        static GsCaptureHook &instance();

        // 仅在最外层 Present() 释放后端 mtx_ 之后调用。
        void onPresentFrame(const PresentationFrame &frame);

        // 可选音频轨投递（交织 S16 PCM）
        void onAudioPcmS16(const int16_t *pcm, size_t frameCount);

        // 请求在下一帧 Present 落盘单帧截图（explicitPath 为空时按 PS2X_SCREENSHOT_DIR 生成时间戳路径）
        void requestScreenshot(const std::string &explicitPath = {});

        // 显式停机冲刷（在 runtime 退出或销毁后端前调用，绝不在持有后端 mtx_ 时调用）
        void shutdown();

        RecorderStats recorderStats() const;

    private:
        GsCaptureHook() = default;
        ~GsCaptureHook();

        GsCaptureHook(const GsCaptureHook &) = delete;
        GsCaptureHook &operator=(const GsCaptureHook &) = delete;

        static int resolveFrameStrideBytes(const PresentationFrame &frame) noexcept;

        mutable std::mutex m_ctrlMutex;
        Ps2Recorder m_recorder;
        bool m_recordStartAttempted = false;
        std::atomic<bool> m_screenshotPending{false};
        std::string m_pendingScreenshotPath;
    };
}
```

=== FILE: ps2xRuntime/src/lib/gs/gs_capture_hook.cpp ===
```cpp
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_ffmpeg_config.h"

namespace ps2x
{
    namespace
    {
        thread_local uint32_t t_presentCaptureDepth = 0u;
    }

    GsCaptureHookScope::GsCaptureHookScope() noexcept
    {
        m_isOutermost = (t_presentCaptureDepth == 0u);
        ++t_presentCaptureDepth;
    }

    GsCaptureHookScope::~GsCaptureHookScope() noexcept
    {
        if (t_presentCaptureDepth > 0u)
        {
            --t_presentCaptureDepth;
        }
    }

    GsCaptureHook &GsCaptureHook::instance()
    {
        static GsCaptureHook s_instance;
        return s_instance;
    }

    GsCaptureHook::~GsCaptureHook()
    {
        shutdown();
    }

    int GsCaptureHook::resolveFrameStrideBytes(const PresentationFrame &frame) noexcept
    {
        // CPU 后端固定分配 640x512 RGBA 缓冲，宽度 < 640 时行步长仍为 640*4；
        // GLHW PBO 读回按实际宽高紧密打包，行步长为 width*4。
        constexpr uint32_t kCpuHostWidth = 640u;
        constexpr uint32_t kCpuHostHeight = 512u;
        if (frame.width < kCpuHostWidth &&
            frame.height <= kCpuHostHeight &&
            frame.pixels.size() == static_cast<size_t>(kCpuHostWidth) * kCpuHostHeight * 4u)
        {
            return static_cast<int>(kCpuHostWidth * 4u);
        }
        return static_cast<int>(frame.width * 4u);
    }

    void GsCaptureHook::onPresentFrame(const PresentationFrame &frame)
    {
        if (frame.width == 0u || frame.height == 0u || frame.pixels.empty())
        {
            return;
        }

        const FfmpegRuntimeConfig &cfg = getFfmpegRuntimeConfig();
        const bool wantScreenshot = m_screenshotPending.load(std::memory_order_acquire);
        const bool wantRecord = cfg.recordEnabled && cfg.dllProbe.hasCoreRecord();

        // 开箱默认全关时零锁快速返回
        if (!wantScreenshot && !wantRecord && !m_recorder.isRecording())
        {
            return;
        }

        const int width = static_cast<int>(frame.width);
        const int height = static_cast<int>(frame.height);
        const int strideBytes = resolveFrameStrideBytes(frame);
        if (frame.pixels.size() < static_cast<size_t>(height) * static_cast<size_t>(strideBytes))
        {
            return;
        }

        // 1. 懒启动后台录像（失败静默回退不录像；2C4T 编码线程已在 config 钳制至 [1, 2]）
        if (wantRecord && !m_recordStartAttempted)
        {
            std::lock_guard<std::mutex> lock(m_ctrlMutex);
            if (!m_recordStartAttempted)
            {
                m_recordStartAttempted = true;
                (void)m_recorder.startFromEnvIfEnabled(width, height, 60, 0u, 0u);
            }
        }

        // 2. 非阻塞投递录像帧（满 3 槽直接丢帧，绝不阻塞 Present）
        if (m_recorder.isRecording())
        {
            m_recorder.submitVideoFrameRgba(frame.pixels.data(), width, height, strideBytes);
        }

        // 3. 单帧截图（无 FFmpeg 或 PNG 失败自动回退无依赖 24-bit BMP）
        if (wantScreenshot)
        {
            std::string outPath;
            {
                std::lock_guard<std::mutex> lock(m_ctrlMutex);
                if (m_screenshotPending.exchange(false, std::memory_order_acq_rel))
                {
                    outPath = std::move(m_pendingScreenshotPath);
                    m_pendingScreenshotPath.clear();
                }
            }
            if (outPath.empty())
            {
                const std::string &dir = cfg.screenshotDir.empty() ? std::string("captures") : cfg.screenshotDir;
                const char *ext = cfg.dllProbe.hasCoreVideo() ? ".png" : ".bmp";
                outPath = Ps2Recorder::makeTimestampedPath(dir, ext);
            }
            (void)Ps2Recorder::saveScreenshotRgba(outPath, frame.pixels.data(), width, height, strideBytes);
        }
    }

    void GsCaptureHook::onAudioPcmS16(const int16_t *pcm, size_t frameCount)
    {
        if (m_recorder.isRecording() && pcm != nullptr && frameCount > 0u)
        {
            m_recorder.submitAudioPcmS16(pcm, frameCount);
        }
    }

    void GsCaptureHook::requestScreenshot(const std::string &explicitPath)
    {
        std::lock_guard<std::mutex> lock(m_ctrlMutex);
        m_pendingScreenshotPath = explicitPath;
        m_screenshotPending.store(true, std::memory_order_release);
    }

    void GsCaptureHook::shutdown()
    {
        std::lock_guard<std::mutex> lock(m_ctrlMutex);
        m_recorder.stop();
        m_recordStartAttempted = false;
        m_screenshotPending.store(false, std::memory_order_release);
        m_pendingScreenshotPath.clear();
    }

    RecorderStats GsCaptureHook::recorderStats() const
    {
        return m_recorder.stats();
    }
}
```

=== FILE: ps2xRuntime/src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSDx11Backend::Present 完整函数体：
PresentationFrame GSDx11Backend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame frame{};
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);
        if (dxReady_ && !deviceLost_)
        {
            FlushPending();
            if (vram_)
            {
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
                if (hwRtResolve_ && hwRtResolve_->HasDirtyOrInFlight())
                {
                    const bool ok = useAsyncPull
                                        ? hwRtResolve_->ResolveAsync("Present", *vram_)
                                        : hwRtResolve_->ResolveSync("Present", *vram_, /*markHostNewer=*/false);
                    if (!ok) OnDeviceLost("Present hwrt resolve lost");
                }
                if (!useAsyncPull && !config_.regionPresentPull &&
                    !vram_->HasInFlightPull() && vram_->GpuColorPages().isEmpty() && vram_->GpuZPages().isEmpty() &&
                    (!hwRtResolve_ || !hwRtResolve_->HasDirtyOrInFlight()))
                {
                    gpuWroteSinceSync_ = false;
                }
            }
            if (vertexRing_) vertexRing_->EndFrame();
            if (constRing_) constRing_->EndFrame();
        }
        frame = cpu_ ? cpu_->Present(request) : PresentationFrame{};
    } // 离开 mtx_ 后提交，避免与录像器控制锁形成锁序反转
    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(frame);
    }
    return frame;
}
```

=== FILE: ps2xRuntime/src/lib/gs/glhw/gs_gl_hw_backend.cpp ===
```cpp
// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSGlHwBackend::Present 完整函数体：
PresentationFrame GSGlHwBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;
    PresentationFrame result = [&]() -> PresentationFrame
    {
        std::lock_guard<std::recursive_mutex> lock(mtx_);

        if (IsFallbackOnlyLocked())
        {
            return cpu_->Present(request);
        }

        FlushPendingLocked();
        if (IsFallbackOnlyLocked())
        {
            return cpu_->Present(request);
        }

        const GSGlDisplayRect disp = ResolvePresentationRect(request);
        const GSGlPageSet dispPages = ComputeGsPagesForRect(disp.source.fbp * 32u,
                                                            std::max(1u, disp.source.fbw),
                                                            disp.source.psm,
                                                            0u,
                                                            0u,
                                                            disp.width,
                                                            disp.height);

        const bool gpuDirtyInDisplay = vram_->HasGpuDirtyOverlap(dispPages);
        const bool hostDirtyInDisplay = vram_->HasHostDirtyOverlap(dispPages);

        if (!gpuDirtyInDisplay)
        {
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        if (hostDirtyInDisplay || !cfg_.enablePboReadback ||
            (disp.source.psm != GS_PSM_CT32 && disp.source.psm != GS_PSM_CT24))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(dispPages);
            }
            else
            {
                OnDeviceLostLocked("Present mixed PullGpuPagesToHost MakeCurrent failed");
            }
            ++presentFrameCounter_;
            MaybeEmitDiagnosticsLocked();
            return cpu_->Present(request);
        }

        PresentationFrame frame{};
        bool harvested = false;
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (!guard.IsBound())
            {
                OnDeviceLostLocked("Present PBO MakeCurrent failed");
                return cpu_->Present(request);
            }

            GSGlRenderTarget *rt = vram_->AcquireRenderTarget(disp.source, disp.height);
            if (rt == nullptr)
            {
                vram_->PullGpuPagesToHost(dispPages);
                ++presentFrameCounter_;
                MaybeEmitDiagnosticsLocked();
                return cpu_->Present(request);
            }

            uint32_t outW = 0u;
            uint32_t outH = 0u;
            harvested = vram_->TryHarvestPresentReadback(false, disp.source.fbp, outW, outH, frame.pixels);
            const bool submitted = vram_->SubmitAsyncPresentReadback(*rt, disp.width, disp.height);

            if (!harvested && submitted && !cfg_.pboNonBlocking)
            {
                harvested = vram_->TryHarvestPresentReadback(true, disp.source.fbp, outW, outH, frame.pixels);
            }

            if (harvested)
            {
                frame.width = outW;
                frame.height = outH;
                frame.displayFbp = disp.displayFbp;
                frame.sourceFbp = disp.source.fbp;
                frame.usedPreferred = disp.usedPreferred;
            }
        }

        const auto frameWallAfterHarvest = std::chrono::steady_clock::now();
        (void)frameWallAfterHarvest;

        ++presentFrameCounter_;
        MaybeEmitDiagnosticsLocked();

        if (harvested && static_cast<bool>(frame))
        {
            return frame;
        }

        if (!cfg_.pboNonBlocking && !IsFallbackOnlyLocked() && vram_->HasGpuDirtyOverlap(dispPages))
        {
            GSGlScopedMakeCurrent guard(*ctx_);
            if (guard.IsBound())
            {
                vram_->PullGpuPagesToHost(dispPages);
            }
            else
            {
                OnDeviceLostLocked("Present PBO-fallback PullGpuPagesToHost MakeCurrent failed");
            }
        }
        return cpu_->Present(request);
    }(); // 释放 mtx_ 后再触发录像/截图，且收敛全部 5 个出口

    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

=== FILE: ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp ===
```cpp
// 顶部新增：#include "runtime/gs/gs_capture_hook.h"
// 替换 GSCpuBackend::Present 完整函数体：
PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    ps2x::GsCaptureHookScope captureScope;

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
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));

    PresentationFrame result{};
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        result = snapshotBackend.PresentFromLocalMemory(
            shown,
            m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
            m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr,
            m_dirtyPresentReadEnabled);
    } // 释放 m_presentCacheMutex 后再触发录像/截图

    // 仅当 CPU 后端为顶层后端时提交（被 DX11/GLHW 委托时由外层提交）
    if (captureScope.isOutermost())
    {
        ps2x::GsCaptureHook::instance().onPresentFrame(result);
    }
    return result;
}
```

---

### 4. 运行期探针与离线降级

=== FILE: ps2xRuntime/include/runtime/ps2_ffmpeg_config.h ===
```h
#pragma once

#include <cstdint>
#include <optional>
#include <string>

#ifndef PS2X_HAS_FFMPEG
#define PS2X_HAS_FFMPEG 0
#endif

namespace ps2x
{
    // 分库运行期 DLL 探针结果
    struct FfmpegDllProbeResult
    {
        bool compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
        bool avcodec = false;
        bool avformat = false;
        bool avutil = false;
        bool swscale = false;
        bool swresample = false;

        bool hasCoreIpu() const noexcept { return compiledWithFfmpeg && avcodec && avutil; }
        bool hasCoreVideo() const noexcept { return compiledWithFfmpeg && avcodec && avutil && swscale; }
        bool hasCoreAudio() const noexcept { return compiledWithFfmpeg && avutil && swresample; }
        bool hasCoreRecord() const noexcept { return compiledWithFfmpeg && avcodec && avformat && avutil && swscale; }
        bool allCoreReady() const noexcept { return hasCoreRecord() && swresample; }
    };

    struct FfmpegRuntimeConfig
    {
        FfmpegDllProbeResult dllProbe{};

        // ① IPU FFmpeg 快路径开关（PS2X_IPU_FFMPEG_DECODE，默认 0）
        bool ipuFfmpegDecode = false;
        // ① IPU 手写 vs FFmpeg 逐像素 A/B 对照开关（PS2X_IPU_FFMPEG_AB_VERIFY，默认 0）
        bool ipuFfmpegAbVerify = false;

        // ② MPEG 零拷贝帧池开关（PS2X_MPEG_ZERO_COPY，默认 0）
        bool mpegZeroCopy = false;
        // ② MPEG 性能诊断计数日志开关（PS2X_MPEG_PERF_LOG，默认 0）
        bool mpegPerfLog = false;

        // ③ 音频 libswresample 重采样开关（PS2X_AUDIO_SWR_RESAMPLE，默认 0）
        bool audioSwrResample = false;
        // ③ 音频重采样 A/B 校验开关（PS2X_AUDIO_SWR_AB_VERIFY，默认 0；无 FFmpeg 强制 false）
        bool audioSwrAbVerify = false;

        // ④ 录像开关与目标路径（PS2X_RECORD_MP4，默认 0）
        bool recordEnabled = false;
        std::string recordPath;
        // ④ 录像码率（PS2X_RECORD_BITRATE，默认 4 Mbps）
        int64_t recordBitrate = 4000000;
        // ④ 录像编码线程数（PS2X_RECORD_THREADS，2C4T 默认 1，钳制 [1, 2]）
        int recordThreads = 1;
        // ④ 截图落盘目录（PS2X_SCREENSHOT_DIR，默认 "captures"；无 FFmpeg 仍走 24-bit BMP）
        std::string screenshotDir = "captures";
    };

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();
    void reloadFfmpegRuntimeConfig();
    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult);
}
```

=== FILE: ps2xRuntime/src/lib/ps2_ffmpeg_config.cpp ===
```cpp
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cstdlib>
#include <mutex>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavcodec/version_major.h>
#include <libavformat/version_major.h>
#include <libavutil/version.h>
#include <libswresample/version_major.h>
#include <libswscale/version_major.h>
}
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ps2x
{
    namespace
    {
        std::mutex g_cfgMutex;
        FfmpegRuntimeConfig g_cfg{};
        bool g_cfgLoaded = false;
        std::optional<FfmpegDllProbeResult> g_probeOverride;

        std::string readEnvString(const char *name)
        {
            std::string out;
#ifdef _WIN32
            char *buf = nullptr;
            size_t len = 0;
            if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
            {
                out.assign(buf);
                std::free(buf);
            }
#else
            if (const char *v = std::getenv(name); v != nullptr)
            {
                out.assign(v);
            }
#endif
            return out;
        }

        bool parseEnvBool(const char *name, bool defaultVal = false)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            return v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON";
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultVal, int64_t minVal, int64_t maxVal)
        {
            const std::string v = readEnvString(name);
            if (v.empty())
            {
                return defaultVal;
            }
            char *end = nullptr;
            const long long parsed = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str())
            {
                return defaultVal;
            }
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        bool isForceMissingDll(const std::string &forceMissingCsv, const char *libName)
        {
            if (forceMissingCsv.empty())
            {
                return false;
            }
            if (forceMissingCsv == "all" || forceMissingCsv == "1")
            {
                return true;
            }
            return forceMissingCsv.find(libName) != std::string::npos;
        }

        bool probeSingleDll(const char *baseName, int majorVersion, const std::string &forceMissingCsv)
        {
            if (isForceMissingDll(forceMissingCsv, baseName))
            {
                return false;
            }
#if !PS2X_HAS_FFMPEG
            (void)majorVersion;
            return false;
#elif defined(_WIN32)
            std::string versioned = std::string(baseName) + "-" + std::to_string(majorVersion) + ".dll";
            std::string plain = std::string(baseName) + ".dll";
            const char *candidates[2] = {versioned.c_str(), plain.c_str()};
            for (const char *name : candidates)
            {
                if (GetModuleHandleA(name) != nullptr)
                {
                    return true;
                }
                HMODULE h = LoadLibraryExA(name, nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (h != nullptr)
                {
                    FreeLibrary(h);
                    return true;
                }
            }
            return false;
#else
            (void)majorVersion;
            return true;
#endif
        }

        FfmpegDllProbeResult runDllProbeLocked()
        {
            if (g_probeOverride.has_value())
            {
                return *g_probeOverride;
            }
            FfmpegDllProbeResult r{};
            r.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
            if (!r.compiledWithFfmpeg)
            {
                return r;
            }
            const std::string forceMissing = readEnvString("PS2X_FFMPEG_FORCE_MISSING_DLL");
#if PS2X_HAS_FFMPEG
            r.avcodec = probeSingleDll("avcodec", LIBAVCODEC_VERSION_MAJOR, forceMissing);
            r.avformat = probeSingleDll("avformat", LIBAVFORMAT_VERSION_MAJOR, forceMissing);
            r.avutil = probeSingleDll("avutil", LIBAVUTIL_VERSION_MAJOR, forceMissing);
            r.swscale = probeSingleDll("swscale", LIBSWSCALE_VERSION_MAJOR, forceMissing);
            r.swresample = probeSingleDll("swresample", LIBSWRESAMPLE_VERSION_MAJOR, forceMissing);
#else
            (void)forceMissing;
#endif
            return r;
        }

        FfmpegRuntimeConfig buildConfigLocked()
        {
            FfmpegRuntimeConfig cfg{};
            cfg.dllProbe = runDllProbeLocked();

            cfg.ipuFfmpegDecode = cfg.dllProbe.hasCoreIpu() && parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            cfg.ipuFfmpegAbVerify = cfg.ipuFfmpegDecode && parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);

            cfg.mpegZeroCopy = cfg.dllProbe.hasCoreVideo() && parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            cfg.mpegPerfLog = parseEnvBool("PS2X_MPEG_PERF_LOG", false);

            cfg.audioSwrResample = cfg.dllProbe.hasCoreAudio() && parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            cfg.audioSwrAbVerify = cfg.audioSwrResample && parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);

            const std::string recEnv = readEnvString("PS2X_RECORD_MP4");
            if (cfg.dllProbe.hasCoreRecord() && !recEnv.empty() && recEnv != "0" && recEnv != "false")
            {
                cfg.recordEnabled = true;
                cfg.recordPath = (recEnv == "1" || recEnv == "true" || recEnv == "on") ? std::string{} : recEnv;
            }
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const std::string shotDir = readEnvString("PS2X_SCREENSHOT_DIR");
            cfg.screenshotDir = (!shotDir.empty() && shotDir != "0") ? shotDir : "captures";
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfgLoaded)
        {
            g_cfg = buildConfigLocked();
            g_cfgLoaded = true;
        }
        return g_cfg;
    }

    void reloadFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }

    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult)
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        g_probeOverride = overrideResult;
        g_cfg = buildConfigLocked();
        g_cfgLoaded = true;
    }
}
```

=== FILE: cmake/CopyFfmpegDlls.cmake ===
```cmake
# 用法：cmake -DFFMPEG_BIN_DIR=<dir> -DOUTPUT_DIR=<dir> -DPS2X_STRICT_DLL_COPY=OFF -P cmake/CopyFfmpegDlls.cmake
if(NOT DEFINED OUTPUT_DIR OR OUTPUT_DIR STREQUAL "")
    message(FATAL_ERROR "[CopyFfmpegDlls] OUTPUT_DIR is required.")
endif()

if(NOT DEFINED PS2X_STRICT_DLL_COPY)
    if(DEFINED ENV{PS2X_STRICT_DLL_COPY} AND NOT "$ENV{PS2X_STRICT_DLL_COPY}" STREQUAL "" AND NOT "$ENV{PS2X_STRICT_DLL_COPY}" STREQUAL "0")
        set(PS2X_STRICT_DLL_COPY ON)
    else()
        set(PS2X_STRICT_DLL_COPY OFF)
    endif()
endif()

file(MAKE_DIRECTORY "${OUTPUT_DIR}")

# 1. GPL / 非自由污染库打包阶段硬阻断（任何模式均不可豁免）
set(_GPL_BLACKLIST_REGEX "(x264|x265|fdk[-_]?aac|postproc)")
set(_ALL_SRC_DLLS "")
if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
    file(GLOB _ALL_SRC_DLLS "${FFMPEG_BIN_DIR}/*.dll")
endif()
foreach(_dll IN LISTS _ALL_SRC_DLLS)
    get_filename_component(_name "${_dll}" NAME)
    string(TOLOWER "${_name}" _name_lower)
    if(_name_lower MATCHES "${_GPL_BLACKLIST_REGEX}")
        message(FATAL_ERROR "[CopyFfmpegDlls] GPL/non-free DLL blocked: ${_name}")
    endif()
endforeach()

# 2. 核心 5 库强校验（LGPL-2.1+）
set(_CORE_LIBS avcodec avformat avutil swscale swresample)
set(_MANIFEST_ENTRIES "")
set(_MISSING_CORE "")
foreach(_lib IN LISTS _CORE_LIBS)
    set(_matched "")
    if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
        file(GLOB _candidates "${FFMPEG_BIN_DIR}/${_lib}-*.dll" "${FFMPEG_BIN_DIR}/${_lib}.dll")
        list(SORT _candidates)
        if(_candidates)
            list(GET _candidates 0 _matched)
        endif()
    endif()
    if(_matched)
        get_filename_component(_fname "${_matched}" NAME)
        string(REGEX MATCH "[0-9]+" _ver "${_fname}")
        if(_ver STREQUAL "")
            set(_ver "unversioned")
        endif()
        file(COPY "${_matched}" DESTINATION "${OUTPUT_DIR}")
        list(APPEND _MANIFEST_ENTRIES
            "    {\"file\": \"${_fname}\", \"component\": \"${_lib}\", \"version\": \"${_ver}\", \"license\": \"LGPL-2.1-or-later\", \"status\": \"copied\"}")
    else()
        list(APPEND _MISSING_CORE "${_lib}")
        list(APPEND _MANIFEST_ENTRIES
            "    {\"file\": \"${_lib}-*.dll\", \"component\": \"${_lib}\", \"version\": \"unknown\", \"license\": \"LGPL-2.1-or-later\", \"status\": \"missing\"}")
    endif()
endforeach()

# 3. 附属 LGPL/MIT/BSD/zlib 依赖白名单 GLOB 拷贝
set(_AUX_PATTERNS
    "zlib*.dll:zlib"
    "bz2*.dll:BSD-like"
    "libbz2*.dll:BSD-like"
    "iconv*.dll:LGPL-2.1-or-later"
    "libiconv*.dll:LGPL-2.1-or-later"
    "lzma*.dll:PublicDomain/MIT"
    "liblzma*.dll:PublicDomain/MIT"
    "dav1d*.dll:BSD-2-Clause"
    "libvpx*.dll:BSD-3-Clause"
    "opus*.dll:BSD-3-Clause"
    "libopus*.dll:BSD-3-Clause"
    "ogg*.dll:BSD-3-Clause"
    "libogg*.dll:BSD-3-Clause"
    "vorbis*.dll:BSD-3-Clause"
    "libvorbis*.dll:BSD-3-Clause"
    "openh264*.dll:BSD-2-Clause"
    "libwinpthread*.dll:MIT"
    "libgcc_s_*.dll:GPL-3.0-with-GCC-exception"
    "libstdc++*.dll:GPL-3.0-with-GCC-exception"
)
if(DEFINED FFMPEG_BIN_DIR AND EXISTS "${FFMPEG_BIN_DIR}")
    foreach(_spec IN LISTS _AUX_PATTERNS)
        string(REPLACE ":" ";" _parts "${_spec}")
        list(GET _parts 0 _pat)
        list(GET _parts 1 _lic)
        file(GLOB _aux_files "${FFMPEG_BIN_DIR}/${_pat}")
        foreach(_f IN LISTS _aux_files)
            get_filename_component(_fname "${_f}" NAME)
            string(TOLOWER "${_fname}" _fname_lower)
            if(_fname_lower MATCHES "${_GPL_BLACKLIST_REGEX}")
                message(FATAL_ERROR "[CopyFfmpegDlls] GPL/non-free aux DLL blocked: ${_fname}")
            endif()
            string(REGEX MATCH "[0-9]+(\\.[0-9]+)*" _ver "${_fname}")
            if(_ver STREQUAL "")
                set(_ver "unknown")
            endif()
            file(COPY "${_f}" DESTINATION "${OUTPUT_DIR}")
            list(APPEND _MANIFEST_ENTRIES
                "    {\"file\": \"${_fname}\", \"component\": \"aux\", \"version\": \"${_ver}\", \"license\": \"${_lic}\", \"status\": \"copied\"}")
        endforeach()
    endforeach()
endif()

# 4. 写 ffmpeg_dll_manifest.json
string(JOIN ",\n" _MANIFEST_BODY ${_MANIFEST_ENTRIES})
file(WRITE "${OUTPUT_DIR}/ffmpeg_dll_manifest.json"
    "{\n  \"strict_mode\": ${PS2X_STRICT_DLL_COPY},\n  \"entries\": [\n${_MANIFEST_BODY}\n  ]\n}\n")

# 5. 核心缺失处理：默认 WARNING 降级不崩；STRICT=ON 时 FATAL_ERROR
if(_MISSING_CORE)
    string(JOIN ", " _MISSING_STR ${_MISSING_CORE})
    if(PS2X_STRICT_DLL_COPY)
        message(FATAL_ERROR "[CopyFfmpegDlls] Missing required core FFmpeg DLL(s): ${_MISSING_STR}")
    else()
        message(WARNING "[CopyFfmpegDlls] Missing core FFmpeg DLL(s): ${_MISSING_STR}. Runtime will degrade to hand-written/CPU fallback paths.")
    endif()
endif()
```

=== FILE: ps2xRuntime/tests/test_ffmpeg_degrade_offline.cpp ===
```cpp
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_audio_output_remapper.h"
#include "runtime/ps2_ffmpeg_config.h"
#include "runtime/ps2_mpeg_frame_pool.h"
#include "runtime/ps2_recorder.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>

static void setEnvVar(const char *k, const char *v)
{
#ifdef _WIN32
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1);
    else unsetenv(k);
#endif
}

int main()
{
    // 1. 全开关置 1 + 探针注入缺库（不删改磁盘真实 DLL）
    setEnvVar("PS2X_IPU_FFMPEG_DECODE", "1");
    setEnvVar("PS2X_IPU_FFMPEG_AB_VERIFY", "1");
    setEnvVar("PS2X_MPEG_ZERO_COPY", "1");
    setEnvVar("PS2X_AUDIO_SWR_RESAMPLE", "1");
    setEnvVar("PS2X_AUDIO_SWR_AB_VERIFY", "1");
    setEnvVar("PS2X_RECORD_MP4", "1");
    setEnvVar("PS2X_RECORD_THREADS", "8");
    setEnvVar("PS2X_SCREENSHOT_DIR", "test_captures_offline");

    ps2x::FfmpegDllProbeResult missingAll{};
    missingAll.compiledWithFfmpeg = true;
    ps2x::setFfmpegRuntimeProbeOverrideForTesting(missingAll);

    const auto &cfg = ps2x::getFfmpegRuntimeConfig();
    assert(!cfg.ipuFfmpegDecode);
    assert(!cfg.ipuFfmpegAbVerify);
    assert(!cfg.mpegZeroCopy);
    assert(!cfg.audioSwrResample);
    assert(!cfg.audioSwrAbVerify);
    assert(!cfg.recordEnabled);
    assert(cfg.recordThreads == 2); // 2C4T 上限钳制
    assert(cfg.screenshotDir == "test_captures_offline");

    // 2. 挂接点 ① MPEG 零拷贝池降级关闭
    ps2x::MpegZeroCopyPipeline pool;
    assert(!pool.enabled());
    assert(!pool.pushDecodedFrame(nullptr, 0, 0));

    // 3. 挂接点 ② Audio 回退手写线性参考，逐样本一致
    std::vector<int16_t> srcPcm(960 * 2);
    for (size_t i = 0; i < srcPcm.size(); ++i)
        srcPcm[i] = static_cast<int16_t>((i * 131) % 16000 - 8000);
    std::vector<int16_t> outPcm, refPcm;
    const size_t frames = ps2x::Ps2AudioOutputRemapper::remapMixedPcmS16(srcPcm, 48000, 2, 44100, 2, outPcm);
    ps2x::Ps2AudioResampler::resampleS16LinearReference(srcPcm, 48000, 2, 44100, 2, refPcm);
    assert(frames == refPcm.size() / 2u);
    assert(outPcm == refPcm);

    // 4. 挂接点 ③ Recorder 静默关闭 + 截图回退无依赖 24-bit BMP
    ps2x::Ps2Recorder rec;
    assert(!rec.startFromEnvIfEnabled(64, 64, 60));
    std::vector<uint8_t> rgba(64 * 64 * 4, 0x7Fu);
    rec.submitVideoFrameRgba(rgba.data(), 64, 64, 64 * 4);

    const std::string bmpPath = "test_captures_offline/degrade_check.bmp";
    std::filesystem::create_directories("test_captures_offline");
    assert(ps2x::Ps2Recorder::saveScreenshotRgba(bmpPath, rgba.data(), 64, 64, 64 * 4));
    std::ifstream ifs(bmpPath, std::ios::binary);
    char hdr[2] = {};
    ifs.read(hdr, 2);
    assert(hdr[0] == 'B' && hdr[1] == 'M');
    ifs.close();
    std::filesystem::remove_all("test_captures_offline");

    ps2x::setFfmpegRuntimeProbeOverrideForTesting(std::nullopt);
    std::fprintf(stderr, "[test_ffmpeg_degrade_offline] PASS\n");
    return 0;
}
```

---

### 5. 开关全集表

| 环境变量 / CMake 名 | 配置字段 | 默认值 | 读取落点 / 作用域 | 关闭或无 FFmpeg / 缺 DLL 时回退动作 |
| :--- | :--- | :--- | :--- | :--- |
| `PS2X_IPU_FFMPEG_DECODE` | `FfmpegRuntimeConfig::ipuFfmpegDecode` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `ps2_ipu_ffmpeg.cpp` | 走现有手写 IPU 解码路径 |
| `PS2X_IPU_FFMPEG_AB_VERIFY` | `FfmpegRuntimeConfig::ipuFfmpegAbVerify` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `ps2_ipu_ffmpeg.cpp` | 关闭 A/B 对照；缺 `avcodec`/`avutil` 强制 `false` |
| `PS2X_MPEG_ZERO_COPY` | `FfmpegRuntimeConfig::mpegZeroCopy` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `ps2_mpeg_frame_pool.cpp` / `MPEG.cpp` | 回退旧 `decodedFrames` RGBA 分配队列；无 FFmpeg 输出空白帧不崩 |
| `PS2X_MPEG_PERF_LOG` | `FfmpegRuntimeConfig::mpegPerfLog` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `MPEG.cpp` (`maybeEmitMpegPerfLog`) | 关闭周期诊断日志，零额外 I/O |
| `PS2X_AUDIO_SWR_RESAMPLE` | `FfmpegRuntimeConfig::audioSwrResample` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `ps2_audio_output_remapper.cpp` | 同采样率声道直通，否则回退 `resampleS16LinearReference`；手写解码/混音/高斯/ADSR 不动 |
| `PS2X_AUDIO_SWR_AB_VERIFY` | `FfmpegRuntimeConfig::audioSwrAbVerify` | `0` (`false`) | `ps2_ffmpeg_config.cpp` → `ps2_audio_output_remapper.cpp` | 无 FFmpeg/缺 `swresample` 强制 `false`；超差/静音/交织异常时采用手写参考输出 |
| `PS2X_RECORD_MP4` | `FfmpegRuntimeConfig::recordEnabled` / `recordPath` | `0` (`false` / `""`) | `ps2_ffmpeg_config.cpp` → `gs_capture_hook.cpp` / `ps2_recorder.cpp` | 不启动后台编码线程，三后端 `Present()` 零额外拷贝 |
| `PS2X_RECORD_BITRATE` | `FfmpegRuntimeConfig::recordBitrate` | `4000000` | `ps2_ffmpeg_config.cpp` → `ps2_recorder.cpp` | 钳制 `[250000, 50000000]`；未录像时忽略 |
| `PS2X_RECORD_THREADS` | `FfmpegRuntimeConfig::recordThreads` | `1`（钳制 `[1, 2]`） | `ps2_ffmpeg_config.cpp` → `ps2_recorder.cpp` | 针对 i3-4170 2C4T 强制钳制 `[1, 2]`；未录像时忽略 |
| `PS2X_SCREENSHOT_DIR` | `FfmpegRuntimeConfig::screenshotDir` | `0`（默认 `"captures"`） | `ps2_ffmpeg_config.cpp` → `gs_capture_hook.cpp` | 未请求截图不落盘；无 FFmpeg 触发截图回退无依赖 24-bit `.bmp` |
| `PS2X_STRICT_DLL_COPY` | CMake 变量 / env | `OFF` (`0`) | `cmake/CopyFfmpegDlls.cmake` | 缺核心 5 库输出 `WARNING` 降级不崩；`ON` 时 `FATAL_ERROR`（GPL 库始终硬阻断） |
| `PS2X_FFMPEG_FORCE_MISSING_DLL` | 离线探针过滤串 | `""` | `ps2_ffmpeg_config.cpp` (`probeSingleDll`) | 为空走真实 Windows DLL 探针；设为 `all` 或库名列表离线验证降级 |
WebChannel 会话已建立并关闭 (SID=FKqu52...2hpA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_b593247a089d1079 requestId=r_7906254bc0458012 responseId=rc_f35e73d41bb00e5e
生成遥测: 出 21.2K tok · 解码 163.7 t/s (峰值 269) · 端到端 141.9 t/s · 首字 14.4s · 总 148.9s
