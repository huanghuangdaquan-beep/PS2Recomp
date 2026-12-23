// private 新增辅助方法（均仅由主线程单写者调用）
    void syncEntryDecay(HotBlockEntry &e) const noexcept; // 仅 const 只读场景计算使用见下
    void applyLazyDecayToEntry(HotBlockEntry &e) noexcept;
    void markDirtyCandidate(size_t slotIdx, HotBlockEntry &e) noexcept;
    void evaluateHotCandidatesIncremental(uint32_t *outScannedSlots = nullptr) noexcept;

    // private 新增成员（总计 8 KiB，零堆分配）
    uint16_t decayGeneration_ = 0u;
    std::array<uint16_t, kHotTableCapacity> dirtyCandidateSlots_{};
    size_t dirtyCandidateCount_ = 0u;
    size_t incrementalEvalCursor_ = 0u;
    TickStageTiming lastTickStage_{};