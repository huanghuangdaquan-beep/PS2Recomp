void reset()
            {
                logPerfSummary("reset");
                // 解码上下文重置时，池内尚未消费的 AVFrame 引用也必须释放，避免跨序列残留。
                if (m_zeroCopyPool)
                {
                    m_zeroCopyPool->resetQueue();
                }
                if (m_swsCtx)
                {
                    sws_freeContext(m_swsCtx);
                    m_swsCtx = nullptr;
                }
                if (m_frame)
                {
                    av_frame_free(&m_frame);
                }
                if (m_packet)
                {
                    av_packet_free(&m_packet);
                }
                if (m_codecCtx)
                {
                    avcodec_free_context(&m_codecCtx);
                }
                if (m_parser)
                {
                    av_parser_close(m_parser);
                    m_parser = nullptr;
                }

                m_abVerifyScratch.clear();
                m_swsWidth = 0;
                m_swsHeight = 0;
                m_swsFormat = AV_PIX_FMT_NONE;
                m_initialized = false;
                m_drained = false;
            }

            ps2x::MpegZeroCopyPipeline *ensureZeroCopyPool()
            {
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();
                // 默认 PS2X_MPEG_ZERO_COPY=0 时绝不创建帧池，保持与旧路径调用序列等价。
                if (!cfg.mpegZeroCopy || !cfg.dllProbe.hasCoreVideo())
                {
                    return nullptr;
                }
                if (!m_zeroCopyPool)
                {
                    m_zeroCopyPool = std::make_unique<ps2x::MpegZeroCopyPipeline>(cfg.mpegPoolCapacity);
                }
                return m_zeroCopyPool.get();
            }

            bool isZeroCopyPoolFull() const noexcept
            {
                return m_zeroCopyPool && m_zeroCopyPool->enabled() && m_zeroCopyPool->isFull();
            }

            void logPerfSummary(const char *reason) const
            {
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();
                if (!cfg.mpegPerfLog || !m_zeroCopyPool)
                {
                    return;
                }
                const ps2x::MpegPerfSample s = m_zeroCopyPool->perfSample();
                std::cerr << "[MPEG:ZeroCopyPerf:" << (reason ? reason : "periodic") << "]"
                          << " pushed=" << s.framesPushed
                          << " popped=" << s.framesPopped
                          << " resetReleased=" << s.framesReleasedOnReset
                          << " missFull=" << s.poolMissFull
                          << " missAlloc=" << s.poolMissAlloc
                          << " convertedRgba=" << s.framesConvertedRgba
                          << " swsRebuilds=" << s.swsRebuilds
                          << " fallback=" << s.fallbackCount
                          << " totalConvertUs=" << s.totalConvertUs
                          << std::endl;
            }

            // 消费点转换：仅零拷贝描述符需要。支持复用外部 scratch 缓冲避免每帧堆分配；
            // 任何异常均回退到本 decoder 缓存的 m_swsCtx，并保证无条件弹出池槽维持 FIFO 对齐。
            bool materializeZeroCopyFrame(MpegDecodedFrame &frame, std::vector<uint8_t> *reusableScratch = nullptr)
            {
                if (!frame.fromZeroCopyPool)
                {
                    return true;
                }

                frame.fromZeroCopyPool = false;
                const int width = frame.width;
                const int height = frame.height;
                if (width <= 0 || height <= 0)
                {
                    // 即使元数据异常也必须弹出对应池槽，防止后续帧 FIFO 错位。
                    if (m_zeroCopyPool)
                    {
                        m_zeroCopyPool->popFront();
                    }
                    frame.rgba.clear();
                    return false;
                }

                const size_t requiredBytes = static_cast<size_t>(width) * static_cast<size_t>(height) * 4u;
                if (reusableScratch != nullptr)
                {
                    // 接管可复用缓冲容量，写回 guest 后再归还，实现稳态 0 次 RGBA 堆分配。
                    std::swap(frame.rgba, *reusableScratch);
                }
                frame.rgba.resize(requiredBytes);

                bool converted = false;
                if (m_zeroCopyPool && m_zeroCopyPool->enabled())
                {
                    converted = m_zeroCopyPool->convertFrontToRgba32(
                        frame.rgba.data(), width * 4, width, height, 0x80u);
                }

                const AVFrame *source = m_zeroCopyPool ? m_zeroCopyPool->peekFront() : nullptr;
                const auto &cfg = ps2x::getFfmpegRuntimeConfig();

                // 开启 PS2X_MPEG_AB_VERIFY=1 时，与本 decoder 的旧 sws_scale 路径做逐像素比对。
                if (converted && cfg.mpegAbVerify && source != nullptr &&
                    source->width == width && source->height == height)
                {
                    m_abVerifyScratch.resize(requiredBytes);
                    if (convertAvFrameWithLocalSws(source, width, height, m_abVerifyScratch.data()))
                    {
                        uint32_t maxDiff = 0u;
                        uint64_t diffPixels = 0u;
                        int firstX = -1;
                        int firstY = -1;
                        int firstCh = -1;
                        for (size_t i = 0; i + 3u < requiredBytes; i += 4u)
                        {
                            bool pxDiff = false;
                            for (int c = 0; c < 4; ++c)
                            {
                                const uint32_t a = frame.rgba[i + static_cast<size_t>(c)];
                                const uint32_t b = m_abVerifyScratch[i + static_cast<size_t>(c)];
                                const uint32_t d = a > b ? (a - b) : (b - a);
                                if (d > 0u)
                                {
                                    pxDiff = true;
                                    if (d > maxDiff)
                                        maxDiff = d;
                                    if (firstX < 0)
                                    {
                                        const size_t p = i / 4u;
                                        firstX = static_cast<int>(p % static_cast<size_t>(width));
                                        firstY = static_cast<int>(p / static_cast<size_t>(width));
                                        firstCh = c;
                                    }
                                }
                            }
                            if (pxDiff)
                                ++diffPixels;
                        }
                        if (diffPixels > 0u)
                        {
                            static uint32_t s_abMismatchLogCount = 0u;
                            if (s_abMismatchLogCount < 16u)
                            {
                                std::cerr << "[MPEG:AB_MISMATCH] size=" << width << "x" << height
                                          << " maxDiff=" << maxDiff
                                          << " diffPixels=" << diffPixels
                                          << " first=(" << firstX << "," << firstY << ",ch=" << firstCh << ")"
                                          << std::endl;
                                ++s_abMismatchLogCount;
                            }
                        }
                    }
                }

                // 池内 sws_scale 失败时，直接拿队首 AVFrame 走本 decoder 缓存的 m_swsCtx 兜底。
                if (!converted && source != nullptr &&
                    source->width == width && source->height == height)
                {
                    converted = convertAvFrameWithLocalSws(source, width, height, frame.rgba.data());
                }

                if (m_zeroCopyPool)
                {
                    m_zeroCopyPool->popFront();
                    const uint64_t popped = m_zeroCopyPool->perfSample().framesPopped;
                    if (cfg.mpegPerfLog && popped > 0u && (popped % 120u) == 0u)
                    {
                        logPerfSummary("periodic");
                    }
                }

                if (!converted)
                {
                    static uint32_t s_consumerConvertFailCount = 0u;
                    if (s_consumerConvertFailCount < 32u)
                    {
                        std::cerr << "[MPEG] zero-copy consumer conversion failed; emitted blank frame."
                                  << std::endl;
                        ++s_consumerConvertFailCount;
                    }
                    std::fill(frame.rgba.begin(), frame.rgba.end(), 0u);
                    for (int y = 0; y < height; ++y)
                    {
                        uint8_t *row = frame.rgba.data() + static_cast<size_t>(y) * width * 4u;
                        for (int x = 0; x < width; ++x)
                        {
                            row[x * 4u + 3u] = 0x80u;
                        }
                    }
                }
                return converted;
            }

            // 解码器异常退出/重置前调用：将队列中尚未消费的零拷贝帧按 FIFO 提前物化到各自 rgba，
            // 防止销毁 m_zeroCopyPool 后残留帧丢失像素或退化成 0x80 灰屏。
            void materializePendingZeroCopyFrames(std::deque<MpegDecodedFrame> &frames)
            {
                for (MpegDecodedFrame &pending : frames)
                {
                    if (pending.fromZeroCopyPool)
                    {
                        materializeZeroCopyFrame(pending, nullptr);
                    }
                }
            }