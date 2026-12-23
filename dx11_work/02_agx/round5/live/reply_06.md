生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[Agent 状态] 修复脏行跨帧保留逻辑并接入 AVX2 栅格化路径
[Agent 状态] 迁移脏行缓存至持久化对象以实现跨帧保留
[Agent 状态] 引入 AVX2 独立编译单元并建立运行时分派机制
[Agent 状态] 修复 UploadFrame 帧源切换时的缓冲区清理缺陷
[思考] 阅读附带的源代码文件เพื่อ分析后端实现
模型输出:
# Q6 补丁与裁决（CPU 三项）

---

## (a) 脏行簿记跨帧保留

### 裁决要点
- **失败点定位**：`GSCpuBackend::Present`（`gs_cpu_backend.cpp:4261-4305`）每帧调用 `snapshotBackend.Initialize(...)`，内部执行 `ResetUnlocked()` → `m_dirtyPresent->ConfigureFromEnv()` + `InvalidateAll()`，且权威簿记 `m_dirtyPresent` 挂在活后端上、`PresentFromLocalMemory` 从未读取它；同时异步模式（`m_async=true`）下 `CaptureFrameNow` 抓取的是历史 vblank 快照，若 `Present` 直接清空活后端 `m_dirtyPresent`，会吞掉 `CaptureFrameNow` 之后新写入的脏行，且与 GS 线程存在数据竞争。
- **架构裁决**：将脏行簿记拆为两部分，均不随 `snapshotBackend` 重建：
  1. **写侧增量累加器 `GSDirtyDelta`**（挂在活后端 `m_liveDirtyDelta`、`m_mutex` 保护；异步捕获侧挂 `m_capturedDirtyDelta`、`m_captureMutex` 保护）：`SubmitNow` / `WriteVramUnlocked` / `ClearFramebufferNow` / `UploadImageNow` 只向 `m_liveDirtyDelta` 记脏；`CaptureFrameNow` 在 `m_mutex` 下抽走 `m_liveDirtyDelta` 并合入 `m_capturedDirtyDelta`；`Present` 同步抓取（`!captured`）时在 `m_mutex` 下同时抽走两份增量，异步抓取（`captured`）时在 `m_captureMutex` 下抽走 `m_capturedDirtyDelta`。
  2. **读侧持久解码缓存 `m_dirtyPresent`**（挂在活后端，由 `m_presentCacheMutex` 保护，仅 Present 线程访问）：在锁外把本次抽出的 `GSDirtyDelta` 合入对应缓存槽，调用 `BeginPresentSlot` 得到**显示局部坐标**（已扣减 `sourceOriginY/dby`）的脏行掩码，交给无状态 `snapshotBackend` 仅解码脏行。
- **附带修补两处潜伏口径缺陷**：
  1. `UploadImageNow` 中 `BITBLTBUF.DBP` 本身已是**块单位（256B）**（见同函数 `WriteVramUnlocked(dpsm, dbp, ...)`），原代码 `dbp << 5u` 误按页单位左移，导致脏行键错配；修正为直接传 `dbp`。
  2. `gs_cpu_dirty_present.h` 原 `MarkFrameRowsDirty` 直接以 VRAM 行 `y0..y1` 写 `slot.dirtyRows`，未扣减 `slot.key.dby`（`sourceOriginY`），在 `dby != 0` 时与 `ProjectDirtyPagesToRows` 坐标系不一致；修正为在 `ApplyDirtyDelta` 中统一平移 `-slot.key.dby`。
- **保守默认与回退**：`PS2X_CPU_DIRTY_PRESENT` 保持默认 `0`（关闭，走原全帧解码路径）；新增统计开关 `PS2X_CPU_DIRTY_STATS` 默认 `0`（设为 `1` 每 5 秒输出解码行数与 Present 耗时）。

### 完整函数级补丁

#### 1. `ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h`（替换全文件，新增 `GSDirtyDelta`、`ApplyDirtyDelta`、坐标扣减与统计采样）

