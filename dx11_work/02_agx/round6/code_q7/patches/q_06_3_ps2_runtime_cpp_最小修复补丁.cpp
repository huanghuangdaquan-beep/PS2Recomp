static uint32_t extractLiveDisplayFbp(const GSRegisters *gsRegs) noexcept
{
    if (!gsRegs)
        return std::numeric_limits<uint32_t>::max();
    if ((gsRegs->pmode & 0x1ull) != 0ull)
        return static_cast<uint32_t>(gsRegs->dispfb1 & 0x1FFull);
    if ((gsRegs->pmode & 0x2ull) != 0ull)
        return static_cast<uint32_t>(gsRegs->dispfb2 & 0x1FFull);
    return static_cast<uint32_t>(gsRegs->dispfb1 & 0x1FFull);
}

static void UploadFrame(Texture2D &tex,
                        PS2Runtime *rt,
                        const GSRegisters *liveGsRegs,
                        uint32_t &outWidth,
                        uint32_t &outHeight)
{
    static const PS2Runtime *s_lastRuntime = nullptr;
    static uint64_t s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
    static bool s_hasLatchedInitialFrame = false;
    static uint32_t s_lastLiveDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
    static uint32_t s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
    static bool s_lastPreferred = false;
    static uint32_t s_lastWidth = 0u;
    static uint32_t s_lastHeight = 0u;
    static bool s_hasUploadedFrame = false;
    static bool s_lastWasFallback = false;
    static std::vector<uint8_t> s_scratch;
    static std::vector<uint8_t> s_uploadBuffer(DEFAULT_FB_SIZE, 0u);
    static ps2x::gs::present::UploadFramePlanState s_planState{};

    // 诊断开关：PS2X_PRESENT_UPLOAD_DEBUG=1 仅输出日志；正确性修复无条件生效
    static const bool s_presentUploadDebug = [] {
        const char *e = std::getenv("PS2X_PRESENT_UPLOAD_DEBUG");
        return e != nullptr && std::strcmp(e, "1") == 0;
    }();
    static const bool s_uploadOptimize = [] {
        const char *e = std::getenv("PS2X_UPLOAD_OPTIMIZE");
        return e == nullptr || std::strcmp(e, "0") != 0;
    }();

    const uint64_t currentTick = rt->eeScheduler().currentVSyncTick();
    if (rt != s_lastRuntime || (s_hasLatchedInitialFrame && currentTick < s_lastPresentationTick))
    {
        s_lastRuntime = rt;
        s_lastPresentationTick = std::numeric_limits<uint64_t>::max();
        s_hasLatchedInitialFrame = false;
        s_lastLiveDisplayFbp = std::numeric_limits<uint32_t>::max();
        s_lastDisplayFbp = std::numeric_limits<uint32_t>::max();
        s_lastSourceFbp = std::numeric_limits<uint32_t>::max();
        s_lastPreferred = false;
        s_lastWidth = 0u;
        s_lastHeight = 0u;
        s_hasUploadedFrame = false;
        s_lastWasFallback = false;
        s_planState.Reset();
    }

    static const bool s_perfLog = std::getenv("PS2X_PERF_LOG") != nullptr;
    static uint32_t s_blackFrames = 0u;
    static uint64_t s_lastBlackTick = 0u;
    static uint32_t s_lastBlackDisplayFbp = 0u;
    static uint32_t s_lastBlackSourceFbp = 0u;
    if (s_perfLog)
    {
        static auto s_lastReport = std::chrono::steady_clock::now();
        static uint64_t s_lastTick = currentTick;
        static uint32_t s_hostFrames = 0u;
        static uint64_t s_lastUnderruns = 0u;
        static uint64_t s_lastAudioDrops = 0u;
        static uint64_t s_lastPushed = 0u;
        ++s_hostFrames;
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = std::chrono::duration<double>(now - s_lastReport).count();
        if (elapsed >= 5.0)
        {
            const uint64_t underruns = spu2AudioUnderruns();
            const uint64_t audioDrops = spu2AudioLatencyDroppedFrames();
            const uint64_t pushed = spu2AudioPushedFrames();
            std::fprintf(stderr,
                         "[perf] vsync=%llu guest_vps=%.1f host_fps=%.1f black_frames=%u last_black(tick=%llu dispfbp=0x%x srcfbp=0x%x) audio_rate=%.0f audio_underruns=+%llu audio_dropped_frames=+%llu\n",
                         static_cast<unsigned long long>(currentTick),
                         static_cast<double>(currentTick - s_lastTick) / elapsed,
                         static_cast<double>(s_hostFrames) / elapsed,
                         s_blackFrames,
                         static_cast<unsigned long long>(s_lastBlackTick),
                         s_lastBlackDisplayFbp,
                         s_lastBlackSourceFbp,
                         static_cast<double>(pushed - s_lastPushed) / elapsed,
                         static_cast<unsigned long long>(underruns - s_lastUnderruns),
                         static_cast<unsigned long long>(audioDrops - s_lastAudioDrops));
            s_lastReport = now;
            s_lastTick = currentTick;
            s_hostFrames = 0u;
            s_blackFrames = 0u;
            s_lastUnderruns = underruns;
            s_lastAudioDrops = audioDrops;
            s_lastPushed = pushed;
        }
    }

    // 同 tick 双缓冲翻页或上帧兜底时强制重新 latch，避免用错旧场帧
    const uint32_t liveDisplayFbp = extractLiveDisplayFbp(liveGsRegs);
    const bool displayFlippedSameTick =
        liveGsRegs != nullptr && s_hasLatchedInitialFrame && liveDisplayFbp != s_lastLiveDisplayFbp;
    const bool needsLatch = !s_hasLatchedInitialFrame || currentTick != s_lastPresentationTick ||
                            displayFlippedSameTick || s_lastWasFallback;
    if (needsLatch)
    {
        rt->gs().latchHostPresentationFrame();
        s_lastPresentationTick = currentTick;
        s_lastLiveDisplayFbp = liveDisplayFbp;
        s_hasLatchedInitialFrame = true;
    }
    else if (s_hasUploadedFrame)
    {
        outWidth = (s_lastWidth != 0u) ? s_lastWidth : FB_WIDTH;
        outHeight = (s_lastHeight != 0u) ? s_lastHeight : DEFAULT_DISPLAY_HEIGHT;
        return;
    }

    s_scratch.clear();
    uint32_t width = 0u, height = 0u, displayFbp = 0u, sourceFbp = 0u;
    bool usedPreferredDisplaySource = false;
    if (!rt->gs().copyLatchedHostPresentationFrame(s_scratch, width, height,
                                                   &displayFbp, &sourceFbp, &usedPreferredDisplaySource))
    {
        Image blank = GenImageColor(FB_WIDTH, FB_HEIGHT, MAGENTA);
        UpdateTexture(tex, blank.data);
        UnloadImage(blank);
        outWidth = FB_WIDTH;
        outHeight = DEFAULT_DISPLAY_HEIGHT;
        s_lastWidth = outWidth;
        s_lastHeight = outHeight;
        // 标记兜底而非 s_hasUploadedFrame=true，允许下次立即重试
        s_lastWasFallback = true;
        s_planState.uploadBufferClean = false;
        return;
    }
    s_lastWasFallback = false;

    const size_t inferredRowBytes = ps2x::gs::present::InferScratchRowBytes(
        s_scratch.size(), width, height, FB_WIDTH, FB_HEIGHT);
    if (s_perfLog && needsLatch && !s_scratch.empty() && width != 0u && height != 0u && inferredRowBytes > 0u)
    {
        bool allBlack = true;
        const uint32_t checkW = std::min<uint32_t>(width, FB_WIDTH);
        const uint32_t checkH = std::min<uint32_t>(height, FB_HEIGHT);
        for (uint32_t y = 0; y < checkH && allBlack; ++y)
        {
            const size_t rowOff = static_cast<size_t>(y) * inferredRowBytes;
            if (rowOff + static_cast<size_t>(checkW) * 4u > s_scratch.size())
                break;
            const uint8_t *row = s_scratch.data() + rowOff;
            for (uint32_t x = 0; x < checkW; ++x)
            {
                if (row[x * 4u] != 0u || row[x * 4u + 1u] != 0u || row[x * 4u + 2u] != 0u)
                {
                    allBlack = false;
                    break;
                }
            }
        }
        if (allBlack)
        {
            ++s_blackFrames;
            s_lastBlackTick = currentTick;
            s_lastBlackDisplayFbp = displayFbp;
            s_lastBlackSourceFbp = sourceFbp;
        }
    }

    ps2x::gs::present::UploadFramePlanInput planIn{};
    planIn.scratchData = s_scratch.data();
    planIn.scratchSize = s_scratch.size();
    planIn.width = width;
    planIn.height = height;
    planIn.fbWidth = FB_WIDTH;
    planIn.fbHeight = FB_HEIGHT;
    planIn.displayFbp = displayFbp;
    planIn.sourceFbp = sourceFbp;
    planIn.usedPreferred = usedPreferredDisplaySource;
    planIn.uploadOptimize = s_uploadOptimize;
    planIn.normalizeOpaqueAlpha = true;

    const ps2x::gs::present::UploadFramePlanResult planRes =
        ps2x::gs::present::PrepareUploadBuffer(planIn, s_planState, s_uploadBuffer);
    UpdateTexture(tex, planRes.uploadPtr);

    if (s_presentUploadDebug)
    {
        static uint32_t s_diagCount = 0u;
        if (s_diagCount < 64u || displayFlippedSameTick || displayFbp != s_lastDisplayFbp ||
            sourceFbp != s_lastSourceFbp || usedPreferredDisplaySource != s_lastPreferred ||
            planRes.outWidth != s_lastWidth || planRes.outHeight != s_lastHeight ||
            planRes.nonOpaqueAlphaPixels > 0u)
        {
            std::fprintf(stderr,
                         "[present:upload] idx=%u tick=%llu flip=%u liveFbp=0x%x dispFbp=0x%x srcFbp=0x%x pref=%u "
                         "in=%ux%u out=%ux%u scratch=%zu srcPitch=%zu direct=%u clear=%s nonOpaqueA=%u\n",
                         s_diagCount, static_cast<unsigned long long>(currentTick),
                         displayFlippedSameTick ? 1u : 0u, liveDisplayFbp, displayFbp, sourceFbp,
                         usedPreferredDisplaySource ? 1u : 0u, width, height, planRes.outWidth, planRes.outHeight,
                         s_scratch.size(), planRes.inferredSrcRowBytes, planRes.usedDirectUpload ? 1u : 0u,
                         planRes.clearReason, planRes.nonOpaqueAlphaPixels);
        }
        ++s_diagCount;
    }

    s_lastDisplayFbp = displayFbp;
    s_lastSourceFbp = sourceFbp;
    s_lastPreferred = usedPreferredDisplaySource;
    s_lastWidth = (planRes.outWidth != 0u) ? planRes.outWidth : FB_WIDTH;
    s_lastHeight = (planRes.outHeight != 0u) ? planRes.outHeight : DEFAULT_DISPLAY_HEIGHT;
    outWidth = s_lastWidth;
    outHeight = s_lastHeight;
    s_hasUploadedFrame = true;
}