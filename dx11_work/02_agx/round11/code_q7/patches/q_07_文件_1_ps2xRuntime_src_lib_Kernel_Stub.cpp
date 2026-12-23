int m_swsWidth = 0;
            int m_swsHeight = 0;
            AVPixelFormat m_swsFormat = AV_PIX_FMT_NONE;
            std::unique_ptr<ps2x::MpegZeroCopyPipeline> m_zeroCopyPool;