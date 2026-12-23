// 仅在 enableStageProbe=true 时有效，供隔离复测读取最近一帧的细分阶段耗时与线程周期
    const TickStageTiming &LastTickStageTiming() const noexcept { return lastTickStage_; }
    size_t DirtyCandidateCount() const noexcept { return dirtyCandidateCount_; }