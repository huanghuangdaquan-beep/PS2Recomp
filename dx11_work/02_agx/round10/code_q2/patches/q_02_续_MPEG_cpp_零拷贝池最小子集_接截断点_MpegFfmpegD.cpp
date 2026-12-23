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