if (!enabled() || decodedFrame == nullptr ||
            decodedFrame->width <= 0 || decodedFrame->height <= 0 ||
            decodedFrame->data[0] == nullptr)
        {
            return false;
        }
        if (isFull())
        {
            ++m_perf.poolMissFull;
            ++m_perf.fallbackCount;
            return false;
        }