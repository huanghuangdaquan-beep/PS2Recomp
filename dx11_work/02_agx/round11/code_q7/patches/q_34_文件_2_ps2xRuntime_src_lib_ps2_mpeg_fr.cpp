if (!enabled() || dstRgba == nullptr || dstWidth <= 0 || dstHeight <= 0 ||
            dstStrideBytes < dstWidth * 4 || m_count == 0u)
            return false;

        const AVFrame *f = m_ring[m_head].frame;