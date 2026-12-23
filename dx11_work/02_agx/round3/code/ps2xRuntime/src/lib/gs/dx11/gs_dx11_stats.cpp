#include "runtime/gs/dx11/gs_dx11_stats.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace ps2x::gs::dx11
{
namespace
{

constexpr const char *kDx11StatsReasonNames[kDx11RejectReasonCount] = {
    "OK",
    "DEVICE_UNREADY",
    "PRIM_TYPE",
    "SCISSOR_INVALID",
    "FB_PSM",
    "FBMSK_NONZERO",
    "SCANMSK_ACTIVE",
    "Z_PSM",
    "Z_WRITE_OR_TEST",
    "DATE",
    "ATE",
    "AFAIL_NOT_KEEP",
    "PABE",
    "FBA",
    "FGE",
    "DTHE",
    "COLCLAMP_MASK",
    "AA1",
    "ABE_UNSUPPORTED",
    "TEX_PSM",
    "TEX_CFG_BAD",
    "TEX_HW_OWNED_OVERLAP",
    "TEX_BATCH_OVERLAP",
    "DEGENERATE_OR_CULLED",
    "CAPABILITY_MISSING",
    "MIXED_STATE",
    "BBOX_OVERLAP",
    "TEXTURE_ENABLED",
};

bool ParseBoolEnvOnce(const char *name, bool defaultVal) noexcept
{
    const char *raw = std::getenv(name);
    if (!raw || raw[0] == '\0')
        return defaultVal;
    if (std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
        std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0 ||
        std::strcmp(raw, "ON") == 0)
    {
        return true;
    }
    if (std::strcmp(raw, "0") == 0 || std::strcmp(raw, "false") == 0 ||
        std::strcmp(raw, "FALSE") == 0 || std::strcmp(raw, "off") == 0 ||
        std::strcmp(raw, "OFF") == 0)
    {
        return false;
    }
    return defaultVal;
}

uint32_t ParseU32EnvOnce(const char *name, uint32_t defaultVal, uint32_t minVal, uint32_t maxVal) noexcept
{
    const char *raw = std::getenv(name);
    if (!raw || raw[0] == '\0')
        return defaultVal;
    char *endPtr = nullptr;
    const unsigned long parsed = std::strtoul(raw, &endPtr, 10);
    if (endPtr == raw)
        return defaultVal;
    if (parsed < minVal)
        return minVal;
    if (parsed > maxVal)
        return maxVal;
    return static_cast<uint32_t>(parsed);
}

} // namespace

const char *GetDx11RejectReasonNameByIndex(size_t index) noexcept
{
    if (index < kDx11RejectReasonCount)
        return kDx11StatsReasonNames[index];
    return "UNKNOWN";
}

GSDx11DebugStatsConfig LoadDx11DebugStatsConfigFromEnv() noexcept
{
    GSDx11DebugStatsConfig cfg{};
    cfg.enabled = ParseBoolEnvOnce("PS2X_DX11_DEBUG_STATS", false);
    cfg.logIntervalPresents = ParseU32EnvOnce("PS2X_DX11_DEBUG_STATS_INTERVAL", 120u, 1u, 60000u);
    return cfg;
}

std::string GSDx11StatsCollector::FormatStatsLine(const GSDx11StatsSnapshot &s)
{
    char header[512];
    std::snprintf(
        header,
        sizeof(header),
        "[PS2X][DX11][STATS] host_presents=%llu guest_flips=%llu "
        "accepted=%llu fallback_total=%llu fallback_dev_unready=%llu fallback_state=%llu "
        "joint_hit_pct=%.2f batches=%llu merged_prims=%llu avg_batch=%.2f "
        "ring_overflows=%llu fallback_batches=%llu "
        "guest_p95_ms=%.2f guest_p99_ms=%.2f guest_worst_ms=%.2f host_p95_ms=%.2f",
        static_cast<unsigned long long>(s.hostPresentCount),
        static_cast<unsigned long long>(s.guestFlipCount),
        static_cast<unsigned long long>(s.acceptedCount),
        static_cast<unsigned long long>(s.fallbackCount),
        static_cast<unsigned long long>(s.fallbackDeviceUnreadyCount),
        static_cast<unsigned long long>(s.fallbackStateUnsupportedCount),
        s.JointHitPercent(),
        static_cast<unsigned long long>(s.submittedBatches),
        static_cast<unsigned long long>(s.mergedPrimitives),
        s.AvgBatchPrimitives(),
        static_cast<unsigned long long>(s.ringOverflowCount),
        static_cast<unsigned long long>(s.fallbackBatchCount),
        s.guestP95Ms,
        s.guestP99Ms,
        s.guestWorstMs,
        s.hostP95Ms);

    std::string out(header);

    // Collect non-zero rejection reasons (excluding OK at index 0), sorted descending.
    std::vector<std::pair<uint64_t, size_t>> nonZero;
    nonZero.reserve(kDx11RejectReasonCount);
    for (size_t i = 1u; i < kDx11RejectReasonCount; ++i)
    {
        if (s.rejectCounts[i] > 0ull)
            nonZero.emplace_back(s.rejectCounts[i], i);
    }
    std::sort(nonZero.begin(), nonZero.end(), [](const auto &a, const auto &b) {
        if (a.first != b.first)
            return a.first > b.first;
        return a.second < b.second;
    });

    if (!nonZero.empty())
    {
        out += " top_rejects=";
        const size_t limit = std::min<size_t>(nonZero.size(), 8u);
        for (size_t i = 0u; i < limit; ++i)
        {
            if (i > 0u)
                out += ",";
            char item[96];
            std::snprintf(
                item,
                sizeof(item),
                "%s:%llu",
                GetDx11RejectReasonNameByIndex(nonZero[i].second),
                static_cast<unsigned long long>(nonZero[i].first));
            out += item;
        }
    }

    return out;
}

void GSDx11StatsCollector::OnPresentCompleted(uint64_t hostPresentCount,
                                              uint64_t guestFlipCount,
                                              double guestP95Ms,
                                              double guestP99Ms,
                                              double guestWorstMs,
                                              double hostP95Ms,
                                              double hostP99Ms,
                                              double hostWorstMs) noexcept
{
    // E.10: single bool check when diagnostics are OFF; zero formatting or I/O.
    if (!cfg_.enabled)
        return;

    snapshot_.hostPresentCount = hostPresentCount;
    snapshot_.guestFlipCount = guestFlipCount;
    snapshot_.guestP95Ms = guestP95Ms;
    snapshot_.guestP99Ms = guestP99Ms;
    snapshot_.guestWorstMs = guestWorstMs;
    snapshot_.hostP95Ms = hostP95Ms;
    snapshot_.hostP99Ms = hostP99Ms;
    snapshot_.hostWorstMs = hostWorstMs;

    ++presentsSinceLastLog_;
    if (presentsSinceLastLog_ >= cfg_.logIntervalPresents)
    {
        presentsSinceLastLog_ = 0u;
        const std::string line = FormatStatsLine(snapshot_);
        std::fprintf(stderr, "%s\n", line.c_str());
        std::fflush(stderr);
    }
}

} // namespace ps2x::gs::dx11