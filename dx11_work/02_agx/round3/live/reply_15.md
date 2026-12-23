生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 优化 GPU 命中率放行策略与统计计数设计
模型输出:
本轮交付 **DX11 修复 #5（GPU 命中率放行策略 + 完整统计计数容器 + 默认关闭的 `PS2X_DX11_DEBUG_STATS` 暴露口径）**。

设计遵循第 E.2、E.10、E.13、E.16 条及 R2-41 / R2-80 约束（严格游戏无关；未证明安全的状态一律保序回退，不靠禁回退强行拉高覆盖率；统计与绘制/回退决策完全隔离；诊断默认 OFF，关闭时热路径仅 1 次 `bool` 读 + 预测分支；不改动 `GSRasterBackend` 16 个纯虚接口；不破坏 `PS2X_ENABLE_DX11` ON/OFF 双配置构建）。

---

### 一、GPU 放行策略清单（结合修复 #2 / #3 / #3b）

> **覆盖率口径说明（R2-80）**：命中率一律按实测联合事件 `joint_hit_pct = 100.0 * accepted / (accepted + fallback_state + fallback_dev_unready)` 统计（验收目标沿用联合覆盖口径如 99.98% / 97.98%）。`rejectCounts_` 按漏斗首次命中顺序记账，**严禁把各单项边际通过率相乘来估算联合覆盖率**（GS 寄存器状态高度相关，例如 `tme`、`abe`、`ztst` 常同时出现）。

| 维度 | 可进硬件路径（需对应 opt-in 开关与前置能力就绪） | 必须保序回退 `GSCpuBackend`（不硬凑） | 对应 `kReasonNames` |
| --- | --- | --- | --- |
| **设备/就绪态** | `dxReady_ && !deviceLost_` | 设备未初始化、软件光栅或设备丢失 | `DEVICE_UNREADY` |
| **图元与裁剪** | 有效三角形/条带/扇/Sprite（非退化、与 scissor 相交）、有效 scissor (`x0 <= x1 && y0 <= y1`) | 不支持图元类型、无效 scissor、退化/完全裁剪 | `PRIM_TYPE` / `SCISSOR_INVALID` / `DEGENERATE_OR_CULLED` |
| **帧缓冲与写掩码** | `CT32 / CT24 / CT16 / CT16S`；`fbmsk == 0` 或整字节通道掩码（HW_RT）；`scanmsk == 0` | 非整字节 `fbmsk`（按位掩码）、`scanmsk != 0`、不支持的 `FB_PSM` | `FB_PSM` / `FBMSK_NONZERO` / `SCANMSK_ACTIVE` |
| **纹理与 CLUT（修复 #3）** | `cfg.enableTextures=true` 且 `CT32/CT24/CT16/CT16S/T8/T4`、`CSM1`（`CT32/CT16/CT16S`）、`TEX1.MXL == 0`、`CLAMP.WMS/WMT <= 1`、纹理与 CLUT 页集均不与 FBP/ZBP/`hwOwned_`/`batchColor_`/`batchZ_` 相交；`t0/t1` 仅绑只读镜像 SRV | `cfg.enableTextures=false`；`T8H/T4HL/T4HH/Z*` 重解释；`CSM2`；`MXL > 0`；`REGION_CLAMP/REPEAT`；纹理或 CLUT 与任意写目标页重叠 | `TEXTURE_ENABLED` / `TEX_PSM` / `TEX_CFG_BAD` / `TEX_HW_OWNED_OVERLAP` / `TEX_BATCH_OVERLAP` |
| **混合（修复 #3b）** | `!abe`；或 `cfg.enableHwBlend=true` + HW_RT 路径 + `!pabe` + 选择子不含 `3` + `C != 1 (Ad)` + `(C != 2 \|\| FIX <= 0x80)` + `(C != 0 \|\| (As <= 0x80 && supportsDualSourceBlend))` + 可单 Pass 映射的 `(A,B,C,D)` | `cfg.enableHwBlend=false`；Legacy UAV 路径；`PABE=1`；`C==1 (Ad)`；`FIX > 0x80`；无法证明 `As <= 0x80`；无双源能力但需双源；不可映射方程 | `ABE_UNSUPPORTED` / `PABE` / `CAPABILITY_MISSING` |
| **深度与 Alpha 测试（修复 #3b）** | 基线：`ZTST=ALWAYS(1)` + `zmask` 屏蔽写深度；放宽（需 `cfg.enableHwDepth=true` + HW_RT + 有效 DSV + 已确认 `GSDx11DepthConvention != Unnormalized_NotReady` + ZBP 不与 FBP 重叠）：`ZTST=ALWAYS` 只写、`ZTST=GEQUAL/GREATER` 只读或读写、`ATE=1/ATST=0(NEVER)/AFAIL=1(FB_ONLY)` 走 `DepthEnable=TRUE, DepthWriteMask=ZERO` | `Unnormalized_NotReady`（E.13 禁止 `z=0` 冒充深度）；`AFAIL=2(ZB_ONLY)/3(RGB_ONLY)` 或非恒失败 `AFAIL=1`；`DATE=1`；不支持 `Z_PSM`；ZBP 与 FBP 重叠 | `Z_WRITE_OR_TEST` / `Z_PSM` / `ATE` / `AFAIL_NOT_KEEP` / `DATE` |
| **其他逐像素特性** | `!fge`、`!dthe`、`!aa1`、`fba == 0`、`colclamp == 1` | 雾化 `FGE`、抖动 `DTHE`、抗锯齿 `AA1`、`FBA != 0`、`COLCLAMP == 0 (MASK)`、合批内状态冲突或 UAV 路径 bbox 冲突（拆批仍无法容纳） | `FGE` / `DTHE` / `AA1` / `FBA` / `COLCLAMP_MASK` / `MIXED_STATE` / `BBOX_OVERLAP` |

