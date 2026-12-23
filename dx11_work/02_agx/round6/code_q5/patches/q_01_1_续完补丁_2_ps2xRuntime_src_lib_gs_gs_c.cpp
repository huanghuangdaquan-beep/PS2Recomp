void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;

    // 仅在活后端初始化/重置时解析一次开关，禁止在 Submit/Present 热路径调 getenv。
    const bool reqBookkeeping = ps2x::gs::cpu::LoadCpuDirtyPresentEnabledFromEnv();
    const bool reqRead = ps2x::gs::cpu::LoadCpuDirtyPresentReadEnabledFromEnv();
    m_dirtyPresentEnabled = reqBookkeeping;
    // 读侧行级解码强依赖写侧簿记；若仅设 READ=1 而未开 PRESENT=1，强制回退全帧防残影。
    m_dirtyPresentReadEnabled = reqBookkeeping && reqRead;

    if (!m_liveDirtyDelta)
        m_liveDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
    m_liveDirtyDelta->SetFullInvalidate();
    {
        std::lock_guard<std::mutex> capLock(m_captureMutex);
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        m_capturedDirtyDelta->SetFullInvalidate();
    }
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        if (!m_dirtyPresent)
            m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
        m_dirtyPresent->SetEnabled(m_dirtyPresentEnabled);
        m_dirtyPresent->InvalidateAll();
    }
}

void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    ps2x::gs::cpu::GSDirtyDelta takenDelta;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
        // 与 VRAM 快照在同一 m_mutex 临界区内抽走写侧增量，确保增量与该 vblank 帧严格对齐。
        if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        {
            takenDelta = *m_liveDirtyDelta;
            m_liveDirtyDelta->Clear();
        }
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
    if (m_dirtyPresentEnabled)
    {
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        // 连续多次 vblank 捕获未消费时合并增量，防止中间帧脏行丢失。
        m_capturedDirtyDelta->MergeFrom(takenDelta);
    }
}

void GSCpuBackend::BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept
{
    // 无状态解码视图：不触发 ResetUnlocked、不重读环境变量、不清空活后端簿记。
    m_vram = vram;
    m_vramSize = vramSize;
}

void GSCpuBackend::SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out,
                                               ps2x::gs::cpu::GSDirtyDelta &outDelta) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        outDelta.MergeFrom(*m_liveDirtyDelta);
        m_liveDirtyDelta->Clear();
    }
}