uint64_t AcceptedCount() const noexcept { return acceptedCount_; }
    uint64_t FallbackCount() const noexcept { return fallbackCount_; }
    uint64_t RejectCount(GSDx11RejectReason r) const noexcept
    {
        const size_t idx = static_cast<size_t>(r);
        return idx < rejectCounts_.size() ? rejectCounts_[idx] : 0ull;
    }