---

=== FILE: include/runtime/gs/dx11/gs_dx11_stats.h ===
```cpp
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
```

=== FILE: src/lib/gs/dx11/gs_dx11_stats.cpp ===
```cpp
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
```

---

### 现有 DX11 文件的落盘补丁

=== FILE: include/runtime/gs/dx11/gs_dx11_backend.h ===
```cpp
// === 增量补丁：向 GSDx11Backend 增加非虚公有统计查询接口与成员（不改动 GSRasterBackend 16 个纯虚签名） ===
// 需包含：#include "runtime/gs/dx11/gs_dx11_stats.h"

public:
    ps2x::gs::dx11::GSDx11StatsSnapshot GetStatsSnapshot() const;
    void ResetStats();
    bool IsDebugStatsEnabled() const noexcept;

private:
    ps2x::gs::dx11::GSDx11StatsCollector stats_{};
```

=== FILE: src/lib/gs/dx11/gs_dx11_eval.cpp ===
```cpp
// === 完整辅助函数：将修复 #3（纹理）与修复 #3b（混合/深度）的细分拒绝原因精确映射回既有 GSDx11RejectReason ===
// 保证 eval.cpp 中所有拒绝分支均落入 kReasonNames 28 个枚举槽，且不改变原有拒绝语义。

GSDx11RejectReason MapTexRejectToEvalReason(ps2x::gs::dx11::GSDx11TexRejectCode code) noexcept
{
    switch (code)
    {
    case ps2x::gs::dx11::GSDx11TexRejectCode::FeatureDisabled:
        return GSDx11RejectReason::TextureEnabled;
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedTexPsm:
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClutPsm:
        return GSDx11RejectReason::TexPsm;
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClutStorageMode:
    case ps2x::gs::dx11::GSDx11TexRejectCode::UnsupportedClampMode:
    case ps2x::gs::dx11::GSDx11TexRejectCode::MipmapUnsupported:
    case ps2x::gs::dx11::GSDx11TexRejectCode::InvalidTexDimensions:
        return GSDx11RejectReason::TexCfgBad;
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsHwOwnedOrActiveBatch:
    case ps2x::gs::dx11::GSDx11TexRejectCode::ClutOverlapsWriteTarget:
        return GSDx11RejectReason::TexHwOwnedOverlap;
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsFramebuffer:
    case ps2x::gs::dx11::GSDx11TexRejectCode::OverlapsDepthBuffer:
        return GSDx11RejectReason::TexBatchOverlap;
    case ps2x::gs::dx11::GSDx11TexRejectCode::Accepted:
    default:
        return GSDx11RejectReason::Ok;
    }
}

GSDx11RejectReason MapBlendDepthRejectToEvalReason(ps2x::gs::dx11::GSDx11BlendDepthRejectReason reason) noexcept
{
    switch (reason)
    {
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendPabeUnsupported:
        return GSDx11RejectReason::Pabe;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendDualSourceUnavailable:
        return GSDx11RejectReason::CapabilityMissing;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendFeatureDisabled:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendRequiresHwRtPath:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendReservedSelector3:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendDestAlphaFactorUnsupported:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendFixOver128Unsupported:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendSourceAlphaOver128Risk:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::BlendEquationUnmappable:
        return GSDx11RejectReason::AbeUnsupported;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthUnsupportedZpsm:
        return GSDx11RejectReason::ZPsm;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::AlphaTestAfailUnsupported:
        return GSDx11RejectReason::AfailNotKeep;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthNoValidDsv:
        return GSDx11RejectReason::CapabilityMissing;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthFeatureDisabled:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthRequiresHwRtPath:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthUnnormalizedNotReady:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthOverlapsColorTarget:
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::DepthWriteOrCompareUnsupported:
        return GSDx11RejectReason::ZWriteOrTest;
    case ps2x::gs::dx11::GSDx11BlendDepthRejectReason::Accepted:
    default:
        return GSDx11RejectReason::Ok;
    }
}
```

