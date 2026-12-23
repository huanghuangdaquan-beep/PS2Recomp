if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(fbp, fbw, context.frame.psm, y0, y1);