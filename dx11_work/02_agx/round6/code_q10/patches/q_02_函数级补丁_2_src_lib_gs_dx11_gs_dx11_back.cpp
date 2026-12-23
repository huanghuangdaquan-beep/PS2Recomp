if (vertexRing_ && constRing_)
    {
        const GSDx11RingStats &vs = vertexRing_->Stats();
        const GSDx11RingStats &cs = constRing_->Stats();
        std::fprintf(stderr,
                     "  ring vtx(wrap=%llu disc=%llu noOw=%llu fb=%llu fail=%llu) "
                     "cb(wrap=%llu disc=%llu fail=%llu)\n",
                     static_cast<unsigned long long>(vs.wrapCount),
                     static_cast<unsigned long long>(vs.discardCount),
                     static_cast<unsigned long long>(vs.noOverwriteCount),
                     static_cast<unsigned long long>(vs.discardFallbackCount),
                     static_cast<unsigned long long>(vs.mapFailCount),
                     static_cast<unsigned long long>(cs.wrapCount),
                     static_cast<unsigned long long>(cs.discardCount),
                     static_cast<unsigned long long>(cs.mapFailCount));
    }