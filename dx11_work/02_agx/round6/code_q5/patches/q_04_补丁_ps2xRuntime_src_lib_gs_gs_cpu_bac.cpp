if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const float ofyPx = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f);
        float rawMin = std::numeric_limits<float>::max();
        float rawMax = std::numeric_limits<float>::lowest();
        bool hasNan = false;
        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
        {
            if (std::isnan(batch.vertices[vi].y))
            {
                hasNan = true;
                break;
            }
            const float screenY = static_cast<float>(batch.vertices[vi].y) - ofyPx;
            rawMin = std::min(rawMin, screenY);
            rawMax = std::max(rawMax, screenY);
        }
        const int32_t scY0 = static_cast<int32_t>(batch.state.context.scissor.y0);
        const int32_t scY1 = static_cast<int32_t>(batch.state.context.scissor.y1);
        int32_t yMin = hasNan ? scY0 : static_cast<int32_t>(std::floor(rawMin));
        int32_t yMax = hasNan ? scY1 : static_cast<int32_t>(std::ceil(rawMax));
        if (yMax >= scY0 && yMin <= scY1)
        {
            yMin = std::max(yMin, scY0);
            yMax = std::min(yMax, scY1);
            if (yMin >= 0 && yMin <= yMax)
            {
                const uint32_t fbpBlocks = GSInternal::framePageBaseToBlock(batch.state.context.frame.fbp);
                const uint32_t fbwNorm = std::max<uint32_t>(batch.state.context.frame.fbw, 1u);
                m_liveDirtyDelta->RecordFrameRows(fbpBlocks,
                                                  fbwNorm,
                                                  batch.state.context.frame.psm,
                                                  static_cast<uint32_t>(yMin),
                                                  static_cast<uint32_t>(yMax));
            }
        }
    }