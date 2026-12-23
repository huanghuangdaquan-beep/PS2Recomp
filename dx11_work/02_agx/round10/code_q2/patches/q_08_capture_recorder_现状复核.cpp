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