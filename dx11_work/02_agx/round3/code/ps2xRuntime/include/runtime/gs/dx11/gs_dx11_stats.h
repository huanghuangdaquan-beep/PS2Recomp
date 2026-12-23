#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace ps2x::gs::dx11
{

// Exact 28-entry table aligned 1:1 with eval.cpp kReasonNames.
static constexpr size_t kDx11RejectReasonCount = 28u;

enum class GSDx11StatsRejectIndex : uint8_t
{
    Ok = 0,
    DeviceUnready = 1,
    PrimType = 2,
    ScissorInvalid = 3,
    FbPsm = 4,
    FbmskNonZero = 5,
    ScanmskActive = 6,
    ZPsm = 7,
    ZWriteOrTest = 8,
    Date = 9,
    Ate = 10,
    AfailNotKeep = 11,
    Pabe = 12,
    Fba = 13,
    Fge = 14,
    Dthe = 15,
    ColclampMask = 16,
    Aa1 = 17,
    AbeUnsupported = 18,
    TexPsm = 19,
    TexCfgBad = 20,
    TexHwOwnedOverlap = 21,
    TexBatchOverlap = 22,
    DegenerateOrCulled = 23,
    CapabilityMissing = 24,
    MixedState = 25,
    BboxOverlap = 26,
    TextureEnabled = 27,
};

const char *GetDx11RejectReasonNameByIndex(size_t index) noexcept;

// Plain, D3D11-header-free snapshot suitable for debug panels or env log dumps.
struct GSDx11StatsSnapshot
{
    uint64_t acceptedCount = 0ull;
    uint64_t fallbackCount = 0ull;                 // == fallbackDeviceUnreadyCount + fallbackStateUnsupportedCount
    uint64_t fallbackDeviceUnreadyCount = 0ull;    // !dxReady_ || deviceLost_
    uint64_t fallbackStateUnsupportedCount = 0ull; // device ready, rejected by eval/hazard/capability
    std::array<uint64_t, kDx11RejectReasonCount> rejectCounts{};

    uint64_t submittedBatches = 0ull;
    uint64_t mergedPrimitives = 0ull;
    uint64_t ringOverflowCount = 0ull;
    uint64_t fallbackBatchCount = 0ull;

    uint64_t hostPresentCount = 0ull;
    uint64_t guestFlipCount = 0ull;
    double guestP95Ms = 0.0;
    double guestP99Ms = 0.0;
    double guestWorstMs = 0.0;
    double hostP95Ms = 0.0;
    double hostP99Ms = 0.0;
    double hostWorstMs = 0.0;

    double JointHitPercent() const noexcept
    {
        const uint64_t total = acceptedCount + fallbackCount;
        return (total > 0ull) ? (100.0 * static_cast<double>(acceptedCount) / static_cast<double>(total)) : 0.0;
    }

    double AvgBatchPrimitives() const noexcept
    {
        return (submittedBatches > 0ull)
                   ? (static_cast<double>(mergedPrimitives) / static_cast<double>(submittedBatches))
                   : 0.0;
    }
};

struct GSDx11DebugStatsConfig
{
    // Controlled solely by PS2X_DX11_DEBUG_STATS (default OFF).
    // Strictly isolated from any other probe or event-ring switch (R2-41).
    bool enabled = false;
    // Controlled by PS2X_DX11_DEBUG_STATS_INTERVAL (default 120 host presents, clamped >= 1).
    uint32_t logIntervalPresents = 120u;
};

// Parsed ONCE at Initialize/config load (never called on Submit/Present hot path).
GSDx11DebugStatsConfig LoadDx11DebugStatsConfigFromEnv() noexcept;

// Pure stats collector: never influences admission or fallback control flow.
class GSDx11StatsCollector
{
public:
    void Configure(const GSDx11DebugStatsConfig &cfg) noexcept
    {
        cfg_ = cfg;
        presentsSinceLastLog_ = 0u;
    }

    void Reset() noexcept
    {
        snapshot_ = GSDx11StatsSnapshot{};
        presentsSinceLastLog_ = 0u;
    }

    bool IsEnabled() const noexcept { return cfg_.enabled; }

    inline void RecordAccepted() noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.acceptedCount;
        ++snapshot_.rejectCounts[static_cast<size_t>(GSDx11StatsRejectIndex::Ok)];
    }

    inline void RecordFallbackDeviceUnready() noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.fallbackCount;
        ++snapshot_.fallbackDeviceUnreadyCount;
        ++snapshot_.rejectCounts[static_cast<size_t>(GSDx11StatsRejectIndex::DeviceUnready)];
    }

    inline void RecordFallbackStateRejected(uint8_t reasonIndex) noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.fallbackCount;
        ++snapshot_.fallbackStateUnsupportedCount;
        if (reasonIndex < kDx11RejectReasonCount)
            ++snapshot_.rejectCounts[reasonIndex];
    }

    inline void RecordSubmittedBatch(uint32_t primitiveCount) noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.submittedBatches;
        snapshot_.mergedPrimitives += primitiveCount;
    }

    inline void RecordRingOverflow() noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.ringOverflowCount;
    }

    inline void RecordFallbackBatch() noexcept
    {
        if (!cfg_.enabled)
            return;
        ++snapshot_.fallbackBatchCount;
    }

    // Updates pacing summary and emits a single formatted log line every logIntervalPresents
    // when cfg_.enabled == true. Hot path when OFF is a single predicted branch.
    void OnPresentCompleted(uint64_t hostPresentCount,
                            uint64_t guestFlipCount,
                            double guestP95Ms,
                            double guestP99Ms,
                            double guestWorstMs,
                            double hostP95Ms,
                            double hostP99Ms,
                            double hostWorstMs) noexcept;

    GSDx11StatsSnapshot Snapshot() const noexcept { return snapshot_; }

    static std::string FormatStatsLine(const GSDx11StatsSnapshot &s);

private:
    GSDx11DebugStatsConfig cfg_{};
    GSDx11StatsSnapshot snapshot_{};
    uint32_t presentsSinceLastLog_ = 0u;
};

} // namespace ps2x::gs::dx11