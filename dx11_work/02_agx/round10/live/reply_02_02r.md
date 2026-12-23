生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 完善MPEG零拷贝池与音频重采样集成
[Agent 状态] 补全MPEG零拷贝内存池逻辑
[Agent 状态] 集成音频重采样与交叉验证
[Agent 状态] 实现FFmpeg缺失降级检测
[Agent 状态] 复核截屏与录制逻辑一致性
[思考] 检查MpegFfmpegDecoder中断代码
模型输出:
# 续 ① MPEG.cpp 零拷贝池最小子集（接截断点 `MpegFfmpegDecoder::feed`）

> 注：`ps2_mpeg_frame_pool.{h,cpp}` 现有接口已满足需求，无需修改。以下从 `MpegFfmpegDecoder::feed` 截断处续完 `MpegFfmpegDecoder` 其余成员函数，再给出 `MpegPlaybackState` 与其余 stub 函数完整替换片段。

**落点 2（续）：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` — `MpegFfmpegDecoder` 续完至 `#endif`**
```cpp
                if (shouldLog && sink.frameOrder)
                {
                    PS2_IF_AGRESSIVE_LOGS({
                        std::cerr << "[MPEG:feed] inSize=" << size
                                  << " parsed=" << totalParsed
                                  << " packets=" << totalPacketsSent
                                  << " newFrames=" << (sink.frameOrder->size() - framesBefore)
                                  << " totalFrames=" << sink.frameOrder->size()
                                  << std::endl;
                    });
                }

                return true;
            }

            bool flush(MpegDecodeSink &sink)
            {
                if (!m_initialized || m_drained)
                    return true;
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
                        return false;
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

            void reset()
            {
                if (m_swsCtx) { sws_freeContext(m_swsCtx); m_swsCtx = nullptr; }
                if (m_frame) { av_frame_free(&m_frame); }
                if (m_packet) { av_packet_free(&m_packet); }
                if (m_codecCtx) { avcodec_free_context(&m_codecCtx); }
                if (m_parser) { av_parser_close(m_parser); m_parser = nullptr; }
                m_swsWidth = 0;
                m_swsHeight = 0;
                m_swsFormat = AV_PIX_FMT_NONE;
                m_initialized = false;
                m_drained = false;
            }

        private:
            bool ensureInitialized()
            {
                if (m_initialized)
                    return true;
                configureFfmpegLogLevel();
                const AVCodec *codec = avcodec_find_decoder(AV_CODEC_ID_MPEG2VIDEO);
                if (!codec)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-2 decoder not found." << std::endl;
                    return false;
                }
                m_parser = av_parser_init(AV_CODEC_ID_MPEG2VIDEO);
                if (!m_parser)
                {
                    std::cerr << "[MPEG] FFmpeg MPEG-video parser not found." << std::endl;
                    return false;
                }
                m_codecCtx = avcodec_alloc_context3(codec);
                m_frame = av_frame_alloc();
                m_packet = av_packet_alloc();
                if (!m_codecCtx || !m_frame || !m_packet)
                {
                    std::cerr << "[MPEG] failed to allocate FFmpeg decoder state." << std::endl;
                    reset();
                    return false;
                }
                m_codecCtx->thread_count = 1;
                m_codecCtx->pkt_timebase = AVRational{1, 90000};
                m_codecCtx->skip_frame = AVDISCARD_DEFAULT;
                m_codecCtx->err_recognition = 0;
                const int ret = avcodec_open2(m_codecCtx, codec, nullptr);
                if (ret < 0)
                {
                    std::cerr << "[MPEG] failed to open MPEG decoder: " << ffmpegErrorString(ret) << std::endl;
                    reset();
                    return false;
                }
                m_initialized = true;
                m_drained = false;
                return true;
            }

            bool sendPacket(const uint8_t *data, size_t size, MpegDecodeSink &sink,
                            int64_t pts = AV_NOPTS_VALUE, int64_t dts = AV_NOPTS_VALUE)
            {
                if (!data || size == 0)
                    return true;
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
                        std::cerr << "[MPEG] decoder rejected packet, dropping: " << ffmpegErrorString(ret) << std::endl;
                        ++s_rejectedPacketLogCount;
                    }
                    return true;
                }
                return receiveFrames(sink);
            }

            bool receiveFrames(MpegDecodeSink &sink)
            {
                while (true)
                {
                    const int ret = avcodec_receive_frame(m_codecCtx, m_frame);
                    if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF)
                        return true;
                    if (ret < 0)
                    {
                        static uint32_t s_receiveErrorLogCount = 0u;
                        if (s_receiveErrorLogCount < 32u)
                        {
                            std::cerr << "[MPEG] decoder receive failed, dropping: " << ffmpegErrorString(ret) << std::endl;
                            ++s_receiveErrorLogCount;
                        }
                        return true;
                    }

                    const int width = m_frame->width;
                    const int height = m_frame->height;
                    const int repeatPict = std::max(0, m_frame->repeat_pict);
                    const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE ? m_frame->best_effort_timestamp : -1;
                    const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE ? m_frame->pkt_dts : -1;
                    const AVPixelFormat srcFmt = static_cast<AVPixelFormat>(m_frame->format);

                    // avcodec_receive_frame 已按显示序（PTS）输出；优先进 4 槽零拷贝池（av_frame_move_ref），
                    // 池不可用/格式非 YUV420P/突发超 4 槽时返回 false，自动回退旧 rgba vector 队列且维持严格 FIFO。
                    const bool zeroCopyEligible =
                        sink.zeroCopyPool != nullptr &&
                        sink.zeroCopyPool->enabled() &&
                        width > 0 && height > 0 &&
                        (srcFmt == AV_PIX_FMT_YUV420P || srcFmt == AV_PIX_FMT_YUVJ420P);

                    if (zeroCopyEligible && sink.zeroCopyPool->pushDecodedFrame(m_frame, pts90k, dts90k))
                    {
                        sink.frameOrder->push_back(MpegFrameOrderEntry{true, width, height, repeatPict, pts90k});
                        if (sink.perf) ++sink.perf->queuedZeroCopy;
                        av_frame_unref(m_frame);
                        continue;
                    }

                    if (!convertFrame(*sink.legacyFrames))
                    {
                        av_frame_unref(m_frame);
                        return false;
                    }
                    sink.frameOrder->push_back(MpegFrameOrderEntry{false, width, height, repeatPict, pts90k});
                    if (sink.perf) ++sink.perf->queuedLegacyFallback;
                    av_frame_unref(m_frame);
                }
            }

            bool convertFrame(std::deque<MpegDecodedFrame> &frames)
            {
                const int width = m_frame->width;
                const int height = m_frame->height;
                const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
                if (width <= 0 || height <= 0 || srcFormat == AV_PIX_FMT_NONE)
                    return false;
                if (!m_swsCtx || m_swsWidth != width || m_swsHeight != height || m_swsFormat != srcFormat)
                {
                    if (m_swsCtx) { sws_freeContext(m_swsCtx); m_swsCtx = nullptr; }
                    m_swsCtx = sws_getContext(width, height, srcFormat, width, height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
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
                decoded.pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE ? m_frame->best_effort_timestamp : -1;
                decoded.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);
                uint8_t *dstData[4] = {decoded.rgba.data(), nullptr, nullptr, nullptr};
                int dstLinesize[4] = {width * 4, 0, 0, 0};
                if (sws_scale(m_swsCtx, m_frame->data, m_frame->linesize, 0, height, dstData, dstLinesize) <= 0)
                {
                    std::cerr << "[MPEG] FFmpeg scaler produced no rows." << std::endl;
                    return false;
                }
                frames.push_back(std::move(decoded));
                return true;
            }

            AVCodecParserContext *m_parser = nullptr;
            AVCodecContext *m_codecCtx = nullptr;
            AVFrame *m_frame = nullptr;
            AVPacket *m_packet = nullptr;
            SwsContext *m_swsCtx = nullptr;
            int m_swsWidth = 0;
            int m_swsHeight = 0;
            AVPixelFormat m_swsFormat = AV_PIX_FMT_NONE;
            bool m_initialized = false;
            bool m_drained = false;
        };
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
```

