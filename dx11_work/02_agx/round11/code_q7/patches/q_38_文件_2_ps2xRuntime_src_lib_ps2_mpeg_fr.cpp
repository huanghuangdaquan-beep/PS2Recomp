m_head = (m_head + 1u) % m_ring.size();
        --m_count;
        ++m_perf.framesPopped;
    }