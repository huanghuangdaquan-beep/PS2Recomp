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
    uint32_t fbp = 0u;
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
    // New path defaults OFF so legacy full-frame Present stays default and trivially revertible.
    const char *raw = std::getenv("PS2X_CPU_DIRTY_PRESENT");
    if (!raw || raw[0] == '\0')
        return false;
    return std::strcmp(raw, "1") == 0 || std::strcmp(raw, "true") == 0 ||
           std::strcmp(raw, "TRUE") == 0 || std::strcmp(raw, "on") == 0;
}

class GSCpuDirtyPresentCache
{
public:
    struct Slot
    {
        bool valid = false;
        GSCpuPresentCacheKey key{};
        std::vector<uint8_t> rgba;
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

    // Called by Submit / ClearFramebuffer / UploadImage when writing rows [y0, y1] of (fbp, fbw, psm).
    void MarkFrameRowsDirty(uint32_t fbpBlocks,
                            uint32_t fbwUnits,
                            uint8_t psm,
                            uint32_t y0,
                            uint32_t y1) noexcept
    {
        if (!enabled_)
            return;
        if (y0 > y1)
            return;

        const uint32_t pageW = PageWidth(psm);
        const uint32_t pageH = PageHeight(psm);
        const uint32_t stridePixels = std::max<uint32_t>(1u, fbwUnits) * 64u;
        const uint32_t stridePages = std::max<uint32_t>(1u, (stridePixels + pageW - 1u) / pageW);
        const uint32_t basePage = (fbpBlocks >> 5u) & (kCpuVramPages - 1u);
        const uint32_t pyStart = y0 / pageH;
        const uint32_t pyEnd = y1 / pageH;

        std::array<uint64_t, kCpuPageWords> touchedPages{};
        for (uint32_t py = pyStart; py <= pyEnd; ++py)
        {
            const uint32_t rowBase = basePage + py * stridePages;
            for (uint32_t px = 0u; px < stridePages; ++px)
            {
                const uint32_t p = (rowBase + px) & (kCpuVramPages - 1u);
                touchedPages[p >> 6u] |= (1ull << (p & 63u));
            }
        }

        for (auto &slot : slots_)
        {
            if (!slot.valid)
                continue;
            if (slot.key.fbp == fbpBlocks && slot.key.fbw == fbwUnits && slot.key.psm == psm)
            {
                // Exact same framebuffer layout: mark exact scanlines directly.
                slot.dirtyRows.SetRowRange(y0, y1);
            }
            else
            {
                // Different FBP/PSM alias: record touched pages for conservative page->row projection.
                for (uint32_t w = 0u; w < kCpuPageWords; ++w)
                    slot.dirtyPages[w] |= touchedPages[w];
            }
        }
    }

    void MarkSinglePixelDirty(uint32_t psm, uint32_t baseBlocks, uint32_t bwUnits, uint32_t x, uint32_t y) noexcept
    {
        (void)x;
        MarkFrameRowsDirty(baseBlocks, bwUnits, static_cast<uint8_t>(psm), y, y);
    }

    // Acquires a persistent cache slot and computes the exact scanlines to decode for this Present.
    // Returns nullptr if feature is disabled or unsafe (e.g. interlaced field mode INT=1 && FFMD=0).
    Slot *BeginPresentSlot(const GSCpuPresentCacheKey &key, GSDirtyScanlineMask &outRowsToDecode) noexcept
    {
        if (!enabled_)
        {
            outRowsToDecode.SetFullFrame();
            return nullptr;
        }

        // Interlaced field mode (INT=1, FFMD=0) alternates odd/even lines per vblank:
        // conservatively fall back to full-frame decode to prevent combing artifacts.
        const bool isInterlacedFieldMode = (key.interlaceMode == 1u);
        if (isInterlacedFieldMode)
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

        // 1. Search existing slots for exact key match.
        Slot *chosen = nullptr;
        for (auto &slot : slots_)
        {
            if (slot.valid && slot.key == key && slot.rgba.size() == requiredBytes)
            {
                chosen = &slot;
                break;
            }
        }

        const bool cacheHit = (chosen != nullptr);
        if (!cacheHit)
        {
            // Evict least-recently-used slot.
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

        // 2. Merge exact dirtyRows with any cross-alias dirtyPages projected onto this slot's scanlines.
        outRowsToDecode = chosen->dirtyRows;
        if (!outRowsToDecode.fullFrame)
        {
            ProjectDirtyPagesToRows(*chosen, outRowsToDecode);
        }

        // Record last dirty band for optional frontend query (e.g. future UpdateTextureRec).
        lastWasFullFrame_ = outRowsToDecode.fullFrame;
        if (!outRowsToDecode.ComputeDirtyBand(key.height, lastDirtyY0_, lastDirtyY1_))
        {
            lastDirtyY0_ = 0u;
            lastDirtyY1_ = 0u;
        }

        // Clear slot dirty state now that caller is about to decode outRowsToDecode synchronously
        // (after async GS worker queue has been drained).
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
    static uint32_t PageWidth(uint8_t psm) noexcept
    {
        return (psm == GS_PSM_T8 || psm == GS_PSM_T8H || psm == GS_PSM_T4 ||
                psm == GS_PSM_T4HL || psm == GS_PSM_T4HH)
                   ? 128u
                   : 64u;
    }

    static uint32_t PageHeight(uint8_t psm) noexcept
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

        const uint32_t pageW = PageWidth(slot.key.psm);
        const uint32_t pageH = PageHeight(slot.key.psm);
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