**落点 3：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` L421–L447（替换 `MpegPlaybackState`）**
```cpp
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
            // unique_ptr 包装不可移动的 MpegZeroCopyPipeline：既保证 MpegPlaybackState 可移动赋值，
            // 又在默认 PS2X_MPEG_ZERO_COPY=0 时实现零 AVFrame 预分配。
            std::unique_ptr<ps2x::MpegZeroCopyPipeline> zeroCopyPool;
            std::vector<uint8_t> rgbaScratch;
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

            ps2x::MpegZeroCopyPipeline *ensureZeroCopyPool()
            {
                if (!ps2x::getFfmpegRuntimeConfig().mpegZeroCopy)
                    return nullptr;
                if (!zeroCopyPool)
                    zeroCopyPool = std::make_unique<ps2x::MpegZeroCopyPipeline>();
                return zeroCopyPool.get();
            }

            MpegDecodeSink makeSink() { return MpegDecodeSink{&decodedFrames, &frameOrder, ensureZeroCopyPool(), &perf}; }
            size_t queuedPictureCount() const noexcept { return frameOrder.size(); }
            bool hasQueuedPictures() const noexcept { return !frameOrder.empty(); }

            void clearDecodedQueues()
            {
                if (zeroCopyPool) zeroCopyPool->resetQueue();
                decodedFrames.clear();
                frameOrder.clear();
            }
        };
```

**落点 4：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` L571–L640 / L683–L765 / L902–L918 / L1091–L1139（替换时序、喂流、背压与 Guest 写回函数）**
```cpp
        uint64_t decodedFrameIntervalQ32(const MpegPlaybackState &playback, const MpegFrameOrderEntry &frame)
        {
            const uint64_t base = playback.pictureIntervalQ32 != 0u ? playback.pictureIntervalQ32 : kDefaultPictureIntervalQ32;
            const uint64_t fields = static_cast<uint64_t>(2 + std::max(0, frame.repeatPict));
            return std::max(kPictureClockOne, (base * fields + 1u) / 2u);
        }

        uint64_t presentationTickForFrame(MpegPlaybackState &playback, const MpegFrameOrderEntry &frame, uint64_t currentTickQ32)
        {
            if (frame.pts90k < 0)
            {
                if (playback.nextPictureTickQ32 == std::numeric_limits<uint64_t>::max())
                    playback.nextPictureTickQ32 = currentTickQ32;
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
                return playback.ptsPresentationBaseTickQ32 + mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(delta));
            const uint64_t backwards = mpegPtsDeltaToVSyncQ32(static_cast<uint64_t>(-delta));
            return playback.ptsPresentationBaseTickQ32 > backwards ? playback.ptsPresentationBaseTickQ32 - backwards : 0u;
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
                return;
            const uint32_t feedEsIdx = g_mpeg_stub_state.feedEsTraceCount++;
            if (feedEsIdx < 32u)
            {
                PS2_IF_AGRESSIVE_LOGS({
                    char hexBuf[16] = {};
                    for (size_t i = 0; i < std::min<size_t>(4u, size); ++i)
                        ::snprintf(hexBuf + i * 2, 3, "%02x", data[i]);
                    std::cerr << "[MPEG:feedES] #" << feedEsIdx << " size=" << size
                              << " first4=" << hexBuf << " decoderFailed=" << playback.decoderFailed
                              << " waitSeq=" << playback.waitingForVideoSequenceHeader << std::endl;
                });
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
                    playback.videoSequenceSyncBuffer.data(), playback.videoSequenceSyncBuffer.size());
                if (sequenceHeader == kStartCodeNotFound)
                    return;
                if (sequenceHeader != 0u)
                {
                    playback.videoSequenceSyncBuffer.erase(
                        playback.videoSequenceSyncBuffer.begin(),
                        playback.videoSequenceSyncBuffer.begin() + static_cast<std::ptrdiff_t>(sequenceHeader));
                }
                data = playback.videoSequenceSyncBuffer.data();
                size = playback.videoSequenceSyncBuffer.size();
                if (playback.pictureIntervalQ32 == 0u)
                    playback.pictureIntervalQ32 = kDefaultPictureIntervalQ32;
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
                playback.decoder = std::make_unique<MpegFfmpegDecoder>();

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

        bool mpegDemuxBackpressured(MpegPlaybackState &playback)
        {
            if (g_mpeg_stub_state.currentCdStreamEofSeen)
                return false;
            // 零拷贝池 4 槽满即返回 0 字节背压，将 UMA 峰值占用锁在 4 YUV 槽 + 1 RGBA 复用缓冲内
            const bool poolFull = playback.zeroCopyPool &&
                                  playback.zeroCopyPool->enabled() &&
                                  playback.zeroCopyPool->isFull();
            const bool hit = poolFull || playback.queuedPictureCount() >= kMaxDecodedPicturesAhead;
            if (hit) ++playback.perf.backpressureHits;
            return hit;
        }

        void writeRgbaBufferToGuest(uint8_t *rdram, uint32_t destAddr,
                                    const uint8_t *rgba, uint32_t width, uint32_t height)
        {
            if (!rdram || destAddr == 0u || !rgba || width == 0u || height == 0u)
                return;
            const uint32_t outWidth = align16(width);
            const uint32_t outHeight = align16(height);
            const uint32_t macroblockColumns = outWidth / 16u;
            for (uint32_t mbx = 0u; mbx < macroblockColumns; ++mbx)
            {
                const size_t stripOffset = static_cast<size_t>(mbx) * static_cast<size_t>(outHeight) * 16u * 4u;
                for (uint32_t y = 0u; y < outHeight; ++y)
                {
                    uint8_t *dst = getMemPtr(rdram, destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst) continue;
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
```

**落点 5：`ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp` L1219–L1910（替换受队列状态变更影响的 stub 函数）**
```cpp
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
```

---

# ② 音频混音/输出点挂 swresample 完整补丁

### 裁决与口径
- **混音顺序**：先完成 SPU2 48 声道手写混音（48 kHz 立体声交织 S16），再在 `Spu2AudioOutput::submit` 重采样送宿主；`onAudioPcmS16` 固定吃重采样前的原始 48 kHz 混音（与录像 AAC 采样率对齐）。
- **参数与直通**：源 `48000 Hz / 2ch / AV_SAMPLE_FMT_S16`；目标 `hostSampleRate`（新增可选 env `PS2X_AUDIO_HOST_RATE`，默认 `0` = 48000 Hz）/ `2ch` / `AV_SAMPLE_FMT_S16`（swr 内部高精度浮点滤波后输出 S16，匹配 raylib `LoadAudioStream`）。同率同声道且未开 AB 对照时直接零拷贝 no-op。
- **开关与 AB 熔断**：`PS2X_AUDIO_SWR_RESAMPLE`（默认 `0`）、`PS2X_AUDIO_SWR_AB_VERIFY`（默认 `0`）。开启 AB 时每块与手写线性参考比对帧计数（容差 `max(16, 5%)`）、能量比（`[0.25, 4.0]`）与 RMS/峰值；超阈值立即当块回退手写并熔断 `swrFallbackLocked`。`Spu2FrameRing::pop` 音频回调线程保持无锁线性漂移吸收。

=== FILE: include/runtime/ps2_audio_resampler.h ===
```h
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ps2x
{
    struct AudioResampleAbMetrics
    {
        double rmsDiff = 0.0;
        double normalizedRmsRatio = 0.0;
        int32_t maxAbsDiff = 0;
        size_t refFrames = 0;
        size_t swrFrames = 0;
        size_t frameCountDiff = 0;
        bool passed = true;
    };

    class Ps2AudioResampler
    {
    public:
        static bool resampleS16(const std::vector<int16_t> &srcPcm,
                                uint32_t srcRate, uint32_t srcChannels,
                                uint32_t dstRate, uint32_t dstChannels,
                                std::vector<int16_t> &dstPcm);

        static void resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                               uint32_t srcRate, uint32_t srcChannels,
                                               uint32_t dstRate, uint32_t dstChannels,
                                               std::vector<int16_t> &dstPcm);

        static void resampleS16LinearReference(const int16_t *srcPcm, size_t srcFrames,
                                               uint32_t srcRate, uint32_t srcChannels,
                                               uint32_t dstRate, uint32_t dstChannels,
                                               std::vector<int16_t> &dstPcm);

        static AudioResampleAbMetrics verifyAb(const std::vector<int16_t> &refPcm,
                                               const std::vector<int16_t> &swrPcm,
                                               uint32_t channels = 2u);
    };
}
```