=== FILE: ps2xRuntime/src/lib/gs/gs_cpu_dirty_present.h ===
```h
#pragma once

#include "runtime/gs/gs_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace ps2x::gs::cpu
{

static constexpr uint32_t kCpuVramPages = 512u;          // 4 MiB / 8 KB
static constexpr uint32_t kCpuPageWords = kCpuVramPages / 64u;
static constexpr uint32_t kCpuMaxScanlines = 2048u;
static constexpr uint32_t kCpuRowWords = kCpuMaxScanlines / 64u;
static constexpr uint32_t kCpuCacheSlotCount = 2u;       // Covers double-buffered FBP A/B

struct GSDirtyScanlineMask
{
    std::array<uint64_t, kCpuRowWords> words{};
    bool fullFrame = true;

    void Clear() noexcept
    {
        words.fill(0ull);
        fullFrame = false;
    }

    void SetFullFrame() noexcept
    {
        words.fill(~0ull);
        fullFrame = true;
    }

    void SetRow(uint32_t y) noexcept
    {
        if (y >= kCpuMaxScanlines)
            return;
        words[y >> 6u] |= (1ull << (y & 63u));
    }

    void SetRowRange(uint32_t y0, uint32_t y1) noexcept
    {
        if (y0 >= kCpuMaxScanlines || y0 > y1)
            return;
        const uint32_t endY = std::min<uint32_t>(y1, kCpuMaxScanlines - 1u);
        for (uint32_t y = y0; y <= endY; ++y)
            SetRow(y);
    }

    bool TestRow(uint32_t y) const noexcept
    {
        if (fullFrame)
            return true;
        if (y >= kCpuMaxScanlines)
            return false;
        return (words[y >> 6u] & (1ull << (y & 63u))) != 0ull;
    }

    void UnionWith(const GSDirtyScanlineMask &other) noexcept
    {
        if (other.fullFrame)
        {
            SetFullFrame();
            return;
        }
        for (uint32_t i = 0u; i < kCpuRowWords; ++i)
            words[i] |= other.words[i];
    }

    // 将 VRAM 绝对行掩码平移 -originY 后合入显示局部坐标 [0, maxHeight-1]
    void UnionShiftedFrom(const GSDirtyScanlineMask &src, uint32_t originY, uint32_t maxHeight) noexcept
    {
        if (maxHeight == 0u)
            return;
        if (src.fullFrame)
        {
            SetFullFrame();
            return;
        }
        const uint32_t limit = std::min<uint32_t>(maxHeight, kCpuMaxScanlines);
        if (originY == 0u)
        {
            UnionWith(src);
            return;
        }
        for (uint32_t localY = 0u; localY < limit; ++localY)
        {
            const uint32_t vramY = originY + localY;
            if (vramY >= kCpuMaxScanlines)
                break;
            if (src.TestRow(vramY))
                SetRow(localY);
        }
    }

    bool ComputeDirtyBand(uint32_t maxHeight, uint32_t &outY0, uint32_t &outY1) const noexcept
    {
        if (maxHeight == 0u)
        {
            outY0 = 0u;
            outY1 = 0u;
            return false;
        }
        if (fullFrame)
        {
            outY0 = 0u;
            outY1 = maxHeight - 1u;
            return true;
        }
        uint32_t first = maxHeight;
        uint32_t last = 0u;
        const uint32_t limit = std::min<uint32_t>(maxHeight, kCpuMaxScanlines);
        for (uint32_t y = 0u; y < limit; ++y)
        {
            if (TestRow(y))
            {
                if (first == maxHeight)
                    first = y;
                last = y;
            }
        }
        if (first == maxHeight)
        {
            outY0 = 0u;
            outY1 = 0u;
            return false;
        }
        outY0 = first;
        outY1 = last;
        return true;
    }
};

struct GSCpuPresentCacheKey
{
    uint32_t fbp = 0u; // 统一使用块单位（256B），与 MarkFrameRowsDirty 一致
    uint32_t fbw = 0u;
    uint8_t psm = 0u;
    uint8_t alphaNormalize = 0u;
    uint8_t dualCrt = 0u;
    uint8_t interlaceMode = 0u; // SMODE2 bits [1:0]
    uint32_t dbx = 0u;
    uint32_t dby = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t hostWidth = 0u;
    uint32_t hostHeight = 0u;
    uint64_t bgcolor = 0ull;
    uint64_t pmode = 0ull;

    bool operator==(const GSCpuPresentCacheKey &o) const noexcept
    {
        return fbp == o.fbp && fbw == o.fbw && psm == o.psm &&
               alphaNormalize == o.alphaNormalize && dualCrt == o.dualCrt &&
               interlaceMode == o.interlaceMode &&
               dbx == o.dbx && dby == o.dby &&
               width == o.width && height == o.height &&
               hostWidth == o.hostWidth && hostHeight == o.hostHeight &&
               bgcolor == o.bgcolor && pmode == o.pmode;
    }

    bool operator!=(const GSCpuPresentCacheKey &o) const noexcept
    {
        return !(*this == o);
    }
};

inline bool LoadCpuDirtyPresentEnabledFromEnv() noexcept
{
    // 新路径默认关闭（0），保持旧全帧解码口径不变，可通过 PS2X_CPU_DIRTY_PRESENT=1 开启。
    const char *raw = std::getenv("PS2X_CPU_DIRTY_PRESENT");
    if (!raw || raw[0] == '\0')
        return false;
    return std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0;
}

inline bool LoadCpuDirtyPresentStatsEnabledFromEnv() noexcept
{
    const char *raw = std::getenv("PS2X_CPU_DIRTY_STATS");
    if (!raw || raw[0] == '\0')
        return false;
    return std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0;
}

inline uint32_t DirtyPresentPageWidth(uint8_t psm) noexcept
{
    return (psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 ||
            psm == GS_PSM_T4HL || psm == GS_PSM_T4HH)
               ? 128u
               : 64u;
}

inline uint32_t DirtyPresentPageHeight(uint8_t psm) noexcept
{
    switch (psm)
    {
    case GS_PSM_CT16:
    case GS_PSM_CT16S:
    case GS_PSM_Z16:
    case GS_PSM_Z16S:
    case GS_PSM_T8:
    case GS_PSM_T8H:
        return 64u;
    case GS_PSM_T4:
    case GS_PSM_T4HL:
    case GS_PSM_T4HH:
        return 128u;
    default:
        return 32u;
    }
}

// 写侧增量脏记录：脱离 Present 解码槽独立累积，支持异步 CaptureFrameNow 无锁竞争传递。
struct GSDirtyDelta
{
    struct FrameRecord
    {
        bool valid = false;
        uint32_t fbpBlocks = 0u;
        uint32_t fbwUnits = 0u;
        uint8_t psm = 0u;
        GSDirtyScanlineMask vramRows{};
        std::array<uint64_t, kCpuPageWords> touchedPages{};
    };

    bool fullInvalidate = false;
    std::array<FrameRecord, kCpuCacheSlotCount> frames{};
    // 超过 2 个不同目标缓冲时的溢出页集合，保守投影到所有缓存槽。
    std::array<uint64_t, kCpuPageWords> overflowPages{};

    void Clear() noexcept
    {
        fullInvalidate = false;
        for (auto &f : frames)
        {
            f.valid = false;
            f.vramRows.Clear();
            f.touchedPages.fill(0ull);
        }
        overflowPages.fill(0ull);
    }

    void SetFullInvalidate() noexcept
    {
        Clear();
        fullInvalidate = true;
    }

    void RecordFrameRows(uint32_t fbpBlocks,
                         uint32_t fbwUnits,
                         uint8_t psm,
                         uint32_t y0,
                         uint32_t y1) noexcept
    {
        if (fullInvalidate || y0 > y1)
            return;

        const uint32_t normFbw = std::max<uint32_t>(1u, fbwUnits);
        const uint32_t pageW = DirtyPresentPageWidth(psm);
        const uint32_t pageH = DirtyPresentPageHeight(psm);
        const uint32_t stridePixels = normFbw * 64u;
        const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
        const uint32_t basePage = (fbpBlocks >> 5u) & (kCpuVramPages - 1u);
        const uint32_t pyStart = y0 / pageH;
        const uint32_t pyEnd = y1 / pageH;

        std::array<uint64_t, kCpuPageWords> pages{};
        for (uint32_t py = pyStart; py <= pyEnd; ++py)
        {
            const uint32_t rowBase = basePage + py * stridePages;
            for (uint32_t px = 0u; px < stridePages; ++px)
            {
                const uint32_t p = (rowBase + px) & (kCpuVramPages - 1u);
                pages[p >> 6u] |= (1ull << (p & 63u));
            }
        }

        // 查找已记录的同目标槽或空槽；若已满则归入 overflowPages 做页级保守兜底。
        FrameRecord *dst = nullptr;
        for (auto &f : frames)
        {
            if (f.valid && f.fbpBlocks == fbpBlocks && f.fbwUnits == normFbw && f.psm == psm)
            {
                dst = &f;
                break;
            }
        }
        if (!dst)
        {
            for (auto &f : frames)
            {
                if (!f.valid)
                {
                    f.valid = true;
                    f.fbpBlocks = fbpBlocks;
                    f.fbwUnits = normFbw;
                    f.psm = psm;
                    f.vramRows.Clear();
                    f.touchedPages.fill(0ull);
                    dst = &f;
                    break;
                }
            }
        }

        if (dst)
        {
            dst->vramRows.SetRowRange(y0, y1);
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                dst->touchedPages[w] |= pages[w];
        }
        else
        {
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                overflowPages[w] |= pages[w];
        }
    }

    void MergeFrom(const GSDirtyDelta &other) noexcept
    {
        if (fullInvalidate)
            return;
        if (other.fullInvalidate)
        {
            SetFullInvalidate();
            return;
        }
        for (uint32_t w = 0u; w < kCpuPageWords; ++w)
            overflowPages[w] |= other.overflowPages[w];

        for (const auto &src : other.frames)
        {
            if (!src.valid)
                continue;
            FrameRecord *dst = nullptr;
            for (auto &f : frames)
            {
                if (f.valid && f.fbpBlocks == src.fbpBlocks && f.fbwUnits == src.fbwUnits && f.psm == src.psm)
                {
                    dst = &f;
                    break;
                }
            }
            if (!dst)
            {
                for (auto &f : frames)
                {
                    if (!f.valid)
                    {
                        f = src;
                        dst = &f;
                        break;
                    }
                }
            }
            else
            {
                dst->vramRows.UnionWith(src.vramRows);
                for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                    dst->touchedPages[w] |= src.touchedPages[w];
            }
            if (!dst)
            {
                for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                    overflowPages[w] |= src.touchedPages[w];
            }
        }
    }
};

class GSCpuDirtyPresentCache
{
public:
    struct Slot
    {
        bool valid = false;
        GSCpuPresentCacheKey key{};
        std::vector<uint8_t> rgba;
        // 统一存放显示局部坐标 [0, key.height-1] 的待解码脏行
        GSDirtyScanlineMask dirtyRows{};
        std::array<uint64_t, kCpuPageWords> dirtyPages{};
        uint64_t lastUseSeq = 0ull;
    };

    void ConfigureFromEnv() noexcept
    {
        enabled_ = LoadCpuDirtyPresentEnabledFromEnv();
        InvalidateAll();
    }

    void SetEnabled(bool enabled) noexcept
    {
        enabled_ = enabled;
        InvalidateAll();
    }

    bool IsEnabled() const noexcept { return enabled_; }

    void InvalidateAll() noexcept
    {
        for (auto &slot : slots_)
        {
            slot.valid = false;
            slot.dirtyRows.SetFullFrame();
            slot.dirtyPages.fill(~0ull);
        }
        lastDirtyY0_ = 0u;
        lastDirtyY1_ = 0u;
        lastWasFullFrame_ = true;
    }

    // 仅在 Present 线程（持 m_presentCacheMutex）调用：把自上次 Present 以来累积的写侧增量合入持久槽。
    void ApplyDirtyDelta(const GSDirtyDelta &delta) noexcept
    {
        if (!enabled_)
            return;
        if (delta.fullInvalidate)
        {
            InvalidateAll();
            return;
        }
        for (auto &slot : slots_)
        {
            if (!slot.valid)
                continue;
            // 溢出页保守作用于所有槽
            for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                slot.dirtyPages[w] |= delta.overflowPages[w];

            for (const auto &rec : delta.frames)
            {
                if (!rec.valid)
                    continue;
                if (slot.key.fbp == rec.fbpBlocks && slot.key.fbw == rec.fbwUnits && slot.key.psm == rec.psm)
                {
                    // 同目标布局：按 -dby 平移到显示局部行坐标，精确标脏
                    slot.dirtyRows.UnionShiftedFrom(rec.vramRows, slot.key.dby, slot.key.height);
                }
                else
                {
                    // 不同 FBP/FBW/PSM 别名写入：通过页集合保守投影
                    for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                        slot.dirtyPages[w] |= rec.touchedPages[w];
                }
            }
        }
    }

    // 兼容旧单线程直接标脏入口（单元测试/回退用）
    void MarkFrameRowsDirty(uint32_t fbpBlocks,
                            uint32_t fbwUnits,
                            uint8_t psm,
                            uint32_t y0,
                            uint32_t y1) noexcept
    {
        if (!enabled_)
            return;
        GSDirtyDelta d;
        d.RecordFrameRows(fbpBlocks, fbwUnits, psm, y0, y1);
        ApplyDirtyDelta(d);
    }

    void MarkSinglePixelDirty(uint32_t psm, uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
    {
        (void)x;
        MarkFrameRowsDirty(baseBlocks, bwUnits, static_cast<uint8_t>(psm), y, y);
    }

    // 获取持久缓存槽并计算本帧需解码的显示局部行掩码；不安全模式（如隔行场模式 INT=1, FFMD=0）返回 nullptr 回退全帧。
    Slot *BeginPresentSlot(const GSCpuPresentCacheKey &key, GSDirtyScanlineMask &outRowsToDecode) noexcept
    {
        if (!enabled_)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        const bool isInterlacedFieldMode = (key.interlaceMode == 1u);
        if (isInterlacedFieldMode || key.dualCrt != 0u)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        const size_t requiredBytes =
            static_cast<size_t>(key.hostWidth) * static_cast<size_t>(key.hostHeight) * 4u;
        if (requiredBytes == 0u)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        Slot *chosen = nullptr;
        for (auto &slot : slots_)
        {
            if (slot.valid && slot.key == key && slot.rgba.size() == requiredBytes)
            {
                chosen = &slot;
                break;
            }
        }

        if (!chosen)
        {
            chosen = &slots_[0];
            for (uint32_t i = 1u; i < kCpuCacheSlotCount; ++i)
            {
                if (!slots_[i].valid || slots_[i].lastUseSeq < chosen->lastUseSeq)
                    chosen = &slots_[i];
            }
            chosen->valid = true;
            chosen->key = key;
            chosen->rgba.assign(requiredBytes, 0u);
            chosen->dirtyRows.SetFullFrame();
            chosen->dirtyPages.fill(0ull);
        }

        chosen->lastUseSeq = ++useSeq_;

        outRowsToDecode = chosen->dirtyRows;
        if (!outRowsToDecode.fullFrame)
        {
            ProjectDirtyPagesToRows(*chosen, outRowsToDecode);
        }

        lastWasFullFrame_ = outRowsToDecode.fullFrame;
        if (!outRowsToDecode.ComputeDirtyBand(key.height, lastDirtyY0_, lastDirtyY1_))
        {
            lastDirtyY0_ = 0u;
            lastDirtyY1_ = 0u;
        }

        // 清空本槽脏状态；调用方随即完成 outRowsToDecode 行的解码。
        chosen->dirtyRows.Clear();
        chosen->dirtyPages.fill(0ull);
        return chosen;
    }

    void GetLastPresentDirtyRowBand(uint32_t &outY0, uint32_t &outY1, bool &outFullFrame) const noexcept
    {
        outY0 = lastDirtyY0_;
        outY1 = lastDirtyY1_;
        outFullFrame = lastWasFullFrame_;
    }

private:
    static void ProjectDirtyPagesToRows(const Slot &slot, GSDirtyScanlineMask &outRows) noexcept
    {
        bool anyDirtyPage = false;
        for (uint64_t w : slot.dirtyPages)
        {
            if (w != 0ull)
            {
                anyDirtyPage = true;
                break;
            }
        }
        if (!anyDirtyPage)
            return;

        const uint32_t pageW = DirtyPresentPageWidth(slot.key.psm);
        const uint32_t pageH = DirtyPresentPageHeight(slot.key.psm);
        const uint32_t stridePixels = std::max<uint32_t>(1u, slot.key.fbw) * 64u;
        const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
        const uint32_t basePage = (slot.key.fbp >> 5u) & (kCpuVramPages - 1u);

        const uint32_t pyStart = slot.key.dby / pageH;
        const uint32_t pyEnd = (slot.key.dby + std::max<uint32_t>(1u, slot.key.height) - 1u) / pageH;

        for (uint32_t py = pyStart; py <= pyEnd; ++py)
        {
            const uint32_t rowBase = basePage + py * stridePages;
            bool pageRowDirty = false;
            for (uint32_t px = 0u; px < stridePages; ++px)
            {
                const uint32_t p = (rowBase + px) & (kCpuVramPages - 1u);
                if ((slot.dirtyPages[p >> 6u] & (1ull << (p & 63u))) != 0ull)
                {
                    pageRowDirty = true;
                    break;
                }
            }
            if (pageRowDirty)
            {
                const uint32_t localY0 = (py * pageH > slot.key.dby) ? (py * pageH - slot.key.dby) : 0u;
                const uint32_t localY1 =
                    std::min<uint32_t>(slot.key.height - 1u, (py + 1u) * pageH - 1u - slot.key.dby);
                if (localY0 <= localY1)
                    outRows.SetRowRange(localY0, localY1);
            }
        }
    }

    bool enabled_ = false;
    std::array<Slot, kCpuCacheSlotCount> slots_{};
    uint64_t useSeq_ = 0ull;
    uint32_t lastDirtyY0_ = 0u;
    uint32_t lastDirtyY1_ = 0u;
    bool lastWasFullFrame_ = true;
};

} // namespace ps2x::gs::cpu
```
=== END FILE ===

