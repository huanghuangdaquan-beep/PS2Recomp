void GSCpuBackend::PerformLocalToLocalTransfer()
{
    if (!m_vram)
        return;

    const uint32_t rrw = m_transfer.trxreg.rrw;
    const uint32_t rrh = m_transfer.trxreg.rrh;
    const uint32_t total = rrw * rrh;
    if (total == 0u)
    {
        m_transferState.direction = 3u;
        return;
    }

    const uint32_t dbp = m_transfer.bitbltbuf.dbp;
    const uint32_t dbw = std::max<uint32_t>(m_transfer.bitbltbuf.dbw, 1u);
    const uint8_t dpsm = m_transfer.bitbltbuf.dpsm;
    const uint32_t dsay = m_transfer.trxpos.dsay;

    // R6-6 闭环：Local→Local 拷贝无论 dir 翻转与否，写入行集均为 [dsay, dsay + rrh - 1]；
    // dbp 已为块单位，越界时全量失效兜底。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const bool validRect = (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    for (uint32_t pixel = 0; pixel < total; ++pixel)
    {
        uint32_t x = pixel % rrw;
        uint32_t y = pixel / rrw;
        if ((m_transfer.trxpos.dir & 0x2u) != 0u)
            x = rrw - x - 1u;
        if ((m_transfer.trxpos.dir & 0x1u) != 0u)
            y = rrh - y - 1u;

        const uint32_t value = ReadVramUnlocked(m_transfer.bitbltbuf.spsm,
                                                m_transfer.bitbltbuf.sbp,
                                                std::max<uint32_t>(m_transfer.bitbltbuf.sbw, 1u),
                                                x + m_transfer.trxpos.ssax,
                                                y + m_transfer.trxpos.ssay);
        WriteVramUnlocked(dpsm,
                          dbp,
                          dbw,
                          x + m_transfer.trxpos.dsax,
                          y + dsay,
                          value,
                          /*recordDirty=*/false);
    }

    m_transferState.copiedPixels = total;
    m_transferState.direction = 3u;
}