=== FILE: src/lib/ps2_audio_resampler.cpp ===
```cpp
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cmath>
#include <iostream>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#endif

namespace ps2x
{
    void Ps2AudioResampler::resampleS16LinearReference(const int16_t *srcPcm, size_t srcFrames,
                                                       uint32_t srcRate, uint32_t srcChannels,
                                                       uint32_t dstRate, uint32_t dstChannels,
                                                       std::vector<int16_t> &dstPcm)
    {
        dstPcm.clear();
        if (!srcPcm || srcFrames == 0u || srcRate == 0u || dstRate == 0u || srcChannels == 0u || dstChannels == 0u)
            return;
        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            dstPcm.assign(srcPcm, srcPcm + srcFrames * srcChannels);
            return;
        }
        const size_t dstFrames = std::max<size_t>(
            1u, static_cast<size_t>(std::llround(static_cast<double>(srcFrames) * dstRate / srcRate)));
        dstPcm.resize(dstFrames * dstChannels);
        const double step = static_cast<double>(srcRate) / static_cast<double>(dstRate);
        for (size_t i = 0; i < dstFrames; ++i)
        {
            const double pos = static_cast<double>(i) * step;
            const size_t idx0 = std::min(static_cast<size_t>(pos), srcFrames - 1u);
            const size_t idx1 = std::min(idx0 + 1u, srcFrames - 1u);
            const double frac = pos - static_cast<double>(idx0);
            for (uint32_t ch = 0; ch < dstChannels; ++ch)
            {
                const uint32_t srcCh = std::min(ch, srcChannels - 1u);
                const double s0 = static_cast<double>(srcPcm[idx0 * srcChannels + srcCh]);
                const double s1 = static_cast<double>(srcPcm[idx1 * srcChannels + srcCh]);
                const int32_t val = static_cast<int32_t>(std::lround(s0 + (s1 - s0) * frac));
                dstPcm[i * dstChannels + ch] = static_cast<int16_t>(std::clamp(val, -32768, 32767));
            }
        }
    }

    void Ps2AudioResampler::resampleS16LinearReference(const std::vector<int16_t> &srcPcm,
                                                       uint32_t srcRate, uint32_t srcChannels,
                                                       uint32_t dstRate, uint32_t dstChannels,
                                                       std::vector<int16_t> &dstPcm)
    {
        if (srcChannels == 0u) { dstPcm.clear(); return; }
        resampleS16LinearReference(srcPcm.data(), srcPcm.size() / srcChannels, srcRate, srcChannels, dstRate, dstChannels, dstPcm);
    }

    AudioResampleAbMetrics Ps2AudioResampler::verifyAb(const std::vector<int16_t> &refPcm,
                                                       const std::vector<int16_t> &swrPcm,
                                                       uint32_t channels)
    {
        AudioResampleAbMetrics m;
        const size_t ch = std::max<uint32_t>(1u, channels);
        m.refFrames = refPcm.size() / ch;
        m.swrFrames = swrPcm.size() / ch;
        m.frameCountDiff = (m.refFrames > m.swrFrames) ? (m.refFrames - m.swrFrames) : (m.swrFrames - m.refFrames);

        const size_t n = std::min(refPcm.size(), swrPcm.size());
        if (n == 0u)
        {
            m.passed = refPcm.empty() && swrPcm.empty();
            return m;
        }
        const size_t maxAllowedFrameDiff = std::max<size_t>(16u, m.refFrames / 20u);
        if (m.frameCountDiff > maxAllowedFrameDiff)
            m.passed = false;

        double sumSq = 0.0, refEnergy = 0.0, swrEnergy = 0.0;
        for (size_t i = 0; i < n; ++i)
        {
            const int32_t r = refPcm[i], s = swrPcm[i], d = std::abs(r - s);
            if (d > m.maxAbsDiff) m.maxAbsDiff = d;
            sumSq += static_cast<double>(d) * static_cast<double>(d);
            refEnergy += static_cast<double>(r) * static_cast<double>(r);
            swrEnergy += static_cast<double>(s) * static_cast<double>(s);
        }
        m.rmsDiff = std::sqrt(sumSq / static_cast<double>(n));
        if (refEnergy > 1e6)
        {
            const double refRms = std::sqrt(refEnergy / static_cast<double>(n));
            m.normalizedRmsRatio = (refRms > 1.0) ? (m.rmsDiff / refRms) : 0.0;
            if (swrEnergy < refEnergy * 0.25 || swrEnergy > refEnergy * 4.0)
                m.passed = false;
        }
        return m;
    }

    bool Ps2AudioResampler::resampleS16(const std::vector<int16_t> &srcPcm,
                                        uint32_t srcRate, uint32_t srcChannels,
                                        uint32_t dstRate, uint32_t dstChannels,
                                        std::vector<int16_t> &dstPcm)
    {
#if !PS2X_HAS_FFMPEG
        (void)srcPcm; (void)srcRate; (void)srcChannels; (void)dstRate; (void)dstChannels; (void)dstPcm;
        return false;
#else
        const auto &cfg = getFfmpegRuntimeConfig();
        if (!cfg.audioSwrResample || !cfg.dllProbe.hasCoreAudio())
            return false;
        if (srcPcm.empty() || srcRate == 0 || dstRate == 0 ||
            (srcChannels != 1 && srcChannels != 2) || (dstChannels != 1 && dstChannels != 2))
            return false;
        if (srcRate == dstRate && srcChannels == dstChannels)
        {
            dstPcm = srcPcm;
            return true;
        }

        AVChannelLayout inLayout{}, outLayout{};
        av_channel_layout_default(&inLayout, static_cast<int>(srcChannels));
        av_channel_layout_default(&outLayout, static_cast<int>(dstChannels));
        SwrContext *swr = nullptr;
        const int allocRet = swr_alloc_set_opts2(
            &swr, &outLayout, AV_SAMPLE_FMT_S16, static_cast<int>(dstRate),
            &inLayout, AV_SAMPLE_FMT_S16, static_cast<int>(srcRate), 0, nullptr);
        av_channel_layout_uninit(&inLayout);
        av_channel_layout_uninit(&outLayout);
        if (allocRet < 0 || swr == nullptr) return false;
        if (swr_init(swr) < 0) { swr_free(&swr); return false; }

        const int srcFrames = static_cast<int>(srcPcm.size() / srcChannels);
        const int64_t delay = swr_get_delay(swr, static_cast<int64_t>(srcRate));
        const int maxOutFrames = static_cast<int>(
            av_rescale_rnd(delay + srcFrames, static_cast<int64_t>(dstRate), static_cast<int64_t>(srcRate), AV_ROUND_UP)) + 32;
        dstPcm.resize(static_cast<size_t>(maxOutFrames) * dstChannels);
        uint8_t *outPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data())};
        const uint8_t *inPtr[1] = {reinterpret_cast<const uint8_t *>(srcPcm.data())};

        const int converted = swr_convert(swr, outPtr, maxOutFrames, inPtr, srcFrames);
        if (converted < 0) { swr_free(&swr); dstPcm.clear(); return false; }
        int totalFrames = converted;
        const int remaining = maxOutFrames - totalFrames;
        if (remaining > 0)
        {
            uint8_t *tailPtr[1] = {reinterpret_cast<uint8_t *>(dstPcm.data() + static_cast<size_t>(totalFrames) * dstChannels)};
            const int flushed = swr_convert(swr, tailPtr, remaining, nullptr, 0);
            if (flushed > 0) totalFrames += flushed;
        }
        swr_free(&swr);
        dstPcm.resize(static_cast<size_t>(totalFrames) * dstChannels);

        if (cfg.audioSwrAbVerify)
        {
            std::vector<int16_t> refPcm;
            resampleS16LinearReference(srcPcm, srcRate, srcChannels, dstRate, dstChannels, refPcm);
            const auto metrics = verifyAb(refPcm, dstPcm, dstChannels);
            if (!metrics.passed)
            {
                std::cerr << "[Audio][A/B] swresample 异常 (rmsDiff=" << metrics.rmsDiff
                          << " frameDiff=" << metrics.frameCountDiff << ")，已回退手写重采样" << std::endl;
                dstPcm = std::move(refPcm);
            }
        }
        return true;
#endif
    }
}
```

