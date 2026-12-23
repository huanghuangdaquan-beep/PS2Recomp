void GSCpuBackend::WriteVramUnlocked(uint32_t psm, uint32_t base, uint32_t bw, uint32_t x, uint32_t y, uint32_t value, bool recordDirty)
{
    if (!m_vram)
        return;
    uint32_t livePage = 0u;
    if (m_texturePageCache.LivePage(livePage) &&
        spanHasPage(pageSpan(base, bw, psm, x, y, x, y), livePage / GSMem::TexturePageCache::kPageSize))
        m_texturePageCache.Snapshot(m_vram);
    m_writeVramFuncs[psm & 0x3Fu](m_vram, base, bw, x, y, value);
    // 批量传输已按目的矩形一次性记脏，内循环传 recordDirty=false 避免逐像素重复记账。
    if (recordDirty && m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(base, std::max<uint32_t>(bw, 1u), static_cast<uint8_t>(psm), y, y);
}