#### 2. `ps2xRuntime/include/runtime/gs/gs_cpu_backend.h`（函数级补丁：前向声明、签名扩展与成员增补）
- **落点 1**：文件顶部前向声明处（替换原 `class GSCpuDirtyPresentCache;` 行）：
```h
namespace ps2x
{
namespace gs
{
namespace cpu
{
class GSCpuDirtyPresentCache;
struct GSDirtyDelta;
struct GSDirtyScanlineMask;
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
} // namespace cpu
} // namespace gs
} // namespace ps2x
```
- **落点 2**：`private:` 区域 `PresentFromLocalMemory` / `CopyFrameToHostRgba` 声明处（替换原两行声明，并新增 `BindSnapshotMemoryView` 与 `SnapshotVramAndTakeDirtyNow`）：
```h
    void BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept;
    void SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out, ps2x::gs::cpu::GSDirtyDelta &outDelta) const;

    PresentationFrame PresentFromLocalMemory(const GSPresentationRequest &request,
                                             ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache = nullptr,
                                             const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta = nullptr);
    bool CopyFrameToHostRgba(const GSFrameReg &frame,
                             uint32_t width,
                             uint32_t height,
                             std::vector<uint8_t> &outPixels,
                             bool preserveAlpha,
                             bool useLocalMemoryLayout,
                             bool frameBaseIsPages,
                             uint32_t sourceOriginX,
                             uint32_t sourceOriginY,
                             const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode = nullptr,
                             uint32_t *outDecodedRows = nullptr) const;
```
- **落点 3**：类尾成员区（替换原 `m_dirtyPresent` 与 `m_cpuAvx2` 声明）：
```h
    // 读侧持久脏行解码缓存（挂在活后端，不随 snapshotBackend 重建；仅 Present 线程持 m_presentCacheMutex 访问）。
    mutable std::mutex m_presentCacheMutex;
    std::unique_ptr<ps2x::gs::cpu::GSCpuDirtyPresentCache> m_dirtyPresent;
    // 写侧增量脏记录：m_liveDirtyDelta 受 m_mutex 保护，m_capturedDirtyDelta 受 m_captureMutex 保护。
    mutable std::unique_ptr<ps2x::gs::cpu::GSDirtyDelta> m_liveDirtyDelta;
    mutable std::unique_ptr<ps2x::gs::cpu::GSDirtyDelta> m_capturedDirtyDelta;
    bool m_dirtyPresentEnabled = false;
    // 运行时 AVX2 探测结果与函数指针分派（见 (b) 项；PS2X_CPU_AVX2 默认 0）。
    bool m_cpuAvx2 = false;
    ps2x::gs::cpu::FillCt32Span32Fn m_fillCt32Span32 = nullptr;
```

#### 3. `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（函数级补丁）
- **落点 1**：匿名命名空间内新增 Present 脏行统计采样（插入到 `countNonBlackPixels` 之后）：
```cpp
    struct DirtyPresentStats
    {
        std::atomic<uint64_t> frames{0u};
        std::atomic<uint64_t> fullFrames{0u};
        std::atomic<uint64_t> totalRows{0u};
        std::atomic<uint64_t> decodedRows{0u};
        std::atomic<uint64_t> decodeNs{0u};
        std::chrono::steady_clock::time_point lastPrint = std::chrono::steady_clock::now();
    };

    void recordDirtyPresentStats(bool fullFrame, uint32_t totalRows, uint32_t decodedRows, uint64_t decodeNs)
    {
        static const bool enabled = ps2x::gs::cpu::LoadCpuDirtyPresentStatsEnabledFromEnv() || gsStatsEnabled();
        if (!enabled)
            return;
        static DirtyPresentStats s;
        s.frames.fetch_add(1u, std::memory_order_relaxed);
        if (fullFrame)
            s.fullFrames.fetch_add(1u, std::memory_order_relaxed);
        s.totalRows.fetch_add(totalRows, std::memory_order_relaxed);
        s.decodedRows.fetch_add(decodedRows, std::memory_order_relaxed);
        s.decodeNs.fetch_add(decodeNs, std::memory_order_relaxed);

        const auto now = std::chrono::steady_clock::now();
        const double sec = std::chrono::duration<double>(now - s.lastPrint).count();
        if (sec < 5.0)
            return;
        s.lastPrint = now;
        const uint64_t frames = s.frames.exchange(0u, std::memory_order_relaxed);
        if (frames == 0u)
            return;
        const uint64_t full = s.fullFrames.exchange(0u, std::memory_order_relaxed);
        const uint64_t totR = s.totalRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t decR = s.decodedRows.exchange(0u, std::memory_order_relaxed);
        const uint64_t ns = s.decodeNs.exchange(0u, std::memory_order_relaxed);
        std::fprintf(stderr,
                     "[gsdirty] frames=%llu full=%llu avg_decoded_rows=%.1f/%.1f (%.1f%%) avg_present_decode_ms=%.3f\n",
                     static_cast<unsigned long long>(frames),
                     static_cast<unsigned long long>(full),
                     static_cast<double>(decR) / static_cast<double>(frames),
                     static_cast<double>(totR) / static_cast<double>(frames),
                     totR ? (100.0 * static_cast<double>(decR) / static_cast<double>(totR)) : 0.0,
                     (static_cast<double>(ns) * 1e-6) / static_cast<double>(frames));
    }
```
- **落点 2**：`GSCpuBackend::ResetUnlocked`（完整替换）：
```cpp
void GSCpuBackend::ResetUnlocked()
{
    m_clut.fill(0u);
    m_clutCbp.fill(0u);
    m_clutGeneration = nextClutGeneration();
    m_texturePageCache.Invalidate();
    m_transfer = {};
    m_transfer.direction = 3u;
    m_transferState = {};
    m_transferState.direction = 3u;
    m_localToHostBuffer.clear();
    m_localToHostReadPos = 0u;
    m_uploadCarryBytes = 0u;

    // 仅在活后端初始化/重置时读取开关；默认 0（走旧全帧路径）。
    m_dirtyPresentEnabled = ps2x::gs::cpu::LoadCpuDirtyPresentEnabledFromEnv();
    if (!m_liveDirtyDelta)
        m_liveDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
    m_liveDirtyDelta->SetFullInvalidate();
    {
        std::lock_guard<std::mutex> capLock(m_captureMutex);
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        m_capturedDirtyDelta->SetFullInvalidate();
    }
    {
        std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
        if (!m_dirtyPresent)
            m_dirtyPresent = std::make_unique<ps2x::gs::cpu::GSCpuDirtyPresentCache>();
        m_dirtyPresent->SetEnabled(m_dirtyPresentEnabled);
    }
}
```
- **落点 3**：4 处写侧记脏点改写为记录到 `m_liveDirtyDelta`（受当前已持有的 `m_mutex` 保护，无锁竞争）：
  - `SubmitNow`（替换 `if (m_dirtyPresent) { ... }` 块）：
    ```cpp
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const float ofyPx = static_cast<float>(batch.state.context.xyoffset.ofy) * (1.0f / 16.0f);
        float rawMin = std::numeric_limits<float>::max();
        float rawMax = std::numeric_limits<float>::lowest();
        for (uint32_t vi = 0u; vi < batch.vertexCount; ++vi)
        {
            const float screenY = static_cast<float>(batch.vertices[vi].y) - ofyPx;
            rawMin = std::min(rawMin, screenY);
            rawMax = std::max(rawMax, screenY);
        }
        const int32_t scY0 = static_cast<int32_t>(batch.state.context.scissor.y0);
        const int32_t scY1 = static_cast<int32_t>(batch.state.context.scissor.y1);
        int32_t yMin = static_cast<int32_t>(std::floor(rawMin));
        int32_t yMax = static_cast<int32_t>(std::ceil(rawMax));
        if (yMax >= scY0 && yMin <= scY1)
        {
            yMin = std::max(yMin, scY0);
            yMax = std::min(yMax, scY1);
            if (yMin >= 0 && yMin <= yMax)
            {
                const uint32_t fbpBlocks = batch.state.context.frame.fbp << 5u;
                m_liveDirtyDelta->RecordFrameRows(fbpBlocks,
                                                  batch.state.context.frame.fbw,
                                                  batch.state.context.frame.psm,
                                                  static_cast<uint32_t>(yMin),
                                                  static_cast<uint32_t>(yMax));
            }
        }
    }
    ```
  - `WriteVramUnlocked`（替换 `if (m_dirtyPresent) ...`）：
    ```cpp
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(base, bw, static_cast<uint8_t>(psm), y, y);
    ```
  - `UploadImageNow`（替换 `if (m_dirtyPresent) { ... }`，同时修复 `dbp` 块单位口径）：
    ```cpp
    // BITBLTBUF.DBP 本身已是块单位（256B），直接传 dbp，不可再 <<5。
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        const uint32_t bandY0 = m_transfer.trxpos.dsay;
        const uint32_t bandY1 = bandY0 + m_transfer.trxreg.rrh - 1u;
        m_liveDirtyDelta->RecordFrameRows(dbp, dbw, dpsm, bandY0, bandY1);
    }
    ```
  - `ClearFramebufferNow`（替换 `if (m_dirtyPresent) ...`）：
    ```cpp
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        m_liveDirtyDelta->RecordFrameRows(fbp, fbw, context.frame.psm, y0, y1);
    ```
