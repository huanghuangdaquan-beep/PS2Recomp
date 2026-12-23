struct DirtyPresentStats
    {
        std::atomic<uint64_t> frames{0u};
        std::atomic<uint64_t> fullFrames{0u};
        std::atomic<uint64_t> totalRows{0u};
        std::atomic<uint64_t> decodedRows{0u};
        std::atomic<uint64_t> decodeNs{0u};
        std::chrono::steady_clock::time_point lastPrint = std::chrono::steady_clock::now();
    };

    void recordDirtyPresentStats(bool fullFrame, uint32_t totalRows, uint32_t decodedRows, uint64_t decodeNs)
    {
        static const bool enabled = ps2x::gs::cpu::LoadCpuDirtyPresentStatsEnabledFromEnv() || gsStatsEnabled();
        if (!enabled)
            return;
        static DirtyPresentStats s;
        s.frames.fetch_add(1u, std::memory_order_relaxed);
        if (fullFrame)
            s.fullFrames.fetch_add(1u, std::memory_order_relaxed);
        s.totalRows.fetch_add(totalRows, std::memory_order_relaxed);
        s.decodedRows.fetch_add(decodedRows, std::memory_order_relaxed);
        s.decodeNs.fetch_add(decodeNs, std::memory_order_relaxed);

        const auto now = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(now - s.lastPrint).count();
        if (sec < 5.0)
            return;
        s.lastPrint = now;
        const uint64_t frames = s.frames.exchange(0u, std::memory_order_relaxed);
        if (frames == 0u)
            return;
        const uint64_t full = s.fullFrames.exchange(0u, std::memory_order_relaxed);
        const uint64_t totR = s.totalRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t decR = s.decodedRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t ns = s.decodeNs.exchange(0u, std::memory_order_relaxed);
        std::fprintf(stderr,
                     "[gsdirty] frames=%llu full=%llu avg_decoded_rows=%.1f/%.1f (%.1f%%) avg_present_decode_ms=%.3f\n",
                     static_cast<unsigned long long>(frames),
                     static_cast<unsigned long long>(full),
                     static_cast<double>(decR) / static_cast<double>(frames),
                     static_cast<double>(totR) / static_cast<double>(frames),
                     totR ? (100.0 * static_cast<double>(decR) / static_cast<double>(totR)) : 0.0,
                     (static_cast<double>(ns) * 1e-6) / static_cast<double>(frames));
    }