=== FILE: src/lib/ps2_audio_stream.cpp ===
```cpp
#include "ps2_audio_stream.h"

#include "ps2_host_backend.h"
#include "runtime/gs/gs_capture_hook.h"
#include "runtime/ps2_audio_resampler.h"
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#if PS2X_HAS_FFMPEG
extern "C"
{
#include <libavutil/channel_layout.h>
#include <libavutil/mathematics.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}
#endif

Spu2FrameRing::Spu2FrameRing(size_t capacityFrames, size_t prebufferFrames, size_t maxLatencyFrames, size_t targetLatencyFrames)
    : m_samples((capacityFrames + 1u) * 2u),
      m_capacity(capacityFrames + 1u),
      m_prebuffer(std::min(prebufferFrames, capacityFrames)),
      m_maxLatency(std::min(maxLatencyFrames, capacityFrames)),
      m_targetLatency(std::min(targetLatencyFrames, capacityFrames))
{
}

size_t Spu2FrameRing::available() const noexcept
{
    const size_t write = m_writeIndex.load(std::memory_order_acquire);
    const size_t read = m_readIndex.load(std::memory_order_acquire);
    return (write + m_capacity - read) % m_capacity;
}

size_t Spu2FrameRing::push(const int16_t *samples, size_t frames)
{
    const size_t write = m_writeIndex.load(std::memory_order_relaxed);
    const size_t read = m_readIndex.load(std::memory_order_acquire);
    const size_t free = m_capacity - 1u - (write + m_capacity - read) % m_capacity;
    const size_t count = std::min(frames, free);
    for (size_t i = 0; i < count;)
    {
        const size_t index = (write + i) % m_capacity;
        const size_t run = std::min(count - i, m_capacity - index);
        std::memcpy(&m_samples[index * 2u], samples + i * 2u, run * 2u * sizeof(int16_t));
        i += run;
    }
    m_writeIndex.store((write + count) % m_capacity, std::memory_order_release);
    return count;
}

size_t Spu2FrameRing::pop(int16_t *out, size_t frames)
{
    size_t read = m_readIndex.load(std::memory_order_relaxed);
    const size_t write = m_writeIndex.load(std::memory_order_acquire);
    size_t queued = (write + m_capacity - read) % m_capacity;

    if (m_starving && queued < m_prebuffer)
    {
        std::memset(out, 0, frames * 2u * sizeof(int16_t));
        return 0u;
    }
    m_starving = false;

    if (queued > m_maxLatency)
    {
        m_latencyDroppedFrames.fetch_add(queued - m_maxLatency, std::memory_order_relaxed);
        read = (read + queued - m_maxLatency) % m_capacity;
        queued = m_maxLatency;
    }

    double ratio = 1.0;
    if (m_targetLatency != 0u)
    {
        constexpr double kDeadBand = 0.1;
        constexpr double kMaxDeviation = 0.05;
        const double deviation = (static_cast<double>(queued) - static_cast<double>(m_targetLatency)) /
                                 static_cast<double>(m_targetLatency);
        if (deviation > kDeadBand || deviation < -kDeadBand)
            ratio = 1.0 + std::clamp(deviation, -1.0, 1.0) * kMaxDeviation;
    }

    size_t produced = 0u;
    double phase = (ratio == 1.0) ? 0.0 : m_phase;
    while (produced < frames)
    {
        const size_t base = static_cast<size_t>(phase);
        const double frac = phase - static_cast<double>(base);
        if (base >= queued || (frac > 0.0 && base + 1u >= queued))
            break;
        const size_t index0 = (read + base) % m_capacity;
        const size_t index1 = (read + base + 1u) % m_capacity;
        for (size_t channel = 0; channel < 2u; ++channel)
        {
            const int16_t s0 = m_samples[index0 * 2u + channel];
            const int16_t s1 = (frac > 0.0) ? m_samples[index1 * 2u + channel] : s0;
            out[produced * 2u + channel] = static_cast<int16_t>(std::lrint(s0 + (s1 - s0) * frac));
        }
        ++produced;
        phase += ratio;
    }
    size_t consumed = static_cast<size_t>(phase);
    if (consumed > queued) consumed = queued;
    m_phase = (ratio == 1.0) ? 0.0 : phase - static_cast<double>(consumed);
    m_readIndex.store((read + consumed) % m_capacity, std::memory_order_release);

    if (produced < frames)
    {
        std::memset(out + produced * 2u, 0, (frames - produced) * 2u * sizeof(int16_t));
        m_starving = true;
        m_phase = 0.0;
        m_underruns.fetch_add(1u, std::memory_order_relaxed);
    }
    return produced;
}

namespace
{
    constexpr unsigned int kSpu2SampleRate = 48000u;
    constexpr unsigned int kSpu2Channels = 2u;

    unsigned int resolveHostSampleRate()
    {
        const uint32_t cfgRate = ps2x::getFfmpegRuntimeConfig().audioHostSampleRate;
        return (cfgRate >= 8000u && cfgRate <= 192000u) ? cfgRate : kSpu2SampleRate;
    }

    std::atomic<Spu2FrameRing *> g_activeRing{nullptr};
    std::atomic<uint64_t> g_pushedFrames{0};

#if !defined(PLATFORM_VITA)
    void fillHostAudio(void *buffer, unsigned int frames)
    {
        Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);
        if (!ring)
        {
            std::memset(buffer, 0, static_cast<size_t>(frames) * kSpu2Channels * sizeof(int16_t));
            return;
        }
        ring->pop(static_cast<int16_t *>(buffer), frames);
    }
#endif
}

uint64_t spu2AudioPushedFrames() { return g_pushedFrames.load(std::memory_order_relaxed); }
uint64_t spu2AudioUnderruns() { const auto *r = g_activeRing.load(std::memory_order_acquire); return r ? r->underruns() : 0u; }
uint64_t spu2AudioLatencyDroppedFrames() { const auto *r = g_activeRing.load(std::memory_order_acquire); return r ? r->latencyDroppedFrames() : 0u; }

struct Spu2AudioOutput::Impl
{
    unsigned int hostSampleRate = kSpu2SampleRate;
    unsigned int hostChannels = kSpu2Channels;
    std::unique_ptr<Spu2FrameRing> ring;
    bool started = false;
    bool unavailable = false;
    bool swrFallbackLocked = false;
    uint64_t abVerifyBlocks = 0u;
    uint64_t abMismatchCount = 0u;
    std::vector<int16_t> swrScratch;
    std::vector<int16_t> refScratch;
#if PS2X_HAS_FFMPEG
    SwrContext *swrCtx = nullptr;
#endif
#if !defined(PLATFORM_VITA)
    AudioStream stream{};
#endif

    Impl()
    {
        hostSampleRate = resolveHostSampleRate();
        ring = std::make_unique<Spu2FrameRing>(
            hostSampleRate / 4u, hostSampleRate / 25u, hostSampleRate / 5u, hostSampleRate / 10u);
    }

    void releaseSwr()
    {
#if PS2X_HAS_FFMPEG
        if (swrCtx != nullptr) { swr_free(&swrCtx); swrCtx = nullptr; }
#endif
    }

    bool ensureSwrReady()
    {
#if !PS2X_HAS_FFMPEG
        return false;
#else
        if (swrFallbackLocked) return false;
        const auto &cfg = ps2x::getFfmpegRuntimeConfig();
        if (!cfg.audioSwrResample || !cfg.dllProbe.hasCoreAudio()) return false;
        if (swrCtx != nullptr) return true;

        AVChannelLayout inLayout{}, outLayout{};
        av_channel_layout_default(&inLayout, static_cast<int>(kSpu2Channels));
        av_channel_layout_default(&outLayout, static_cast<int>(hostChannels));
        const int ret = swr_alloc_set_opts2(
            &swrCtx, &outLayout, AV_SAMPLE_FMT_S16, static_cast<int>(hostSampleRate),
            &inLayout, AV_SAMPLE_FMT_S16, static_cast<int>(kSpu2SampleRate), 0, nullptr);
        av_channel_layout_uninit(&inLayout);
        av_channel_layout_uninit(&outLayout);
        if (ret < 0 || swrCtx == nullptr || swr_init(swrCtx) < 0)
        {
            releaseSwr();
            swrFallbackLocked = true;
            std::fprintf(stderr, "[audio] swr_init failed (%uHz/%uch -> %uHz/%uch), fallback to handwritten\n",
                         kSpu2SampleRate, kSpu2Channels, hostSampleRate, hostChannels);
            return false;
        }
        return true;
#endif
    }

    bool resampleWithSwrStream(const int16_t *samples, size_t frames, std::vector<int16_t> &outPcm)
    {
#if !PS2X_HAS_FFMPEG
        (void)samples; (void)frames; (void)outPcm;
        return false;
#else
        if (!ensureSwrReady()) return false;
        const int64_t delay = swr_get_delay(swrCtx, static_cast<int64_t>(kSpu2SampleRate));
        const int maxOutFrames = static_cast<int>(
            av_rescale_rnd(delay + static_cast<int64_t>(frames),
                           static_cast<int64_t>(hostSampleRate), static_cast<int64_t>(kSpu2SampleRate), AV_ROUND_UP)) + 16;
        if (maxOutFrames <= 0) return false;
        outPcm.resize(static_cast<size_t>(maxOutFrames) * hostChannels);
        uint8_t *outPtr[1] = {reinterpret_cast<uint8_t *>(outPcm.data())};
        const uint8_t *inPtr[1] = {reinterpret_cast<const uint8_t *>(samples)};
        const int converted = swr_convert(swrCtx, outPtr, maxOutFrames, inPtr, static_cast<int>(frames));
        if (converted < 0)
        {
            releaseSwr();
            swrFallbackLocked = true;
            outPcm.clear();
            return false;
        }
        outPcm.resize(static_cast<size_t>(converted) * hostChannels);
        return true;
#endif
    }

    void start()
    {
#if defined(PLATFORM_VITA)
        unavailable = true;
#else
        if (!IsAudioDeviceReady()) return;
        stream = LoadAudioStream(hostSampleRate, 16u, hostChannels);
        if (!IsAudioStreamValid(stream)) { unavailable = true; return; }
        g_activeRing.store(ring.get(), std::memory_order_release);
        SetAudioStreamCallback(stream, &fillHostAudio);
        PlayAudioStream(stream);
        started = true;
#endif
    }

    ~Impl()
    {
#if !defined(PLATFORM_VITA)
        if (started)
        {
            StopAudioStream(stream);
            g_activeRing.store(nullptr, std::memory_order_release);
            UnloadAudioStream(stream);
        }
#endif
        releaseSwr();
    }
};

Spu2AudioOutput::Spu2AudioOutput() : m_impl(std::make_unique<Impl>()) {}
Spu2AudioOutput::~Spu2AudioOutput() = default;

namespace
{
    class Spu2WavCapture
    {
    public:
        Spu2WavCapture()
        {
            const char *path = std::getenv("PS2X_AUDIO_CAPTURE");
            if (!path || !*path) return;
            m_file = std::fopen(path, "wb");
            if (!m_file)
            {
                std::fprintf(stderr, "[audio] PS2X_AUDIO_CAPTURE: cannot open '%s' for writing\n", path);
                return;
            }
            writeHeader();
        }
        ~Spu2WavCapture() { if (m_file) std::fclose(m_file); }
        void append(const int16_t *samples, size_t frames)
        {
            if (!m_file || frames == 0u) return;
            std::fwrite(samples, sizeof(int16_t) * 2u, frames, m_file);
            m_dataBytes += static_cast<uint32_t>(frames * sizeof(int16_t) * 2u);
            writeHeader();
            std::fseek(m_file, 0, SEEK_END);
        }
    private:
        static void put32(uint8_t *p, uint32_t v)
        {
            p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8u);
            p[2] = static_cast<uint8_t>(v >> 16u); p[3] = static_cast<uint8_t>(v >> 24u);
        }
        void writeHeader()
        {
            uint8_t h[44] = {'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',
                             16,0,0,0,1,0,2,0,0,0,0,0,0,0,0,0,4,0,16,0,'d','a','t','a',0,0,0,0};
            put32(h + 4, 36u + m_dataBytes);
            put32(h + 24, kSpu2SampleRate);
            put32(h + 28, kSpu2SampleRate * 4u);
            put32(h + 40, m_dataBytes);
            std::fseek(m_file, 0, SEEK_SET);
            std::fwrite(h, 1, sizeof(h), m_file);
        }
        std::FILE *m_file = nullptr;
        uint32_t m_dataBytes = 0u;
    };
}

void Spu2AudioOutput::submit(const int16_t *samples, size_t frames)
{
    if (!samples || frames == 0u) return;

    static Spu2WavCapture capture;
    capture.append(samples, frames);
    if (!m_impl->started && !m_impl->unavailable)
        m_impl->start();
    if (!m_impl->started) return;

    g_pushedFrames.fetch_add(frames, std::memory_order_relaxed);
    // 录像音频轨固定吃重采样前的 48 kHz/2ch 原始 SPU2 混音，确保与录像 AAC 采样率 1:1 对齐
    ps2x::GsCaptureHook::instance().onAudioPcmS16(samples, frames);

    const bool needResample = (m_impl->hostSampleRate != kSpu2SampleRate) || (m_impl->hostChannels != kSpu2Channels);
    const auto &cfg = ps2x::getFfmpegRuntimeConfig();

    // 默认路径（同率同声道且未开 AB 对照）：直通 no-op，不改变默认输出口径
    if (!needResample && !cfg.audioSwrAbVerify)
    {
        m_impl->ring->push(samples, frames);
        return;
    }

    const int16_t *outSamples = samples;
    size_t outFrames = frames;

    if (cfg.audioSwrResample && !m_impl->swrFallbackLocked)
    {
        if (m_impl->resampleWithSwrStream(samples, frames, m_impl->swrScratch))
        {
            outSamples = m_impl->swrScratch.data();
            outFrames = m_impl->swrScratch.size() / m_impl->hostChannels;

            if (cfg.audioSwrAbVerify)
            {
                ps2x::Ps2AudioResampler::resampleS16LinearReference(
                    samples, frames, kSpu2SampleRate, kSpu2Channels,
                    m_impl->hostSampleRate, m_impl->hostChannels, m_impl->refScratch);
                const auto metrics = ps2x::Ps2AudioResampler::verifyAb(
                    m_impl->refScratch, m_impl->swrScratch, m_impl->hostChannels);
                ++m_impl->abVerifyBlocks;

                if (!metrics.passed)
                {
                    ++m_impl->abMismatchCount;
                    std::fprintf(stderr,
                                 "[audio][A/B] swr mismatch #%llu (%uHz->%uHz refFrames=%zu swrFrames=%zu rmsDiff=%.1f maxDiff=%d), fallback handwritten\n",
                                 static_cast<unsigned long long>(m_impl->abMismatchCount),
                                 kSpu2SampleRate, m_impl->hostSampleRate,
                                 metrics.refFrames, metrics.swrFrames, metrics.rmsDiff, metrics.maxAbsDiff);
                    m_impl->releaseSwr();
                    m_impl->swrFallbackLocked = true;
                    outSamples = m_impl->refScratch.data();
                    outFrames = m_impl->refScratch.size() / m_impl->hostChannels;
                }
                else if (m_impl->abVerifyBlocks <= 4u || (m_impl->abVerifyBlocks % 250u) == 0u)
                {
                    std::fprintf(stderr, "[audio][A/B] block=%llu OK (refFrames=%zu swrFrames=%zu rmsDiff=%.1f maxDiff=%d)\n",
                                 static_cast<unsigned long long>(m_impl->abVerifyBlocks),
                                 metrics.refFrames, metrics.swrFrames, metrics.rmsDiff, metrics.maxAbsDiff);
                }
            }
        }
        else if (needResample)
        {
            ps2x::Ps2AudioResampler::resampleS16LinearReference(
                samples, frames, kSpu2SampleRate, kSpu2Channels,
                m_impl->hostSampleRate, m_impl->hostChannels, m_impl->refScratch);
            outSamples = m_impl->refScratch.data();
            outFrames = m_impl->refScratch.size() / m_impl->hostChannels;
        }
    }
    else if (needResample)
    {
        ps2x::Ps2AudioResampler::resampleS16LinearReference(
            samples, frames, kSpu2SampleRate, kSpu2Channels,
            m_impl->hostSampleRate, m_impl->hostChannels, m_impl->refScratch);
        outSamples = m_impl->refScratch.data();
        outFrames = m_impl->refScratch.size() / m_impl->hostChannels;
    }

    if (outSamples && outFrames > 0u)
        m_impl->ring->push(outSamples, outFrames);
}
```