- **落点 4**：`CaptureFrameNow` + 新增 `BindSnapshotMemoryView` & `SnapshotVramAndTakeDirtyNow`（完整替换 `CaptureFrameNow` 并在其后插入两个辅助函数）：
```cpp
void GSCpuBackend::CaptureFrameNow(const GSPresentationRequest &display)
{
    ps2x::gs::cpu::GSDirtyDelta takenDelta;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        FlushPendingUnlocked(FlushReason::Capture);
        if (!m_vram || m_vramSize == 0u)
            return;
        m_captureScratch.resize(m_vramSize);
        std::memcpy(m_captureScratch.data(), m_vram, m_vramSize);
        // 在同一 m_mutex 下抽走截至本次 vblank 的写侧脏增量，确保与 m_captureScratch 严格对齐。
        if (m_dirtyPresentEnabled && m_liveDirtyDelta)
        {
            takenDelta = *m_liveDirtyDelta;
            m_liveDirtyDelta->Clear();
        }
    }
    std::lock_guard<std::mutex> lock(m_captureMutex);
    m_capturedVram.swap(m_captureScratch);
    m_capturedDisplay = display;
    if (m_dirtyPresentEnabled)
    {
        if (!m_capturedDirtyDelta)
            m_capturedDirtyDelta = std::make_unique<ps2x::gs::cpu::GSDirtyDelta>();
        // 若连续多次 Capture 后才 Present，合并增量，避免丢脏行。
        m_capturedDirtyDelta->MergeFrom(takenDelta);
    }
}

void GSCpuBackend::BindSnapshotMemoryView(uint8_t *vram, uint32_t vramSize) noexcept
{
    // 无状态解码视图：不触发 ResetUnlocked / 环境变量解析 / 脏行清空。
    m_vram = vram;
    m_vramSize = vramSize;
}

void GSCpuBackend::SnapshotVramAndTakeDirtyNow(std::vector<uint8_t> &out,
                                               ps2x::gs::cpu::GSDirtyDelta &outDelta) const
{
    std::lock_guard<std::mutex> lock(m_mutex);
    const_cast<GSCpuBackend *>(this)->FlushPendingUnlocked(FlushReason::Readback);
    if (!m_vram || m_vramSize == 0u)
    {
        out.clear();
        return;
    }
    out.resize(m_vramSize);
    std::memcpy(out.data(), m_vram, m_vramSize);
    if (m_dirtyPresentEnabled && m_liveDirtyDelta)
    {
        outDelta.MergeFrom(*m_liveDirtyDelta);
        m_liveDirtyDelta->Clear();
    }
}
```
- **落点 5**：`CopyFrameToHostRgba`、`Present`、`PresentFromLocalMemory`（完整替换）：
```cpp
bool GSCpuBackend::CopyFrameToHostRgba(const GSFrameReg &frame,
                                       uint32_t width,
                                       uint32_t height,
                                       std::vector<uint8_t> &outPixels,
                                       bool preserveAlpha,
                                       bool useLocalMemoryLayout,
                                       bool frameBaseIsPages,
                                       uint32_t sourceOriginX,
                                       uint32_t sourceOriginY,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *rowsToDecode,
                                       uint32_t *outDecodedRows) const
{
    if (!m_vram || m_vramSize == 0u)
        return false;

    const bool partialDecode = (rowsToDecode != nullptr && !rowsToDecode->fullFrame);
    const size_t expectedBytes = static_cast<size_t>(kHostFrameWidth) * kHostFrameHeight * 4u;
    if (!partialDecode || outPixels.size() != expectedBytes)
    {
        // 全帧解码或缓存尚未就绪：清零宿主帧缓冲。
        outPixels.assign(expectedBytes, 0u);
    }

    const uint32_t baseBytes = frameBaseIsPages ? frame.fbp * 8192u : frame.fbp * 256u;
    const uint32_t basePtr = frameBaseIsPages ? GSInternal::framePageBaseToBlock(frame.fbp) : frame.fbp;
    const uint32_t fbw = frame.fbw ? frame.fbw : kHostFrameWidth / 64u;
    const uint32_t bytesPerPixel = (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S) ? 2u : 4u;
    const uint32_t stride = fbw * 64u * bytesPerPixel;
    uint32_t decodedRows = 0u;

    for (uint32_t y = 0; y < height; ++y)
    {
        // 仅当本行在脏行掩码中时才解码；干净行直接保留缓存槽中的上一帧像素。
        if (partialDecode && !rowsToDecode->TestRow(y))
            continue;
        ++decodedRows;

        uint8_t *dst = outPixels.data() + y * kHostFrameWidth * 4u;
        for (uint32_t x = 0; x < width; ++x)
        {
            const uint32_t sx = sourceOriginX + x;
            const uint32_t sy = sourceOriginY + y;
            if (frame.psm == GS_PSM_CT32 || frame.psm == GS_PSM_CT24)
            {
                uint32_t color = 0u;
                if (useLocalMemoryLayout)
                    color = ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy);
                else
                {
                    const uint32_t pixelBytes = frame.psm == GS_PSM_CT24 ? 3u : 4u;
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * pixelBytes;
                    if (offset + pixelBytes > m_vramSize)
                        return false;
                    color = m_vram[offset] | (static_cast<uint32_t>(m_vram[offset + 1u]) << 8u) |
                            (static_cast<uint32_t>(m_vram[offset + 2u]) << 16u);
                    if (pixelBytes == 4u)
                        color |= static_cast<uint32_t>(m_vram[offset + 3u]) << 24u;
                }
                dst[x * 4u] = static_cast<uint8_t>(color);
                dst[x * 4u + 1u] = static_cast<uint8_t>(color >> 8u);
                dst[x * 4u + 2u] = static_cast<uint8_t>(color >> 16u);
                dst[x * 4u + 3u] = preserveAlpha && frame.psm != GS_PSM_CT24 ? static_cast<uint8_t>(color >> 24u) : 255u;
            }
            else if (frame.psm == GS_PSM_CT16 || frame.psm == GS_PSM_CT16S)
            {
                uint16_t color = 0u;
                if (useLocalMemoryLayout)
                    color = static_cast<uint16_t>(ReadVramUnlocked(frame.psm, basePtr, fbw, sx, sy));
                else
                {
                    const uint64_t offset = static_cast<uint64_t>(baseBytes) + static_cast<uint64_t>(sy) * stride + static_cast<uint64_t>(sx) * 2u;
                    if (offset + 2u > m_vramSize)
                        return false;
                    std::memcpy(&color, m_vram + offset, sizeof(color));
                }
                const uint32_t r = color & 31u;
                const uint32_t g = (color >> 5u) & 31u;
                const uint32_t b = (color >> 10u) & 31u;
                dst[x * 4u] = static_cast<uint8_t>((r << 3u) | (r >> 2u));
                dst[x * 4u + 1u] = static_cast<uint8_t>((g << 3u) | (g >> 2u));
                dst[x * 4u + 2u] = static_cast<uint8_t>((b << 3u) | (b >> 2u));
                dst[x * 4u + 3u] = preserveAlpha ? ((color & 0x8000u) ? 0x80u : 0u) : 255u;
            }
            else
            {
                outPixels.clear();
                return false;
            }
        }
    }
    if (outDecodedRows)
        *outDecodedRows = decodedRows;
    return true;
}

PresentationFrame GSCpuBackend::Present(const GSPresentationRequest &request)
{
    thread_local std::vector<uint8_t> snapshot;
    GSPresentationRequest shown = request;
    ps2x::gs::cpu::GSDirtyDelta frameDirtyDelta;
    bool behind = false;
    if (m_async)
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        behind = m_queueCompleted < m_queueSubmitted;
    }
    bool captured = false;
    {
        std::lock_guard<std::mutex> lock(m_captureMutex);
        const bool captureIsCurrent = !m_capturedVram.empty() && m_capturedDisplay.vsyncTick == request.vsyncTick;
        if (!m_capturedVram.empty() && (captureIsCurrent || behind))
        {
            snapshot = m_capturedVram;
            shown.pmode = m_capturedDisplay.pmode;
            shown.smode2 = m_capturedDisplay.smode2;
            shown.dispfb1 = m_capturedDisplay.dispfb1;
            shown.display1 = m_capturedDisplay.display1;
            shown.dispfb2 = m_capturedDisplay.dispfb2;
            shown.display2 = m_capturedDisplay.display2;
            shown.bgcolor = m_capturedDisplay.bgcolor;
            shown.vsyncTick = m_capturedDisplay.vsyncTick;
            captured = true;
            if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
            {
                frameDirtyDelta = *m_capturedDirtyDelta;
                m_capturedDirtyDelta->Clear();
            }
        }
        else if (m_dirtyPresentEnabled && m_capturedDirtyDelta)
        {
            // 非捕获路径：把之前未消费的捕获增量一并合入，防止跨模式漏脏行。
            frameDirtyDelta = *m_capturedDirtyDelta;
            m_capturedDirtyDelta->Clear();
        }
    }
    if (!captured)
        SnapshotVramAndTakeDirtyNow(snapshot, frameDirtyDelta);
    if (snapshot.empty())
        return {};

    // snapshotBackend 仅作无状态 swizzle 解码器，权威簿记留在活后端 m_dirtyPresent 中。
    thread_local GSCpuBackend snapshotBackend;
    snapshotBackend.BindSnapshotMemoryView(snapshot.data(), static_cast<uint32_t>(snapshot.size()));
    snapshotBackend.m_fillCt32Span32 = m_fillCt32Span32;

    std::lock_guard<std::mutex> presLock(m_presentCacheMutex);
    return snapshotBackend.PresentFromLocalMemory(
        shown,
        m_dirtyPresentEnabled ? m_dirtyPresent.get() : nullptr,
        m_dirtyPresentEnabled ? &frameDirtyDelta : nullptr);
}

PresentationFrame GSCpuBackend::PresentFromLocalMemory(const GSPresentationRequest &request,
                                                       ps2x::gs::cpu::GSCpuDirtyPresentCache *dirtyCache,
                                                       const ps2x::gs::cpu::GSDirtyDelta *dirtyDelta)
{
    const auto t0 = std::chrono::steady_clock::now();
    PresentationFrame result{};
    const GSPmodeState pmode = decodePmode(request.pmode);
    const GSSmode2State smode2 = decodeSMode2(request.smode2);
    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);
    (void)smode2;

    if (dirtyCache && dirtyDelta)
        dirtyCache->ApplyDirtyDelta(*dirtyDelta);

    const GSFrameReg displayFrame1 = decodeDisplayFrame(request.dispfb1);
    const GSFrameReg displayFrame2 = decodeDisplayFrame(request.dispfb2);
    const GSDisplayReadOrigin origin1 = decodeDisplayReadOrigin(request.dispfb1);
    const GSDisplayReadOrigin origin2 = decodeDisplayReadOrigin(request.dispfb2);
    uint32_t width1 = 0u, height1 = 0u, width2 = 0u, height2 = 0u;
    decodeDisplaySize(request.display1, width1, height1);
    decodeDisplaySize(request.display2, width2, height2);
    const bool valid1 = pmode.enableCrt1 && hasDisplaySetup(request.display1, displayFrame1);
    const bool valid2 = pmode.enableCrt2 && hasDisplaySetup(request.display2, displayFrame2);
    if (!valid1 && !valid2)
        return result;

    uint32_t decodedRowsTotal = 0u;
    bool decodedFullFrame = true;

    auto copySource = [&](const GSFrameReg &displayFrame,
                          const GSDisplayReadOrigin &origin,
                          uint32_t width,
                          uint32_t height,
                          bool allowPreferred,
                          bool preserveAlpha,
                          bool allowDirtySlot,
                          GSFrameReg &selected,
                          std::vector<uint8_t> &pixels,
                          bool &usedPreferred) -> bool
    {
        selected = displayFrame;
        pixels.clear();
        usedPreferred = false;

        auto tryCopyWithOptionalDirty = [&](const GSFrameReg &srcFrame,
                                            bool baseIsPages,
                                            uint32_t srcOx,
                                            uint32_t srcOy,
                                            std::vector<uint8_t> &dstPixels) -> bool
        {
            if (allowDirtySlot && dirtyCache && dirtyCache->IsEnabled())
            {
                ps2x::gs::cpu::GSCpuPresentCacheKey key{};
                key.fbp = baseIsPages ? GSInternal::framePageBaseToBlock(srcFrame.fbp) : srcFrame.fbp;
                key.fbw = srcFrame.fbw ? srcFrame.fbw : (kHostFrameWidth / 64u);
                key.psm = srcFrame.psm;
                key.alphaNormalize = preserveAlpha ? 0u : 1u;
                key.dualCrt = 0u;
                key.interlaceMode = interlaceMode;
                key.dbx = srcOx;
                key.dby = srcOy;
                key.width = width;
                key.height = height;
                key.hostWidth = kHostFrameWidth;
                key.hostHeight = kHostFrameHeight;
                key.bgcolor = request.bgcolor;
                key.pmode = request.pmode;

                ps2x::gs::cpu::GSDirtyScanlineMask rowsMask{};
                if (auto *slot = dirtyCache->BeginPresentSlot(key, rowsMask))
                {
                    uint32_t decRows = 0u;
                    if (!CopyFrameToHostRgba(srcFrame, width, height, slot->rgba, preserveAlpha, true,
                                             baseIsPages, srcOx, srcOy, &rowsMask, &decRows))
                        return false;
                    decodedRowsTotal += decRows;
                    decodedFullFrame = rowsMask.fullFrame;
                    dstPixels = slot->rgba;
                    return true;
                }
            }
            uint32_t decRows = 0u;
            if (!CopyFrameToHostRgba(srcFrame, width, height, dstPixels, preserveAlpha, true,
                                     baseIsPages, srcOx, srcOy, nullptr, &decRows))
                return false;
            decodedRowsTotal += decRows;
            decodedFullFrame = true;
            return true;
        };

        if (allowPreferred && request.hasPreferredSource && request.preferredDestFbp == displayFrame.fbp &&
            (request.preferredSource.fbw != 0u || request.preferredSource.fbp != displayFrame.fbp) &&
            tryCopyWithOptionalDirty(request.preferredSource, false, 0u, 0u, pixels))
        {
            selected = request.preferredSource;
            usedPreferred = true;
        }
        if (pixels.empty() && !tryCopyWithOptionalDirty(displayFrame, true, origin.x, origin.y, pixels))
            return false;

        if (!usedPreferred && displayFrame.fbp == 0u && countNonBlackPixels(pixels, width, height) == 0u)
        {
            for (const GSFrameReg &candidate : request.contextFrames)
            {
                if (candidate.fbp == selected.fbp && candidate.fbw == selected.fbw && candidate.psm == selected.psm)
                    continue;
                std::vector<uint8_t> candidatePixels;
                if (!CopyFrameToHostRgba(candidate, width, height, candidatePixels, preserveAlpha, true, true, 0u, 0u))
                    continue;
                if (countNonBlackPixels(candidatePixels, width, height) == 0u)
                    continue;
                selected = candidate;
                pixels.swap(candidatePixels);
                decodedFullFrame = true;
                break;
            }
        }
        return true;
    };

    if (valid1 && valid2)
    {
        GSFrameReg selected1{}, selected2{};
        std::vector<uint8_t> crt1, crt2;
        bool preferred1 = false, preferred2 = false;
        // 双 CRT 合成保守走全帧解码（allowDirtySlot=false），保证像素 100% 一致。
        if (copySource(displayFrame1, origin1, width1, height1, false, true, false, selected1, crt1, preferred1) &&
            copySource(displayFrame2, origin2, width2, height2, false, true, false, selected2, crt2, preferred2))
        {
            result.width = std::max(width1, width2);
            result.height = std::max(height1, height2);
            result.pixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u);
            const uint32_t bgRgba = (static_cast<uint32_t>(request.bgcolor) & 0x00FFFFFFu) |
                                    (static_cast<uint32_t>(pmode.alp) << 24u);
            auto fillFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
            for (uint32_t y = 0; y < result.height; ++y)
            {
                auto *rowPtr = reinterpret_cast<uint32_t *>(result.pixels.data() + y * kHostFrameWidth * 4u);
                fillFn(rowPtr, result.width, bgRgba);
            }
            if (!pmode.slbg)
                for (uint32_t y = 0; y < height2; ++y)
                    std::memcpy(result.pixels.data() + y * kHostFrameWidth * 4u, crt2.data() + y * kHostFrameWidth * 4u, width2 * 4u);
            for (uint32_t y = 0; y < height1; ++y)
                for (uint32_t x = 0; x < width1; ++x)
                {
                    const uint8_t *src = crt1.data() + (y * kHostFrameWidth + x) * 4u;
                    uint8_t *dst = result.pixels.data() + (y * kHostFrameWidth + x) * 4u;
                    const uint32_t factor = pmode.mmod ? pmode.alp : std::min<uint32_t>(255u, static_cast<uint32_t>(src[3]) * 2u);
                    dst[0] = blendPresentationChannel(src[0], dst[0], factor);
                    dst[1] = blendPresentationChannel(src[1], dst[1], factor);
                    dst[2] = blendPresentationChannel(src[2], dst[2], factor);
                    dst[3] = pmode.amod ? dst[3] : src[3];
                }
            normalizePresentationAlpha(result.pixels, result.width, result.height);
            result.displayFbp = displayFrame1.fbp;
            result.sourceFbp = selected1.fbp;
            const uint64_t elapsedNs = static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
            recordDirtyPresentStats(true, result.height, decodedRowsTotal, elapsedNs);
            return result;
        }
    }

    const GSFrameReg &displayFrame = valid1 ? displayFrame1 : displayFrame2;
    const GSDisplayReadOrigin &origin = valid1 ? origin1 : origin2;
    result.width = valid1 ? width1 : width2;
    result.height = valid1 ? height1 : height2;
    GSFrameReg selected = displayFrame;
    if (!copySource(displayFrame, origin, result.width, result.height, true, false, true, selected, result.pixels, result.usedPreferred))
        return {};
    // 单 CRT 路径 preserveAlpha=false 已在 CopyFrameToHostRgba 内将解码行 alpha 置 255，干净行亦已是 255。
    if (decodedFullFrame)
        normalizePresentationAlpha(result.pixels, result.width, result.height);
    result.displayFbp = displayFrame.fbp;
    result.sourceFbp = selected.fbp;
    const uint64_t elapsedNs = static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    recordDirtyPresentStats(decodedFullFrame, result.height, decodedRowsTotal, elapsedNs);
    return result;
}
```

