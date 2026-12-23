// 单帧 RecordFrameAndTick 内部阶段探针快照（仅 enableStageProbe=true 时采集）
struct TickStageTiming
{
    uint64_t frameIndex = 0ull;
    double totalTickWallUs = 0.0;
    double commitWallUs = 0.0;
    double decayWallUs = 0.0;
    double windowAggWallUs = 0.0;
    double evalHotWallUs = 0.0;
    double adaptiveWallUs = 0.0;
    uint64_t tickThreadCycles = 0ull; // Windows QueryThreadCycleTime 差值（抢占期间不计入）
    uint32_t committedCount = 0u;
    uint32_t scannedDirtySlots = 0u;
    bool ranDecay = false;
    bool ranWindowAgg = false;
};