---

# ③ 缺 DLL 实机降级验证（不改/不删真实 DLL）

### `ps2_ffmpeg_config` 改造补丁（`PS2X_FFMPEG_DIR` 严格目录隔离 + `PS2X_FFMPEG_DISABLE` + 禁弹窗 + 缺失库日志）

=== FILE: include/runtime/ps2_ffmpeg_config.h ===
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

        bool ffmpegDisabled = false;       // PS2X_FFMPEG_DISABLE，默认 0
        std::string ffmpegDir;             // PS2X_FFMPEG_DIR，默认空；非空时严格仅在该目录探针

        bool ipuFfmpegDecode = false;      // PS2X_IPU_FFMPEG_DECODE，默认 0
        bool ipuFfmpegAbVerify = false;    // PS2X_IPU_FFMPEG_AB_VERIFY，默认 0

        bool mpegZeroCopy = false;         // PS2X_MPEG_ZERO_COPY，默认 0
        bool mpegPerfLog = false;          // PS2X_MPEG_PERF_LOG，默认 0

        bool audioSwrResample = false;     // PS2X_AUDIO_SWR_RESAMPLE，默认 0
        bool audioSwrAbVerify = false;     // PS2X_AUDIO_SWR_AB_VERIFY，默认 0
        uint32_t audioHostSampleRate = 0u; // PS2X_AUDIO_HOST_RATE，默认 0（跟随 48000 Hz）

        bool recordEnabled = false;        // PS2X_RECORD_MP4，默认 0
        std::string recordPath;
        int64_t recordBitrate = 4000000;   // PS2X_RECORD_BITRATE，默认 4 Mbps
        int recordThreads = 1;             // PS2X_RECORD_THREADS，2C4T 默认 1，钳制 [1, 2]
        std::string screenshotDir = "captures"; // PS2X_SCREENSHOT_DIR，默认 "captures"
    };

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig();
    void reloadFfmpegRuntimeConfig();
    void setFfmpegRuntimeProbeOverrideForTesting(std::optional<FfmpegDllProbeResult> overrideResult);
}
```

=== FILE: src/lib/ps2_ffmpeg_config.cpp ===
```cpp
#include "runtime/ps2_ffmpeg_config.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <vector>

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
            if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr) { out.assign(buf); std::free(buf); }