### 验证方式与 i3-4170 帧耗时测法
1. **`pixel_match` 改默认前置验证（全通过后才可将 `PS2X_CPU_DIRTY_PRESENT` 默认从 0 改为 1）**：
   - 同步与异步（`SetAsync(true/false)`）两种模式下，对同一确定性图元/清屏/Host→Local/Local→Local 序列，分别用 `PS2X_CPU_DIRTY_PRESENT=0`（基线）与 `PS2X_CPU_DIRTY_PRESENT=1` 逐帧比对 `PresentationFrame::pixels`（`memcmp` 要求 0 字节差异）。
   - 必须覆盖：双缓冲 FBP 交替翻转（2 槽命中）、`dby != 0` 滚动偏移、CT32/CT24/CT16/CT16S、跨格式别名写同一 VRAM 页（验证 `ProjectDirtyPagesToRows`）、隔行场模式 `SMODE2=1`（验证自动回退全帧）。
2. **i3-4170 帧耗时采样口径**：
   - 基线：`PS2X_CPU_DIRTY_PRESENT=0 PS2X_CPU_DIRTY_STATS=1`，记录稳定段 5 秒窗口的 `[gsdirty] avg_decoded_rows`（应为 `448.0/448.0 (100%)`）与 `avg_present_decode_ms`。
   - 新路径：`PS2X_CPU_DIRTY_PRESENT=1 PS2X_CPU_DIRTY_STATS=1`，在同一场景（静态菜单/局部 HUD 更新/全屏 3D）下对比 `avg_decoded_rows` 下降比例与 `avg_present_decode_ms` 差值（注意 `dstPixels = slot->rgba` 有 1.25 MiB `memcpy`，DDR3-1333 约 ~0.08 ms，远低于全帧 swizzle 解码 ~1.5–4 ms）。