=== FILE: src/lib/gs/dx11/gs_dx11_backend.cpp ===
```cpp
// === 完整落盘函数块：统计初始化、累加、复位、查询与 Present 定期日志输出 ===
// 1. 在 GSDx11Backend::Initialize 开头调用：
//      stats_.Configure(ps2x::gs::dx11::LoadDx11DebugStatsConfigFromEnv());
//      stats_.Reset();
// 2. 在 GSDx11Backend::Reset 中调用：
//      stats_.Reset();
//      framePacing_.Reset();

ps2x::gs::dx11::GSDx11StatsSnapshot GSDx11Backend::GetStatsSnapshot() const
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    return stats_.Snapshot();
}

void GSDx11Backend::ResetStats()
{
    std::lock_guard<std::recursive_mutex> lock(mtx_);
    stats_.Reset();
    framePacing_.Reset();
}

bool GSDx11Backend::IsDebugStatsEnabled() const noexcept
{
    return stats_.IsEnabled();
}

// === Submit 计数接入点（严格只读记录，不改变任何放行或回退分支） ===
// (a) 设备未就绪 / 设备丢失分支（原 backend.cpp 206 行）：
//       stats_.RecordFallbackDeviceUnready();
// (b) hwEvaluate 拒绝分支（原 backend.cpp 221-223 行）：
//       stats_.RecordFallbackStateRejected(static_cast<uint8_t>(evalResult.reason));
// (c) hwEvaluate 放行分支（原 backend.cpp 240 行）：
//       stats_.RecordAccepted();
// (d) FlushMergedBatchLocked 实际发出 GPU Draw 时：
//       stats_.RecordSubmittedBatch(batchPrimCount);
// (e) 顶点/常量环缓冲溢出切 spill 或强制 flush 时：
//       stats_.RecordRingOverflow();
// (f) 整批因状态冲突/溢出失败/设备丢失退回 CPU 时：
//       stats_.RecordFallbackBatch();

// === Present 尾部统计输出钩子（紧跟在 framePacing_.RecordAfterHarvest(...) 之后） ===
void GSDx11Backend::EmitDebugStatsOnPresentLocked() noexcept
{
    // E.10: 关闭时仅 1 次 bool 读 + 预测分支，零排序、零格式化、零 I/O。
    if (!stats_.IsEnabled())
        return;

    const ps2x::gs::dx11::GSDx11FramePacingSummary pacing = framePacing_.ComputeSummary();
    stats_.OnPresentCompleted(
        pacing.hostPresentCount,
        pacing.guestFlipCount,
        pacing.guestP95Ms,
        pacing.guestP99Ms,
        pacing.guestWorstMs,
        pacing.hostP95Ms,
        pacing.hostP99Ms,
        pacing.hostWorstMs);
}
```

=== FILE: CMakeLists.txt ===
```cmake
# === 增量补丁：仅在 WIN32 且 PS2X_ENABLE_DX11 为 ON 时加入 gs_dx11_stats.cpp ===
if(WIN32 AND PS2X_ENABLE_DX11)
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/dx11/gs_dx11_stats.cpp
    )
endif()
```

---

### 未验证 / 风险

1. **未实机编译与实测（HD 4400 / MSVC）**：以上代码未在目标仓库实际编译或运行，未实测开启 `PS2X_DX11_DEBUG_STATS=1` 后的实际 `joint_hit_pct`、`avg_batch` 及各 `top_rejects` 分布。
2. **`GSDx11RejectReason` 枚举数值序对齐（资料中未见 `gs_dx11_eval.h` 原文，需自行验证）**：`kDx11StatsReasonNames` 严格按提示中逐字列出的 28 个 `kReasonNames` 顺序排列；落地时请用 `static_assert(static_cast<size_t>(GSDx11RejectReason::TextureEnabled) == 27u)` 验证 `GSDx11RejectReason` 枚举值与 `kDx11StatsReasonNames` 下标逐项一致，防止枚举顺序错位导致日志理由张冠李戴。
3. **Debug Panel（raylib 叠层 UI）展示面（待实测 / 未验证）**：本轮已提供无 D3D11 头依赖的 `GSDx11Backend::GetStatsSnapshot()` 供前端查询，以及 `PS2X_DX11_DEBUG_STATS=1` 周期性 `stderr` 日志输出；但 `ps2xRuntime` 前端 raylib 渲染循环（资料中未见源码）尚未接入叠层 HUD 绘制，因此图形 Debug Panel 渲染属「待实测 / 未验证」。
4. **统计关闭时热路径开销验证**：`stats_.IsEnabled()` 在关闭时为单次成员 `bool` 读，无 `getenv` / 字符串操作；实际对 `guest_flip_hz` p95/p99 的零影响仍需在 i3-4170 + HD 4400 上做 ON/OFF 对照验证。
WebChannel 会话已建立并关闭 (SID=V6qj69...D9hA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_427495fe7c4c9a29 responseId=rc_61a7bf279ed01ed8
生成遥测: 出 6.6K tok · 解码 149.6 t/s (峰值 365) · 端到端 90.0 t/s · 首字 25.3s · 总 73.4s
