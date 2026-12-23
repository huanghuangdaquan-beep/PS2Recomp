const size_t configured = capacity != 0u ? capacity : getFfmpegRuntimeConfig().mpegPoolCapacity;
        const size_t clamped = std::clamp(configured, kMinRingCapacity, kMaxRingCapacity);
        m_ring.resize(clamped);