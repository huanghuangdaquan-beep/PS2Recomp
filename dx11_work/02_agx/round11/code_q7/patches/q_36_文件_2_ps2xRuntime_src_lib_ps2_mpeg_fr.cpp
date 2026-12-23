if (!m_ring[m_head].occupied || f == nullptr || f->data[0] == nullptr ||
            f->width <= 0 || f->height <= 0 || f->format == AV_PIX_FMT_NONE)
        {
            ++m_perf.fallbackCount;
            return false;
        }