#else
            if (const char *v = std::getenv(name); v != nullptr) out.assign(v);
#endif
            return out;
        }

        bool parseEnvBool(const char *name, bool defaultVal = false)
        {
            const std::string v = readEnvString(name);
            if (v.empty()) return defaultVal;
            return v == "1" || v == "true" || v == "TRUE" || v == "on" || v == "ON";
        }

        int64_t parseEnvInt64(const char *name, int64_t defaultVal, int64_t minVal, int64_t maxVal)
        {
            const std::string v = readEnvString(name);
            if (v.empty()) return defaultVal;
            char *end = nullptr;
            const long long parsed = std::strtoll(v.c_str(), &end, 10);
            if (end == v.c_str()) return defaultVal;
            return std::clamp<int64_t>(static_cast<int64_t>(parsed), minVal, maxVal);
        }

        bool isForceMissingDll(const std::string &forceMissingCsv, const char *libName)
        {
            if (forceMissingCsv.empty()) return false;
            if (forceMissingCsv == "all" || forceMissingCsv == "1") return true;
            return forceMissingCsv.find(libName) != std::string::npos;
        }

#ifdef _WIN32
        // 线程级禁弹窗守卫：探测缺库时不弹 Windows 加载失败模态框
        struct ScopedThreadErrorMode
        {
            DWORD prevMode = 0;
            bool active = false;
            ScopedThreadErrorMode() { active = SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &prevMode) != 0; }
            ~ScopedThreadErrorMode() { if (active) SetThreadErrorMode(prevMode, nullptr); }
        };
