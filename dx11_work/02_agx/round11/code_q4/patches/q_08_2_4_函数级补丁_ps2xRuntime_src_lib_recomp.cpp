void RecompFeedbackEngine::RecordFrameAndTick(const FrameTelemetrySample &sample)
{
    // 关闭时零 QPC、零写缓冲
    if (!IsEnabled()) return;

    const bool probe = cfg_.enableStageProbe;
    std::chrono::steady_clock::time_point tickT0{};
    uint64_t cyclesT0 = 0ull;
    TickStageTiming stage{};
    if (probe)
    {
        stage.frameIndex = sample.frameIndex;
        tickT0 = std::chrono::steady_clock::now();
        cyclesT0 = ReadCurrentThreadCycles();
    }

    frameRing_[frameRingWrite_] = sample;
    frameRingWrite_ = (frameRingWrite_ + 1u) & (kFrameRingCapacity - 1u);
    if (frameRingCount_ < kFrameRingCapacity)
    {
        ++frameRingCount_;
    }

    ++totalFrames_;
    ++framesSinceWindow_;
    ++framesSinceDecay_;

    // 帧边界安全点提交后台已准备好的提升产物
    if (cfg_.enableHotPromotion)
    {
        const auto c0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        const uint32_t c = CommitReadyPromotionsOnMainThread();
        if (probe)
        {
            stage.committedCount = c;
            stage.commitWallUs = ElapsedUs(c0, std::chrono::steady_clock::now());
        }
    }

    // 指数衰减窗口：默认走原全表路径；开启增量开关后 O(1) 递增衰减代数，热路径惰性右移
    if (framesSinceDecay_ >= cfg_.decayWindowFrames)
    {
        const auto d0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (cfg_.enableIncrementalTick)
        {
            ++decayGeneration_; // O(1)，避免每 300 帧扫穿 256 KiB 热表
        }
        else
        {
            applyAgingDecay();
        }
        framesSinceDecay_ = 0u;
        if (probe)
        {
            stage.ranDecay = true;
            stage.decayWallUs = ElapsedUs(d0, std::chrono::steady_clock::now());
        }
    }

    // 周期窗口聚合：仅每 windowFrames 帧计算一次 p50/p95/p99
    if (framesSinceWindow_ >= cfg_.windowFrames)
    {
        const auto t0 = std::chrono::steady_clock::now();

        const size_t n = std::min(frameRingCount_, static_cast<size_t>(cfg_.windowFrames));
        std::array<float, kFrameRingCapacity> sortedMs{};
        double sumMs = 0.0;
        uint64_t fbSum = 0ull;
        uint64_t drawSum = 0ull;
        uint64_t primSum = 0ull;
        uint64_t stallSum = 0ull;

        for (size_t i = 0; i < n; ++i)
        {
            const size_t idx = (frameRingWrite_ + kFrameRingCapacity - 1u - i) & (kFrameRingCapacity - 1u);
            const auto &s = frameRing_[idx];
            sortedMs[i] = s.frameTimeMs;
            sumMs += static_cast<double>(s.frameTimeMs);
            fbSum += s.fallbackCount;
            drawSum += s.gsDraws;
            primSum += s.gsPrims;
            stallSum += s.vu1Stalls;
        }

        std::sort(sortedMs.begin(), sortedMs.begin() + static_cast<std::ptrdiff_t>(n));

        WindowAggregate agg{};
        agg.endFrameIndex = sample.frameIndex;
        agg.sampleCount = static_cast<uint32_t>(n);
        if (n > 0u)
        {
            agg.avgFrameMs = static_cast<float>(sumMs / static_cast<double>(n));
            agg.p50FrameMs = sortedMs[(n - 1u) * 50u / 100u];
            agg.p95FrameMs = sortedMs[(n - 1u) * 95u / 100u];
            agg.p99FrameMs = sortedMs[(n - 1u) * 99u / 100u];
            agg.maxFrameMs = sortedMs[n - 1u];
        }
        agg.totalFallbackCount = fbSum;
        agg.totalGsDraws = drawSum;
        agg.totalGsPrims = primSum;
        agg.totalVu1Stalls = stallSum;

        const auto aggEnd = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (probe)
        {
            stage.ranWindowAgg = true;
            stage.windowAggWallUs = ElapsedUs(t0, aggEnd);
        }

        if (cfg_.enableHotPromotion)
        {
            const auto e0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            if (cfg_.enableIncrementalTick)
            {
                evaluateHotCandidatesIncremental(probe ? &stage.scannedDirtySlots : nullptr);
            }
            else
            {
                evaluateHotCandidates();
            }
            if (probe)
            {
                stage.evalHotWallUs = ElapsedUs(e0, std::chrono::steady_clock::now());
            }
        }
        if (cfg_.enableAdaptiveSwitches)
        {
            const auto a0 = probe ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
            evaluateAdaptivePolicy(agg);
            if (probe)
            {
                stage.adaptiveWallUs = ElapsedUs(a0, std::chrono::steady_clock::now());
            }
        }

        const auto t1 = std::chrono::steady_clock::now();
        agg.overheadUs = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count());
        lastAggregate_ = agg;

        windowTotalCycles_ = 0ull;
        framesSinceWindow_ = 0u;
    }

    if (probe)
    {
        stage.tickThreadCycles = ReadCurrentThreadCycles() - cyclesT0;
        stage.totalTickWallUs = ElapsedUs(tickT0, std::chrono::steady_clock::now());
        lastTickStage_ = stage;
    }
}