### 未验证风险
- 绕过 `GSCpuBackend` 接口直接写 `m_vram` 裸指针（如外部测试直接 `memcpy` 写 VRAM）不会被 `m_liveDirtyDelta` 捕获；此时需调用 `Reset()` 或关闭 `PS2X_CPU_DIRTY_PRESENT=0`。
- `PresentFromLocalMemory` 返回 `std::vector<uint8_t>` 值拷贝，每帧仍有 1.25 MiB 拷贝开销（未改 `gs_backend.h` 接口签名）。

---

## (b) AVX2 独立编译单元接入栅格热路径

### 裁决要点
- **失败点定位**：`FillCt32Span32` 原实现在头文件中依赖 `#if defined(PS2X_COMPILED_WITH_AVX2) && defined(__AVX2__)`，但整个 `ps2_runtime` 按基线 x86-64-v2 编译（禁止全局 `/arch:AVX2`），导致 AVX2 分支始终死代码；此外 `gs_cpu_backend.cpp:InitializeNow` 误传 `PS2X_CPU_AVX2` 默认 `true`，与 `gs_cpu_opt_helpers.h` 默认 `false` 冲突。
- **PS2 Swizzle 红线与真正安全的栅格热路径落点**：
  - **禁止**对 swizzled CT32 单条扫描线直接调用 `_mm256_storeu_si256` 写 `m_vram`（CT32 列内相邻水平像素跨行交错，直接连续写会破坏 `y+1` 行像素）。
  - **合法且高频的连续 `uint32_t` 落点**：
    1. **主栅格热路径 — `GSCpuBackend::ClearFramebufferNow`（`gs_cpu_backend.cpp`）**：`GS_PSM_CT32 && mask == 0u` 时，PS2 CT32 的每个 **8×8 像素块（64 个 `uint32_t` = 256 字节）在 VRAM 中严格连续**，且块原点 `(bx & 7) == 0 && (by & 7) == 0` 对应块内偏移 0。对齐的 8×8 块直接走 `m_fillCt32Span32(m_vram + blockOff, 64u, source)`（8 次 256-bit AVX2 存储，64 为 8 的整数倍无尾部），非 8 对齐边缘像素走原标量 `write(...)`。
    2. **次热路径 — `GSCpuBackend::PresentFromLocalMemory` 双 CRT 背景行填充**（已在 (a) 补丁中接入）：宿主 `result.pixels` 为线性 RGBA32，直接按行调用 `fillFn(rowPtr, result.width, bgRgba)`（同时覆盖非 8 对齐尾部）。
- **独立编译单元隔离**：新建 `src/lib/gs/gs_cpu_opt_avx2.cpp`，仅对该单文件加 `/arch:AVX2`（MSVC）或 `-mavx2`（GCC/Clang）与 `SKIP_UNITY_BUILD_INCLUSION TRUE`；主编译单元通过函数指针 `FillCt32Span32Fn` 运行时分派，`PS2X_CPU_AVX2` 统一默认 `0`（`PS2X_CPU_AVX2=0` 强制标量，`=1` 且 `ProbeCpuAvx2Support()` 通过才挂 AVX2）。

### 完整文件与函数级补丁

#### 1. 新建独立编译单元：`ps2xRuntime/src/lib/gs/gs_cpu_opt_avx2.cpp`

=== FILE: ps2xRuntime/src/lib/gs/gs_cpu_opt_avx2.cpp ===
```cpp
#include <cstdint>

#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
#include <immintrin.h>
#endif

namespace ps2x::gs::cpu
{

// 独立 /arch:AVX2 (-mavx2) 编译单元：仅在运行时 ProbeCpuAvx2Support() 通过后经函数指针调用。
// 禁止将此文件合入 unity build，避免 VEX 指令污染基线 x86-64-v2 代码。
void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    uint32_t i = 0u;
#if defined(PS2X_COMPILED_WITH_AVX2) && (defined(__AVX2__) || (defined(_MSC_VER) && defined(__AVX2__)))
    if (count >= 8u)
    {
        const __m256i v = _mm256_set1_epi32(static_cast<int>(rgba));
        // 每次写入 8 个 uint32_t（32 字节），对 8x8 CT32 块（64 像素）恰好 8 次循环无尾部。
        for (; i + 8u <= count; i += 8u)
        {
            _mm256_storeu_si256(reinterpret_cast<__m256i *>(dst + i), v);
        }
    }
#endif
    // 非 8 对齐尾部回退标量，确保任意 count 行为与标量实现逐像素一致。
    for (; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

} // namespace ps2x::gs::cpu
```
=== END FILE ===

#### 2. `ps2xRuntime/src/lib/gs/gs_cpu_opt_helpers.h`（函数级补丁：替换 `LoadCpuOptConfigFromEnvOnce` 与 `FillCt32Span32`，新增函数指针分派）
- **落点**：替换 `gs_cpu_opt_helpers.h` 末尾 `LoadCpuOptConfigFromEnvOnce` 至文件尾：
```h
using FillCt32Span32Fn = void (*)(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;

// 标量基线实现（留在主编译单元，纯 x86-64-v2 / 跨架构安全）。
inline void FillCt32Span32Scalar(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept
{
    for (uint32_t i = 0u; i < count; ++i)
    {
        dst[i] = rgba;
    }
}

#if defined(PS2X_HAS_AVX2_TU)
// 定义在独立编译单元 gs_cpu_opt_avx2.cpp 中（仅该文件带 /arch:AVX2 或 -mavx2）。
void FillCt32Span32Avx2(uint32_t *dst, uint32_t count, uint32_t rgba) noexcept;
#endif

// Parsed ONCE at Initialize / ReloadConfig (never on Submit/QueuePrimitive hot path).
inline GSCpuOptConfig LoadCpuOptConfigFromEnvOnce() noexcept
{
    GSCpuOptConfig cfg{};
    cfg.enableFastPageBitsetQueue = ParseCpuOptBoolEnvOnce("PS2X_CPU_FAST_QUEUE", false);
    // 默认 0（保守基线）；PS2X_CPU_AVX2=1 且硬件/OS 探针通过才启用 AVX2 分派。
    const bool reqAvx2 = ParseCpuOptBoolEnvOnce("PS2X_CPU_AVX2", false);
#if defined(PS2X_HAS_AVX2_TU)
    cfg.enableAvx2SpanFill = reqAvx2 && ProbeCpuAvx2Support();
#else
    (void)reqAvx2;
    cfg.enableAvx2SpanFill = false;
#endif
    cfg.envRasterParticipants = ParseCpuOptU32EnvOnce("PS2X_GS_RASTER_THREADS", 0u, 8u);
    return cfg;
}

inline FillCt32Span32Fn ResolveFillCt32Span32Fn(bool enableAvx2) noexcept
{
#if defined(PS2X_HAS_AVX2_TU)
    if (enableAvx2)
        return &FillCt32Span32Avx2;
#else
    (void)enableAvx2;
#endif
    return &FillCt32Span32Scalar;
}

// Maps requested participant count to an UMA/2C4T-friendly raster worker count.
// On 2C/4T i3-4170 (hw == 4), defaults to 2 participants to avoid thrashing EE/VIF1/audio.
inline uint32_t ResolveRasterParticipantsCount(uint32_t requested) noexcept
{
    if (requested > 0u)
        return std::clamp<uint32_t>(requested, 1u, 8u);

    const uint32_t hw = std::thread::hardware_concurrency();
    if (hw <= 2u)
        return 1u;
    if (hw <= 4u)
        return 2u;
    return std::clamp<uint32_t>(hw / 2u, 2u, 4u);
}

// 兼容旧签名：内部经函数指针分派到独立 AVX2 TU 或标量实现。
inline void FillCt32Span32(uint32_t *dst, uint32_t count, uint32_t rgba, bool enableAvx2) noexcept
{
    ResolveFillCt32Span32Fn(enableAvx2)(dst, count, rgba);
}

} // namespace ps2x::gs::cpu
```