#endif

        bool probeSingleDll(const char *baseName, int majorVersion,
                            const std::string &forceMissingCsv, const std::string &ffmpegDir)
        {
            if (isForceMissingDll(forceMissingCsv, baseName))
                return false;
#if !PS2X_HAS_FFMPEG
            (void)majorVersion; (void)ffmpegDir;
            return false;
#elif defined(_WIN32)
            ScopedThreadErrorMode noDialogGuard;
            const std::string candidates[2] = {
                std::string(baseName) + "-" + std::to_string(majorVersion) + ".dll",
                std::string(baseName) + ".dll"};

            // 指定 PS2X_FFMPEG_DIR 时严格仅在该目录探测，不查 GetModuleHandleA / 系统 PATH
            if (!ffmpegDir.empty())
            {
                std::error_code ec;
                const std::filesystem::path dirPath(ffmpegDir);
                for (const std::string &name : candidates)
                {
                    const std::filesystem::path fullPath = dirPath / name;
                    if (!std::filesystem::exists(fullPath, ec) || ec) continue;
                    HMODULE h = LoadLibraryExA(fullPath.string().c_str(), nullptr,
                                               LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                    if (h != nullptr) { FreeLibrary(h); return true; }
                }
                return false;
            }

            for (const std::string &name : candidates)
            {
                if (GetModuleHandleA(name.c_str()) != nullptr) return true;
                HMODULE h = LoadLibraryExA(name.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                if (h != nullptr) { FreeLibrary(h); return true; }
            }
            return false;
#else
            (void)majorVersion;
            if (!ffmpegDir.empty())
            {
                std::error_code ec;
                const std::filesystem::path dirPath(ffmpegDir);
                return std::filesystem::exists(dirPath / (std::string("lib") + baseName + ".so." + std::to_string(majorVersion)), ec) ||
                       std::filesystem::exists(dirPath / (std::string("lib") + baseName + ".so"), ec);
            }
            return true;
#endif
        }

        FfmpegDllProbeResult runDllProbeLocked(bool ffmpegDisabled, const std::string &ffmpegDir)
        {
            if (g_probeOverride.has_value()) return *g_probeOverride;
            FfmpegDllProbeResult r{};
            r.compiledWithFfmpeg = (PS2X_HAS_FFMPEG != 0);
            if (!r.compiledWithFfmpeg || ffmpegDisabled) return r;
            const std::string forceMissing = readEnvString("PS2X_FFMPEG_FORCE_MISSING_DLL");
#if PS2X_HAS_FFMPEG
            r.avcodec = probeSingleDll("avcodec", LIBAVCODEC_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.avformat = probeSingleDll("avformat", LIBAVFORMAT_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.avutil = probeSingleDll("avutil", LIBAVUTIL_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.swscale = probeSingleDll("swscale", LIBSWSCALE_VERSION_MAJOR, forceMissing, ffmpegDir);
            r.swresample = probeSingleDll("swresample", LIBSWRESAMPLE_VERSION_MAJOR, forceMissing, ffmpegDir);
#else
            (void)forceMissing; (void)ffmpegDir;
#endif
            return r;
        }

        std::string joinCsv(const std::vector<const char *> &items)
        {
            std::string out;
            for (size_t i = 0; i < items.size(); ++i) { if (i > 0u) out += ","; out += items[i]; }
            return out;
        }

        FfmpegRuntimeConfig buildConfigLocked()
        {
            FfmpegRuntimeConfig cfg{};
            cfg.ffmpegDisabled = parseEnvBool("PS2X_FFMPEG_DISABLE", false);
            cfg.ffmpegDir = readEnvString("PS2X_FFMPEG_DIR");
            cfg.dllProbe = runDllProbeLocked(cfg.ffmpegDisabled, cfg.ffmpegDir);

            const bool reqIpu = parseEnvBool("PS2X_IPU_FFMPEG_DECODE", false);
            const bool reqIpuAb = parseEnvBool("PS2X_IPU_FFMPEG_AB_VERIFY", false);
            const bool reqMpegZc = parseEnvBool("PS2X_MPEG_ZERO_COPY", false);
            const bool reqSwr = parseEnvBool("PS2X_AUDIO_SWR_RESAMPLE", false);
            const bool reqSwrAb = parseEnvBool("PS2X_AUDIO_SWR_AB_VERIFY", false);
            const std::string recEnv = readEnvString("PS2X_RECORD_MP4");
            const bool reqRec = !recEnv.empty() && recEnv != "0" && recEnv != "false";

            cfg.ipuFfmpegDecode = cfg.dllProbe.hasCoreIpu() && reqIpu;
            cfg.ipuFfmpegAbVerify = cfg.ipuFfmpegDecode && reqIpuAb;
            cfg.mpegZeroCopy = cfg.dllProbe.hasCoreVideo() && reqMpegZc;
            cfg.mpegPerfLog = parseEnvBool("PS2X_MPEG_PERF_LOG", false);
            cfg.audioSwrResample = cfg.dllProbe.hasCoreAudio() && reqSwr;
            cfg.audioSwrAbVerify = cfg.audioSwrResample && reqSwrAb;
            cfg.audioHostSampleRate = static_cast<uint32_t>(parseEnvInt64("PS2X_AUDIO_HOST_RATE", 0, 0, 192000));

            if (cfg.dllProbe.hasCoreRecord() && reqRec)
            {
                cfg.recordEnabled = true;
                cfg.recordPath = (recEnv == "1" || recEnv == "true" || recEnv == "on") ? std::string{} : recEnv;
            }
            cfg.recordBitrate = parseEnvInt64("PS2X_RECORD_BITRATE", 4000000, 250000, 50000000);
            cfg.recordThreads = static_cast<int>(parseEnvInt64("PS2X_RECORD_THREADS", 1, 1, 2));

            const std::string shotDir = readEnvString("PS2X_SCREENSHOT_DIR");
            cfg.screenshotDir = (!shotDir.empty() && shotDir != "0") ? shotDir : "captures";

            std::vector<const char *> missingLibs;
            if (!cfg.dllProbe.avcodec) missingLibs.push_back("avcodec");
            if (!cfg.dllProbe.avformat) missingLibs.push_back("avformat");
            if (!cfg.dllProbe.avutil) missingLibs.push_back("avutil");
            if (!cfg.dllProbe.swscale) missingLibs.push_back("swscale");
            if (!cfg.dllProbe.swresample) missingLibs.push_back("swresample");

            std::vector<const char *> downgraded;
            if (reqIpu && !cfg.ipuFfmpegDecode) downgraded.push_back("PS2X_IPU_FFMPEG_DECODE");
            if (reqMpegZc && !cfg.mpegZeroCopy) downgraded.push_back("PS2X_MPEG_ZERO_COPY");
            if (reqSwr && !cfg.audioSwrResample) downgraded.push_back("PS2X_AUDIO_SWR_RESAMPLE");
            if (reqRec && !cfg.recordEnabled) downgraded.push_back("PS2X_RECORD_MP4");

            if (!missingLibs.empty() && (!downgraded.empty() || cfg.ffmpegDisabled || !cfg.ffmpegDir.empty()))
            {
                std::cerr << "[FFmpeg:Degrade] missing=[" << joinCsv(missingLibs) << "]"
                          << " disabled=" << (cfg.ffmpegDisabled ? 1 : 0)
                          << " dir=\"" << cfg.ffmpegDir << "\""
                          << " autoDisabled=[" << joinCsv(downgraded) << "]"
                          << " fallback=CPU/non-FFmpeg" << std::endl;
            }
            return cfg;
        }
    }

    const FfmpegRuntimeConfig &getFfmpegRuntimeConfig()
    {
        std::lock_guard<std::mutex> lock(g_cfgMutex);
        if (!g_cfgLoaded) { g_cfg = buildConfigLocked(); g_cfgLoaded = true; }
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

### `CopyFfmpegDlls.cmake` 变量名兼容最小处置
保留 HEAD `POST_BUILD` 调用参数不变，在脚本顶部增加双向别名回退与空目录非致命退出：
```cmake
if(NOT DEFINED FFMPEG_BIN_DIR AND DEFINED PS2X_FFMPEG_BIN_DIR)
    set(FFMPEG_BIN_DIR "${PS2X_FFMPEG_BIN_DIR}")
elseif(NOT DEFINED FFMPEG_BIN_DIR AND DEFINED PS2X_FFMPEG_DLL_DIR)
    set(FFMPEG_BIN_DIR "${PS2X_FFMPEG_DLL_DIR}")
endif()

if(NOT DEFINED DST_DIR AND DEFINED TARGET_DIR)
    set(DST_DIR "${TARGET_DIR}")
elseif(NOT DEFINED DST_DIR AND DEFINED PS2X_OUTPUT_DIR)
    set(DST_DIR "${PS2X_OUTPUT_DIR}")
endif()

if(NOT FFMPEG_BIN_DIR OR NOT EXISTS "${FFMPEG_BIN_DIR}")
    message(STATUS "[CopyFfmpegDlls] FFMPEG_BIN_DIR 未设置或不存在，跳过拷贝（运行期自动降级）")
    return()
endif()
```

---

# ④ capture/recorder 现状复核

- **裁决**：三后端（CPU/DX11/GLHW）`GsCaptureHookScope` 外层作用域**无需改动**；`ps2xRuntime/src/lib/ps2_recorder.cpp` **需要 4 处最小补丁**：
  1. `start()` 入口增加 `dllProbe.hasCoreRecord()` 防线。
  2. `submitVideoFrameRgba()` 在满队丢帧分支前递增 `m_nextVideoPts`，防止 2C4T 丢帧后视频 PTS 停滞造成音画漂移；同时校验 `strideBytes >= width * 4`。
  3. `workerLoop()` 退出前在 `muxMutex` 下冲刷 `audioCodecCtx`，`stop()` 在 `m_worker.join()` 后加 `muxMutex` 屏障再 `cleanup()`，消除音频线程退出竞态。
  4. `saveScreenshotRgba()` 增加 `dllProbe.hasCoreIpu()` 守卫与 `strideBytes >= width * 4` 校验，确保编译含 FFmpeg 但运行期缺库/探针注入缺库时正确回退 24-bit BMP（修复 `test_ffmpeg_degrade_offline.cpp` 的 `BM` 魔数断言）。

**落点：`ps2xRuntime/src/lib/ps2_recorder.cpp`（以下 4 处函数级完整替换片段）**

1. **`Ps2Recorder::start` 入口（`stop();` 后插入）**：
```cpp
        stop();
        if (!getFfmpegRuntimeConfig().dllProbe.hasCoreRecord())
            return false;
        if (outputPath.empty() || width <= 0 || height <= 0 || fps <= 0)
            return false;
```

2. **`Ps2Recorder::submitVideoFrameRgba`（完整替换）**：
```cpp
    void Ps2Recorder::submitVideoFrameRgba(const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (!m_running.load(std::memory_order_acquire) || rgba == nullptr || width <= 0 || height <= 0)
            return;
        const size_t tightRow = static_cast<size_t>(width) * 4u;
        if (strideBytes < static_cast<int>(tightRow))
            return;

        std::lock_guard<std::mutex> lock(m_queueMutex);
        const int64_t framePts = m_nextVideoPts++; // 丢帧亦推进 PTS，锁定音画时间轴
        if (m_queuedCount >= kVideoQueueSlots)
        {
            m_droppedVideoFrames.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        VideoSlot &slot = m_slots[m_writeIdx];
        const size_t totalBytes = tightRow * static_cast<size_t>(height);
        if (slot.rgba.size() != totalBytes)
            slot.rgba.resize(totalBytes);
        if (strideBytes == static_cast<int>(tightRow))
            std::memcpy(slot.rgba.data(), rgba, totalBytes);
        else
            for (int y = 0; y < height; ++y)
                std::memcpy(slot.rgba.data() + static_cast<size_t>(y) * tightRow,
                            rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes), tightRow);
        slot.width = width;
        slot.height = height;
        slot.pts = framePts;
        slot.ready = true;
        m_writeIdx = (m_writeIdx + 1u) % kVideoQueueSlots;
        ++m_queuedCount;
        m_queueCv.notify_one();
    }
```

3. **`Ps2Recorder::workerLoop` 冲刷尾段与 `Ps2Recorder::stop`（完整替换）**：
```cpp
        if (m_impl->videoCodecCtx != nullptr)
        {
            avcodec_send_frame(m_impl->videoCodecCtx, nullptr);
            drainVideoPackets();
        }
        if (m_impl->fmtCtx != nullptr)
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            if (m_impl->audioCodecCtx != nullptr && m_impl->audioStream != nullptr && m_impl->audioPkt != nullptr)
            {
                if (avcodec_send_frame(m_impl->audioCodecCtx, nullptr) >= 0)
                {
                    while (avcodec_receive_packet(m_impl->audioCodecCtx, m_impl->audioPkt) == 0)
                    {
                        av_packet_rescale_ts(m_impl->audioPkt, m_impl->audioCodecCtx->time_base, m_impl->audioStream->time_base);
                        m_impl->audioPkt->stream_index = m_impl->audioStream->index;
                        av_interleaved_write_frame(m_impl->fmtCtx, m_impl->audioPkt);
                        av_packet_unref(m_impl->audioPkt);
                        m_encodedAudioFrames.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
            av_write_trailer(m_impl->fmtCtx);
        }
#endif
    }

    void Ps2Recorder::stop()
    {
        if (!m_running.exchange(false, std::memory_order_acq_rel))
            return;
        m_stopRequested.store(true, std::memory_order_release);
        m_queueCv.notify_all();
        if (m_worker.joinable())
            m_worker.join();
#if PS2X_HAS_FFMPEG
        {
            std::lock_guard<std::mutex> muxLock(m_impl->muxMutex);
            m_impl->cleanup();
        }
#endif
    }
```

4. **`Ps2Recorder::saveScreenshotRgba`（完整替换）**：
```cpp
    bool Ps2Recorder::saveScreenshotRgba(const std::string &filePath,
                                         const uint8_t *rgba, int width, int height, int strideBytes)
    {
        if (filePath.empty() || rgba == nullptr || width <= 0 || height <= 0 || strideBytes < width * 4)
            return false;

        std::error_code ec;
        const auto parentDir = std::filesystem::path(filePath).parent_path();
        if (!parentDir.empty())
            std::filesystem::create_directories(parentDir, ec);

#if PS2X_HAS_FFMPEG
        if (getFfmpegRuntimeConfig().dllProbe.hasCoreIpu())
        {
            const AVCodec *pngCodec = avcodec_find_encoder(AV_CODEC_ID_PNG);
            if (pngCodec != nullptr)
            {
                AVCodecContext *ctx = avcodec_alloc_context3(pngCodec);
                AVFrame *frame = av_frame_alloc();
                AVPacket *pkt = av_packet_alloc();
                bool ok = false;
                if (ctx != nullptr && frame != nullptr && pkt != nullptr)
                {
                    ctx->width = width;
                    ctx->height = height;
                    ctx->pix_fmt = AV_PIX_FMT_RGBA;
                    ctx->time_base = AVRational{1, 25};
                    if (avcodec_open2(ctx, pngCodec, nullptr) >= 0)
                    {
                        frame->format = AV_PIX_FMT_RGBA;
                        frame->width = width;
                        frame->height = height;
                        if (av_frame_get_buffer(frame, 32) >= 0)
                        {
                            for (int y = 0; y < height; ++y)
                                std::memcpy(frame->data[0] + static_cast<size_t>(y) * static_cast<size_t>(frame->linesize[0]),
                                            rgba + static_cast<size_t>(y) * static_cast<size_t>(strideBytes),
                                            static_cast<size_t>(width) * 4u);
                            if (avcodec_send_frame(ctx, frame) >= 0 && avcodec_receive_packet(ctx, pkt) == 0)
                            {
                                std::ofstream ofs(filePath, std::ios::binary);
                                if (ofs)
                                {
                                    ofs.write(reinterpret_cast<const char *>(pkt->data), pkt->size);
                                    ok = ofs.good();
                                }
                            }
                        }
                    }
                }
                if (pkt != nullptr) av_packet_free(&pkt);
                if (frame != nullptr) av_frame_free(&frame);
                if (ctx != nullptr) avcodec_free_context(&ctx);
                if (ok) return true;
            }
        }
#endif
        const std::string bmpPath = std::filesystem::path(filePath).replace_extension(".bmp").string();
        return writeBmp24(bmpPath, rgba, width, height, strideBytes);
    }
```

---

# ⑤ 自检断言、编译/运行命令与预期状态

### 1. 编译与离线自检命令（Windows PowerShell）
```powershell
# 编译 runtime 与离线降级自检
cmake --build build --config Release --target ps2xRuntime test_ffmpeg_degrade_offline

# 场景 1：空目录隔离（不动磁盘真实 DLL，验证真实文件探针 + 全开关自动关闭 + BMP 魔数）
$emptyDir = Join-Path $env:TEMP "ps2x_empty_ffmpeg_dir"
New-Item -ItemType Directory -Force -Path $emptyDir | Out-Null
$env:PS2X_FFMPEG_DIR = $emptyDir
$env:PS2X_IPU_FFMPEG_DECODE = "1"
$env:PS2X_MPEG_ZERO_COPY = "1"
$env:PS2X_AUDIO_SWR_RESAMPLE = "1"
$env:PS2X_AUDIO_SWR_AB_VERIFY = "1"
$env:PS2X_RECORD_MP4 = "1"
$env:PS2X_RECORD_THREADS = "8"
.\build\Release\test_ffmpeg_degrade_offline.exe
```

### 2. 真机对照命令（待真机复测，不臆造 PASS）
```powershell
# A. MPEG 零拷贝池开关对照（默认 0 vs 1 + 性能计数）
Remove-Item Env:PS2X_FFMPEG_DIR, Env:PS2X_FFMPEG_DISABLE, Env:PS2X_FFMPEG_FORCE_MISSING_DLL -ErrorAction SilentlyContinue
$env:PS2X_MPEG_ZERO_COPY = "1"
$env:PS2X_MPEG_PERF_LOG = "1"
# 运行含 FMV 过场的复编译可执行文件，核对 [MPEG:PERF] 中 zcQueued > 0、convFallback=0、画面无花屏/丢帧

# B. 音频 swresample + AB 对照（48kHz -> 44.1kHz 真机重采样校验）
$env:PS2X_AUDIO_HOST_RATE = "44100"
$env:PS2X_AUDIO_SWR_RESAMPLE = "1"
$env:PS2X_AUDIO_SWR_AB_VERIFY = "1"
# 运行游戏，核对 [audio][A/B] block=... OK，无 mismatch 回退，听感无爆音/变调

# C. 单库缺失精准降级（仅禁用 swresample）
$env:PS2X_FFMPEG_FORCE_MISSING_DLL = "swresample"
# 核对日志 missing=[swresample] autoDisabled=[PS2X_AUDIO_SWR_RESAMPLE]，其余视频/录像开关不受影响
```

### 3. 预期开关状态、断言与状态标注

| 验证项 | 关键输入 env | 预期开关/行为断言 | 预期日志字段 | 当前状态 |
| :--- | :--- | :--- | :--- | :--- |
| 默认基线 | 全部未设置 | `ipuFfmpegDecode/mpegZeroCopy/audioSwrResample/audioSwrAbVerify/recordEnabled` 全 `false`；音频 48 kHz 直通 | 无 `[FFmpeg:Degrade]` 告警 | 待真机复测 |
| 空目录隔离降级 | `PS2X_FFMPEG_DIR=<空目录>` + 全开 + `PS2X_RECORD_THREADS=8` | 4 个开关全自动关；`recordThreads==2`；截图输出头为 `BM`（`0x42 0x4D`）；无 Windows 缺 DLL 弹窗 | `[FFmpeg:Degrade] missing=[avcodec,avformat,avutil,swscale,swresample] ... autoDisabled=[PS2X_IPU_FFMPEG_DECODE,PS2X_MPEG_ZERO_COPY,PS2X_AUDIO_SWR_RESAMPLE,PS2X_RECORD_MP4]` | 待真机复测 |
| 单库缺失隔离 | `PS2X_FFMPEG_FORCE_MISSING_DLL=swresample` + 全开 | 仅 `audioSwrResample/audioSwrAbVerify` 关，音频回退手写线性；MPEG/录像保持可用 | `[FFmpeg:Degrade] missing=[swresample] ... autoDisabled=[PS2X_AUDIO_SWR_RESAMPLE]` | 待真机复测 |
| 总开关禁用 | `PS2X_FFMPEG_DISABLE=1` + 全开 | 全库探针直接返回 `false`，全回退 CPU/手写/BMP | `[FFmpeg:Degrade] missing=[...] disabled=1 ... fallback=CPU/non-FFmpeg` | 待真机复测 |
| MPEG 零拷贝池 | `PS2X_MPEG_ZERO_COPY=1` + `PS2X_MPEG_PERF_LOG=1` | 4 槽环形池接管 YUV420P，满槽背压返回 0 字节，异常回退旧路径不丢帧 | `[MPEG:PERF] ... zcQueued=... legacyFallback=... convFallback=0 poolPush=... poolPop=...` | 待真机复测 |
| 音频 swr + AB | `PS2X_AUDIO_HOST_RATE=44100` + `PS2X_AUDIO_SWR_RESAMPLE=1` + `PS2X_AUDIO_SWR_AB_VERIFY=1` | 流式 `SwrContext` 重采样；超容差自动回退手写并熔断 | `[audio][A/B] block=... OK (refFrames=... swrFrames=... rmsDiff=... maxDiff=...)` | 待真机复测 |
| 录像与截图 | `PS2X_RECORD_MP4=1`（正常库）vs 缺库 | 正常库写 PNG（`\x89PNG`）与完整 MP4（含音频尾冲刷、丢帧 PTS 不停滞）；缺库静默关录像并落盘 BMP（`BM`） | 无崩溃、退出无竞态 | 待真机复测 |

> 注：若需验证 OS 加载器层面的纯 `PATH` 隔离（EXE 旁无 DLL 且 `PATH` 不含 FFmpeg），需在链接器启用 `/DELAYLOAD:avcodec-*.dll` 等延迟加载；否则 Windows 加载器会在进入 `main()` 前报 `0xc0000135`。日常无破坏实机降级验证以 `PS2X_FFMPEG_DIR=<空目录>`、`PS2X_FFMPEG_DISABLE=1`、`PS2X_FFMPEG_FORCE_MISSING_DLL` 为准。
WebChannel 会话已建立并关闭 (SID=dVRtmm...EF0A)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_455b700f751f26f0 requestId=r_95247faf78429780 responseId=rc_908fb1a863dcdc26
生成遥测: 出 24.2K tok · 解码 161.9 t/s (峰值 2132) · 端到端 127.3 t/s · 首字 32.6s · 总 189.6s
