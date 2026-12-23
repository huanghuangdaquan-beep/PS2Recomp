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