#### 3. `ps2xRuntime/CMakeLists.txt`（插入位置：`add_library(ps2_runtime STATIC ...)` 之后、`option(PS2X_ENABLE_DX11 ...)` 之前）
```cmake
# 独立 AVX2 编译单元：仅对 gs_cpu_opt_avx2.cpp 启用 AVX2 指令集，禁止全局 /arch:AVX2 或 -march=native。
if(NOT PS2X_IS_VITA AND NOT PS2X_IS_ANDROID AND
   CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|i[3-6]86|x86)$")
    target_sources(ps2_runtime PRIVATE
        src/lib/gs/gs_cpu_opt_avx2.cpp
    )
    target_compile_definitions(ps2_runtime PRIVATE PS2X_HAS_AVX2_TU=1)
    if(MSVC)
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            SKIP_UNITY_BUILD_INCLUSION TRUE
            COMPILE_DEFINITIONS "PS2X_COMPILED_WITH_AVX2=1"
            COMPILE_OPTIONS "/arch:AVX2"
        )
    else()
        set_source_files_properties(src/lib/gs/gs_cpu_opt_avx2.cpp PROPERTIES
            SKIP_UNITY_BUILD_INCLUSION TRUE
            COMPILE_DEFINITIONS "PS2X_COMPILED_WITH_AVX2=1"
            COMPILE_OPTIONS "-mavx2"
        )
    endif()
endif()
```

#### 4. `ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp`（两处落点）
- **落点 1**：`GSCpuBackend::InitializeNow`（完整替换）：
```cpp
void GSCpuBackend::InitializeNow(uint8_t *vram, uint32_t vramSize)
{
    if (vram && vramSize < GSMem::MEMORY_SIZE)
        throw std::invalid_argument("GS CPU backend requires at least 4 MiB of VRAM");

    std::lock_guard<std::mutex> lock(m_mutex);
    // A new VRAM binding makes queued primitives meaningless; nothing may still refer to the old memory.
    WaitInFlightUnlocked();
    ClearPendingUnlocked();
    m_vram = vram;
    m_vramSize = vramSize;
    // 统一从 LoadCpuOptConfigFromEnvOnce 解析（PS2X_CPU_AVX2 默认 0，命中 CPUID.7 EBX bit5 + XCR0 才挂 AVX2）。
    const ps2x::gs::cpu::GSCpuOptConfig optCfg = ps2x::gs::cpu::LoadCpuOptConfigFromEnvOnce();
    m_cpuAvx2 = optCfg.enableAvx2SpanFill;
    m_fillCt32Span32 = ps2x::gs::cpu::ResolveFillCt32Span32Fn(m_cpuAvx2);
    ResetUnlocked();
}
```
- **落点 2**：`GSCpuBackend::ClearFramebufferNow` 中 `clearRows` lambda（替换原 `auto clearRows = ...` 块）：
```cpp
    const bool fastCt32BlockFill = (context.frame.psm == GS_PSM_CT32 && mask == 0u);
    const auto fillSpanFn = m_fillCt32Span32 ? m_fillCt32Span32 : &ps2x::gs::cpu::FillCt32Span32Scalar;
    auto clearRows = [&](uint32_t first, uint32_t last)
    {
        if (fastCt32BlockFill)
        {
            // PSMCT32 每个 8x8 像素块（64 uint32_t = 256B）在 VRAM 中严格连续，
            // 对齐的整块直接走 AVX2/标量 64-word span 填充，非 8 对齐边缘走标量兜底。
            const uint32_t alignedX0 = (x0 + 7u) & ~7u;
            const uint32_t alignedX1 = (x1 + 1u) & ~7u; // 开区间上界
            uint32_t y = first;
            while (y <= last)
            {
                if ((y & 7u) == 0u && y + 7u <= last && alignedX0 < alignedX1)
                {
                    // 左侧非对齐列
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = x0; x < alignedX0; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    // 中间完整 8x8 块（每块 64 个连续 uint32_t）
                    for (uint32_t bx = alignedX0; bx < alignedX1; bx += 8u)
                    {
                        const uint32_t off = GSMem::TargetOffset<GSMem::PSM_CT32>(fbp, fbw, bx, y);
                        if (off + 256u <= m_vramSize)
                            fillSpanFn(reinterpret_cast<uint32_t *>(m_vram + off), 64u, source);
                        else
                            for (uint32_t row = y; row < y + 8u; ++row)
                                for (uint32_t x = bx; x < bx + 8u; ++x)
                                    write(m_vram, fbp, fbw, x, row, source);
                    }
                    // 右侧非对齐列
                    for (uint32_t row = y; row < y + 8u; ++row)
                        for (uint32_t x = alignedX1; x <= x1; ++x)
                            write(m_vram, fbp, fbw, x, row, source);
                    y += 8u;
                }
                else
                {
                    for (uint32_t x = x0; x <= x1; ++x)
                        write(m_vram, fbp, fbw, x, y, source);
                    ++y;
                }
            }
            return;
        }

        for (uint32_t y = first; y <= last; ++y)
            for (uint32_t x = x0; x <= x1; ++x)
            {
                uint32_t pixel = source;
                if (mask != 0u)
                    pixel = (pixel & ~mask) | (read(m_vram, fbp, fbw, x, y) & mask);
                write(m_vram, fbp, fbw, x, y, sixteen ? (pixel & 0xFFFFu) : pixel);
            }
    };
```

### 验证方式
1. **指令集隔离验证**：Windows MSVC 编译后用 `dumpbin /disasm gs_cpu_backend.obj | findstr /i "vpbroadcastd vmovdqu"` 确认主编译单元零 AVX2 VEX 指令；对 `gs_cpu_opt_avx2.obj` 确认存在 `vpbroadcastd` + `vmovdqu ymmword ptr`。
2. **等价性单测**：对 `ClearFramebufferNow` 在 `x0/x1/y0/y1` 覆盖对齐（`0..639 × 0..447`）与非对齐（`3..637 × 5..445`、宽度 `< 8`、高度 `< 8`），比较 `PS2X_CPU_AVX2=0` 与 `PS2X_CPU_AVX2=1` 后整块 4 MiB VRAM `memcmp == 0`。
3. **尾部对齐单测**：对 `FillCt32Span32Avx2` 测 `count = 0, 1, 7, 8, 9, 15, 16, 63, 64, 65`，并在前后各加 16 字节哨兵（canary）确认无越界写。

### 未验证风险
- **非 8 对齐尾部**：`FillCt32Span32Avx2` 尾部走标量循环，性能在 `count < 8` 时退化为标量；`ClearFramebufferNow` 已把非对齐边缘单独分流。
- **非 CT32 span**：CT24（保留高字节）与 CT16/CT16S（16-bit）不走 `FillCt32Span32`，仍走原标量路径，不会破坏上字节或像素格式。
- **跨块/低位偏移假设**：`ClearFramebufferNow` 的 8×8 连续块填充依赖 `GSMem::TargetOffset<PSM_CT32>(fbp, fbw, bx, y)` 在 `(bx & 7)==0 && (y & 7)==0` 时返回块内字节偏移 0 且整块 256B 连续；若未来修改 `ps2_gs_psmct32.h` 布局，上述 4 MiB `memcmp` 单测会立即捕获。

---

## (c) `UploadFrame` 残影回归用例与漏项

> 注：本次提问未附 `ps2xRuntime/src/lib/ps2_runtime.cpp` 原文，以下漏项分析与函数级补丁严格基于题面给出的静态状态与分支口径（`s_lastWidth/s_lastHeight/s_hasUploadedFrame` `:387-389`、`s_scratch` `:390`、`s_uploadBuffer` `:391`、`s_uploadBufferZeroed` `:538`、`directUpload` `:540-542`、`UpdateTexture` `:547`、非直传行拷贝 `:557-585`），落地时请对照本地 `:535-590` 行号微调变量名。

### 裁决要点（现有口径 4 处漏项）
1. **`s_uploadBufferZeroed` 漏翻 `false`（收缩残影）**：若 `s_uploadBufferZeroed` 仅在首次分配后置 `true`，当帧尺寸从**宽/高收缩**（如 `640×448 → 512×448` 或 `640×448 → 640×224`）时，`s_uploadBuffer` 的右侧 `[width, s_uploadDirtyW)` 与底部 `[height, s_uploadDirtyH)` 仍残留上一帧像素；即使绘制裁剪了 `sourceRect`，raylib 双线性过滤采样边界 texel 也会产生 1px 彩色残影边。
2. **直传与非直传交错时 `s_lastWidth/Height` 掩盖 `s_uploadBuffer` 真实脏区**：帧 1 为 `640×448`（写 `s_uploadBuffer`）→ 帧 2 为 `640×512`（走 `directUpload`，未碰 `s_uploadBuffer`，把 `s_lastHeight` 改成 `512`）→ 帧 3 为 `512×448`（走 `s_uploadBuffer`）：必须单独记录 `s_uploadBuffer` 自身的高水位 `s_uploadDirtyW / s_uploadDirtyH`，不能只看 `s_lastWidth / s_lastHeight`。
3. **`s_scratch` 尺寸/步幅不一致与越界读**：`directUpload` 若只检查 `s_scratch.size() >= FB_WIDTH * FB_HEIGHT * 4`，而未校验 `srcStrideBytes == FB_WIDTH * 4`（或某后端返回紧凑打包行），直传会错行撕裂；非直传行拷贝若未校验 `srcOffset + copyRowBytes <= s_scratch.size()`，在 `s_scratch` 截断时会越界读。
4. **帧源切换（`preferredSource` / `contextFrames`）与 Alpha 通道残留**：帧源切换常伴随宽高/步幅/Alpha 口径变化（PS2 GS Alpha 范围 `0x00..0x80`，未归一化直接交给 raylib alpha 混合会透出底色残影）；帧源切换或尺寸收缩时必须把 `s_uploadBufferZeroed` 翻回 `false`（或精确清零收缩边距），并在 `preserveAlpha == false` 时确保有效区 alpha = `0xFF`。

