bool convertAvFrameWithLocalSws(const AVFrame *source, int width, int height, uint8_t *dstRgba)
            {
                if (!source || !dstRgba || width <= 0 || height <= 0)
                {
                    return false;
                }
                const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(source->format);
                if (srcFormat == AV_PIX_FMT_NONE)
                {
                    return false;
                }
                if (!m_swsCtx || m_swsWidth != width || m_swsHeight != height || m_swsFormat != srcFormat)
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
                        return false;
                    }
                    m_swsWidth = width;
                    m_swsHeight = height;
                    m_swsFormat = srcFormat;
                }

                uint8_t *dstData[4] = {dstRgba, nullptr, nullptr, nullptr};
                int dstLinesize[4] = {width * 4, 0, 0, 0};
                const int rows = sws_scale(
                    m_swsCtx, source->data, source->linesize, 0, height,
                    dstData, dstLinesize);
                if (rows != height)
                {
                    return false;
                }
                for (int y = 0; y < height; ++y)
                {
                    uint8_t *row = dstRgba + static_cast<size_t>(y) * static_cast<size_t>(width) * 4u;
                    for (int x = 0; x < width; ++x)
                    {
                        row[x * 4u + 3u] = 0x80u;
                    }
                }
                return true;
            }

            bool receiveFrames(std::deque<MpegDecodedFrame> &frames)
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
                    // 必须在 pushDecodedFrame(av_frame_move_ref) 之前捕获 repeat_pict，
                    // 否则 move_ref 会重置 m_frame 导致 repeat_pict 恒读为 0。
                    const int repeatPict = std::max(0, m_frame->repeat_pict);
                    const AVPixelFormat srcFormat = static_cast<AVPixelFormat>(m_frame->format);
                    const int64_t pts90k = m_frame->best_effort_timestamp != AV_NOPTS_VALUE
                                               ? m_frame->best_effort_timestamp
                                               : -1;
                    const int64_t dts90k = m_frame->pkt_dts != AV_NOPTS_VALUE
                                               ? m_frame->pkt_dts
                                               : -1;

                    ps2x::MpegZeroCopyPipeline *pool = ensureZeroCopyPool();
                    const bool zeroCopyEligible =
                        pool != nullptr &&
                        width > 0 && height > 0 &&
                        (srcFormat == AV_PIX_FMT_YUV420P || srcFormat == AV_PIX_FMT_YUVJ420P);

                    // 入池成功时 AVBufferRef 已转移；入池失败（满/分配失败/格式不支持）时
                    // m_frame 仍有效，立即走旧 RGBA 转换路径，不丢帧、不打乱帧序。
                    if (zeroCopyEligible && pool->pushDecodedFrame(m_frame, pts90k, dts90k))
                    {
                        MpegDecodedFrame meta;
                        meta.width = width;
                        meta.height = height;
                        meta.repeatPict = repeatPict;
                        meta.pts90k = pts90k;
                        meta.fromZeroCopyPool = true;
                        frames.push_back(std::move(meta));
                        av_frame_unref(m_frame);
                        continue;
                    }

                    if (!convertFrame(frames))
                    {
                        av_frame_unref(m_frame);
                        return false;
                    }
                    av_frame_unref(m_frame);
                }
            }