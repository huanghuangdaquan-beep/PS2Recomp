// R6-6 闭环：BITBLTBUF.DBP 已是块单位（256B），不可再 <<5；无法界定有效矩形时全量失效兜底。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const uint32_t dsay = m_transfer.trxpos.dsay;
        const uint32_t rrh = m_transfer.trxreg.rrh;
        const bool validRect = (rrh > 0u) && (dsay < ps2x::gs::cpu::kCpuMaxScanlines) &&
                               (rrh <= ps2x::gs::cpu::kCpuMaxScanlines - dsay);
        if (validRect)
            m_liveDirtyDelta->RecordFrameRows(dbp, dbw, dpsm, dsay, dsay + rrh - 1u);
        else
            m_liveDirtyDelta->SetFullInvalidate();
    }

    if (bytesPerPixel != 0u)
    {
        auto writeDirectPixel = [&](const uint8_t *bytes)
        {
            uint32_t value = 0u;
            std::memcpy(&value, bytes, bytesPerPixel);
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, value, /*recordDirty=*/false);
            advancePixel(1u);
        };

        if (m_uploadCarryBytes != 0u)
        {
            const uint32_t take = std::min<uint32_t>(bytesPerPixel - m_uploadCarryBytes, sizeBytes);
            std::memcpy(m_uploadCarry.data() + m_uploadCarryBytes, data, take);
            m_uploadCarryBytes += take;
            offset = take;
            if (m_uploadCarryBytes < bytesPerPixel)
                return;
            m_uploadCarryBytes = 0u;
            writeDirectPixel(m_uploadCarry.data());
        }

        while (m_transferState.direction == 0u && sizeBytes - offset >= bytesPerPixel)
        {
            writeDirectPixel(data + offset);
            offset += bytesPerPixel;
        }

        if (m_transferState.direction == 0u && offset < sizeBytes)
        {
            m_uploadCarryBytes = sizeBytes - offset;
            std::memcpy(m_uploadCarry.data(), data + offset, m_uploadCarryBytes);
        }
        return;
    }

    while (offset < sizeBytes && m_transferState.direction == 0u)
    {
        switch (dpsm)
        {
        case GS_PSM_T8:
        case GS_PSM_T8H:
            WriteVramUnlocked(dpsm, dbp, dbw, m_transferState.x, m_transferState.y, data[offset++], /*recordDirty=*/false);
            advancePixel(1u);
            break;
        case GS_PSM_T4:
        case GS_PSM_T4HL:
        case GS_PSM_T4HH:
        {
            const uint8_t packed = data[offset++];
            const uint32_t firstPixel = m_transferState.copiedPixels;
            WriteVramUnlocked(dpsm, dbp, dbw,
                              dsax + column,
                              m_transfer.trxpos.dsay + row,
                              packed & 0x0Fu,
                              /*recordDirty=*/false);
            if (firstPixel + 1u < m_transferState.totalPixels)
            {
                const bool wraps = column + 1u >= rrw;
                WriteVramUnlocked(dpsm, dbp, dbw,
                                  dsax + (wraps ? column + 1u - rrw : column + 1u),
                                  m_transfer.trxpos.dsay + (wraps ? row + 1u : row),
                                  (packed >> 4u) & 0x0Fu,
                                  /*recordDirty=*/false);
            }
            advancePixel(std::min<uint32_t>(2u, m_transferState.totalPixels - firstPixel));
            break;
        }
        default:
            // 未知目标像素格式：保守全量失效，防止后续行级解码漏刷。
            if (m_dirtyPresentEnabled && m_liveDirtyDelta)
                m_liveDirtyDelta->SetFullInvalidate();
            return;
        }
    }
}