### 必测回归用例矩阵

| 用例 | 输入序列 | 期望 `s_uploadBufferZeroed` / 缓冲行为 |
|---|---|---|
| **1. 满宽高 → 窄帧** | `640×512`（direct）→ `512×448`（non-direct） | 帧 1 直传 `s_scratch`；帧 2 行拷贝 `0..447` 的前 512 像素，且 `[512..639]` 右边与 `[448..511]` 底边必须全 0（无帧 1 残留） |
| **2. 窄帧 → 满宽高** | `512×448`（non-direct）→ `640×512`（direct） | 帧 2 满足直传条件直接 `UpdateTexture(tex, s_scratch.data())`，覆盖 GPU 纹理全区；`s_uploadDirtyW/H` 保留 `512/448` 不被误清 |
| **3. 窄帧 → 更窄帧（双向收缩）** | `640×448` → `512×224`（均 non-direct） | 检测到 `width < s_uploadDirtyW || height < s_uploadDirtyH`，`s_uploadBufferZeroed` 翻回 `false` 并清零 `[512..639]×[0..447]` 与 `[0..639]×[224..447]` |
| **4. 帧源轮换（preferredSource / contextFrames）** | 源 A（`fbp=0, 640×448`）→ 源 B（`fbp=150, 512×448`）→ 源 A | 每次 `(sourceFbp, usedPreferred)` 切换触发 `s_uploadBufferZeroed = false`，保证旧源像素不残留于边距或缓存 |
| **5. 非满高（640×448 / 640×224）** | `height < FB_HEIGHT`，`width == FB_WIDTH` | `directUpload` 必须为 `false`（因 `height != FB_HEIGHT`），底边 `[height..FB_HEIGHT-1]` 全 0 |
| **6. `s_scratch` 尺寸不足 / 步幅不匹配** | `s_scratch.size() < FB_WIDTH*FB_HEIGHT*4` 或行不足 | `directUpload` 必须为 `false`；行拷贝按 `std::min` 钳制安全行/列，未覆盖区域清零，禁止越界读 |
| **7. Alpha 通道** | 有效区像素含 `a=0x00 / 0x80`，边距全 0 | `preserveAlpha=false` 时有效区上传前保证 `a=0xFF`（不透底残影），边距保持 `RGBA=(0,0,0,0)` 或全 0 |

### 最小修复补丁（`ps2xRuntime/src/lib/ps2_runtime.cpp`，`UploadFrame` `:535-590` 替换片段）
- **配置与回退**：沿用现有 `s_uploadOptimize`（环境变量 `PS2X_UPLOAD_OPTIMIZE=0` 可强制关闭直传、每帧全清 `s_uploadBuffer` 回退最保守路径）。

```cpp
// 静态状态（对应 ps2_runtime.cpp:387-391 与 :538 附近）
static uint32_t s_lastWidth = 0u;
static uint32_t s_lastHeight = 0u;
static bool s_hasUploadedFrame = false;
static uint32_t s_uploadDirtyW = 0u;        // s_uploadBuffer 实际被写入过的最大宽
static uint32_t s_uploadDirtyH = 0u;        // s_uploadBuffer 实际被写入过的最大高
static uint64_t s_lastUploadSourceKey = 0u; // (displayFbp << 32) | (sourceFbp << 1) | usedPreferred
static bool s_uploadBufferZeroed = false;

// --- UploadFrame 核心上传片段（替换 :538-585） ---
const uint32_t safeW = std::min<uint32_t>(width, FB_WIDTH);
const uint32_t safeH = std::min<uint32_t>(height, FB_HEIGHT);
const size_t fullUploadBytes = static_cast<size_t>(FB_WIDTH) * static_cast<size_t>(FB_HEIGHT) * 4u;
const size_t srcStrideBytes = static_cast<size_t>(FB_WIDTH) * 4u; // 与 GSCpuBackend::kHostFrameWidth 对齐
const uint64_t sourceKey = (static_cast<uint64_t>(frame.displayFbp) << 32u) |
                           (static_cast<uint64_t>(frame.sourceFbp) << 1u) |
                           (frame.usedPreferred ? 1ull : 0ull);

// 尺寸变化、首次上传或帧源切换时，翻回清零标记，避免旧帧/旧源边距残留。
const bool sourceChanged = !s_hasUploadedFrame || (sourceKey != s_lastUploadSourceKey);
const bool shrunkVsUploadBuf = (safeW < s_uploadDirtyW) || (safeH < s_uploadDirtyH);
if (sourceChanged || shrunkVsUploadBuf)
{
    s_uploadBufferZeroed = false;
}

// 仅当开启优化、满宽高、s_scratch 严格满足整帧 RGBA 字节数时允许直传。
const bool directUpload = s_uploadOptimize &&
                          !s_scratch.empty() &&
                          safeW == FB_WIDTH &&
                          safeH == FB_HEIGHT &&
                          s_scratch.size() >= fullUploadBytes;

if (directUpload)
{
    UpdateTexture(tex, s_scratch.data());
}
else
{
    if (s_uploadBuffer.size() != fullUploadBytes)
    {
        s_uploadBuffer.assign(fullUploadBytes, 0u);
        s_uploadBufferZeroed = true;
        s_uploadDirtyW = 0u;
        s_uploadDirtyH = 0u;
    }
    else if (!s_uploadBufferZeroed || !s_uploadOptimize)
    {
        // 保守回退（s_uploadOptimize=false）或标记失效（收缩/切源）：清零整个上传缓冲，彻底杜绝残影。
        std::memset(s_uploadBuffer.data(), 0, fullUploadBytes);
        s_uploadBufferZeroed = true;
        s_uploadDirtyW = 0u;
        s_uploadDirtyH = 0u;
    }

    const size_t rowCopyBytes = static_cast<size_t>(safeW) * 4u;
    for (uint32_t y = 0u; y < safeH; ++y)
    {
        const size_t srcOff = static_cast<size_t>(y) * srcStrideBytes;
        const size_t dstOff = static_cast<size_t>(y) * static_cast<size_t>(FB_WIDTH) * 4u;
        if (srcOff >= s_scratch.size())
            break;
        // 防止 s_scratch 尺寸不足导致越界读；不足部分保持已清零状态。
        const size_t availBytes = std::min<size_t>(rowCopyBytes, s_scratch.size() - srcOff);
        std::memcpy(s_uploadBuffer.data() + dstOff, s_scratch.data() + srcOff, availBytes);
        if (availBytes < rowCopyBytes)
            std::memset(s_uploadBuffer.data() + dstOff + availBytes, 0, rowCopyBytes - availBytes);
    }

    // 记录 s_uploadBuffer 实际写入高水位，供下一帧收缩判定使用。
    s_uploadDirtyW = std::max(s_uploadDirtyW, safeW);
    s_uploadDirtyH = std::max(s_uploadDirtyH, safeH);
    UpdateTexture(tex, s_uploadBuffer.data());
}

s_lastWidth = safeW;
s_lastHeight = safeH;
s_lastUploadSourceKey = sourceKey;
s_hasUploadedFrame = true;
```

### 独立 Smoke Harness 设计（无 GPU / 无 raylib 窗口离线自检）
- 抽取上述逻辑为纯函数 `UploadFramePlanAndCopy(const UploadFrameInput &in, UploadFrameState &st, std::vector<uint8_t> &mockGpuTex)`（将 `UpdateTexture(tex, ptr)` 替换为 `memcpy(mockGpuTex.data(), ptr, fullUploadBytes)`）：
  1. 依次回放上述 7 个回归用例，每帧后对 `mockGpuTex` 执行两项断言：
     - **有效区断言**：`[0, safeW) × [0, safeH)` 逐像素匹配本帧期望图案（且 `alpha == 0xFF`）。
     - **边距零残影断言**：所有 `x >= safeW || y >= safeH` 像素必须严格等于 `0x00000000`。
  2. 分别以 `s_uploadOptimize = true` 和 `false` 各跑一遍，确认两条路径的 `mockGpuTex` 结果逐字节一致。

### 未验证风险
- 由于未提供 `ps2_runtime.cpp` 原文，需核实本地 `s_scratch` 的行步幅是否始终为 `FB_WIDTH * 4`（若存在紧凑打包 `width * 4` 的来源，需将 `srcStrideBytes` 改为由 `PresentationFrame` 显式携带或在 `s_scratch.size() == safeW * safeH * 4` 时按 `safeW * 4` 计算）。
- 若 `directUpload` 路径中某后端（如 DX11/GL readback）未执行 `normalizePresentationAlpha` 导致 `a == 0x80`，需在渲染 `tex` 的着色器或 `DrawTexturePro` 处关闭源 alpha 混合（`rlDisableColorBlend()`），否则不能在直传路径里做原地全帧 alpha 改写（会抵消零拷贝收益）。
WebChannel 会话已建立并关闭 (SID=cBp1Zy...97EA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_5af0cd49cff36b32 requestId=r_ccd651e9ad285020 responseId=rc_1d7ddee5ba4244e6
生成遥测: 出 18.8K tok · 解码 48.5 t/s (峰值 727) · 端到端 38.2 t/s · 首字 100.2s · 总 490.7s
