void MpegZeroCopyPipeline::popFront()
    {
        if (m_count == 0u || m_ring.empty())
            return;