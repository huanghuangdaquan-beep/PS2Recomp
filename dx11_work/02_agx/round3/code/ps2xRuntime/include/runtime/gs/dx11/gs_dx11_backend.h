// === 增量补丁：向 GSDx11Backend 增加非虚公有统计查询接口与成员（不改动 GSRasterBackend 16 个纯虚签名） ===
// 需包含：#include "runtime/gs/dx11/gs_dx11_stats.h"

public:
    ps2x::gs::dx11::GSDx11StatsSnapshot GetStatsSnapshot() const;
    void ResetStats();
    bool IsDebugStatsEnabled() const noexcept;

private:
    ps2x::gs::dx11::GSDx11StatsCollector stats_{};