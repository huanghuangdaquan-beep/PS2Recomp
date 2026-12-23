#if PS2X_HAS_FFMPEG
        // 仅当开关开启且核心 DLL 就绪时预分配 AVFrame 壳体；
        // PS2X_MPEG_ZERO_COPY=0 时零分配（若运行期热开，pushDecodedFrame 会按需补齐）。
        const auto &cfg = getFfmpegRuntimeConfig();
        if (cfg.mpegZeroCopy && cfg.dllProbe.hasCoreVideo())
        {
            for (auto &slot : m_ring)
                slot.frame = av_frame_alloc();
        }
#endif