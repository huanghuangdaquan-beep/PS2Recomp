生效配置: 模型=Neon (pro) [e6fa609c3fa255c0] | effort=max (EXTENDED) | 通道=webchannel | Agent=FEATURE_MODE_REMY
[思考] 规划CPU后端局部scanline呈现机制
模型输出:
本轮交付 **CPU 后端优化 #1（脏矩形 / 局部 scanline Present，低风险可回滚，函数级落盘补丁）**。

设计严格遵守第 E.10、E.16 条及 F.1/F.2 约束（针对 i3-4170 2C4T + DDR3-1333 UMA 减少每帧全屏软件像素解码与重复 `memset(0)`；不改动 `GSRasterBackend` 16 个纯虚签名与 `PresentationFrame` ABI；新路径默认 OFF，通过 `PS2X_CPU_DIRTY_PRESENT=1` 开启，未设或置 `0` 立即回滚旧路径）。

---

### 一、脏标记登记点、Present 合并流程与 raylib 上传边界

#### 1. 脏矩形 / 脏行登记点（`GSCpuBackend` 内全部 VRAM 写入口）

| 写入函数 | 登记调用 | 粒度 |
| --- | --- | --- |
| `GSCpuBackend::Submit`（光栅化实际落盘处，含异步 worker 消费端） | `dirtyPresent_.MarkFrameRowsDirty(frame.fbp, frame.fbw, frame.psm, clampedMinY, clampedMaxY)` | 精确 `[minY, maxY]` 扫描行 + 对应 8 KB 页 |
| `GSCpuBackend::ClearFramebuffer` | `dirtyPresent_.MarkFrameRowsDirty(ctx.frame.fbp, ctx.frame.fbw, ctx.frame.psm, sc.y0, sc.y1)` | 精确 scissor 行区间 + 对应 8 KB 页 |
| `GSCpuBackend::BeginTransfer` / `UploadImage`（Host→Local / Local→Local） | `dirtyPresent_.MarkFrameRowsDirty(dbp, dbw, dpsm, dsay, dsay + rrh - 1)` | 传输目标矩形行区间 + 对应 8 KB 页 |
| `GSCpuBackend::WriteVram` | `dirtyPresent_.MarkSinglePixelDirty(psm, base, bw, x, y)` | 单行 + 单页 |
| `GSCpuBackend::Initialize` / `Reset` | `dirtyPresent_.InvalidateAll()` | 全部缓存槽置全脏 |

- **双缓冲友好（2 槽缓存）**：缓存保留 2 个 `HostFrameSlot`（对应常见的双缓冲 `fbp A / fbp B` 交替翻转）。任何写入通过 512 页位图同步广播到**所有**缓存槽（避免槽 A 缓存未命中的后台写入漏脏），但仅当写入的 `fbp/fbw/psm` 命中某槽时直接精标该槽的扫描行位图；跨格式别名写穿同一页时，通过页位图保守投影到对应 `pageH` 扫描行段，绝不漏标。
- **Present 时合并**：在 `PresentFromLocalMemory` 排空异步光栅队列之后，按 `(sourceFbp, fbw, psm, dbx, dby, width, height, hostW, hostH, smode2InterlaceKey)` 查找或分配缓存槽；将该槽累积的 `dirtyRows` 与 `dirtyPages` 投影求并集，得到本帧最终 `GSDirtyScanlineMask`；仅解码置位的扫描行到持久 `slot.rgba`，随后清零该槽脏位。

#### 2. 避免全帧 `pixels` 分配与 raylib 上传边界（客观约束）

- **在 `GSCpuBackend` 内可立刻落地的收益**：
  1. 消除每帧 `outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u)` 的整帧堆分配 + 全量清零（~1.2–4 MiB/帧）。
  2. 仅对变动的 scanline 执行 VRAM swizzle / CT32·CT24·CT16 解码、Alpha 归一化与双 CRT 混合，静止 UI/背景行零解码开销。
- **受现有接口/上游限制的边界（不臆造上游 API）**：
  1. `GSRasterBackend::Present(const GSPresentationRequest &)` 按值返回 `PresentationFrame`（`std::vector<uint8_t> pixels`），且 `gs_types.h` 未携带脏矩形字段（禁止改纯虚接口与结构体 ABI），因此 `PresentFromLocalMemory` 仍需把持久 `slot.rgba` 拷贝/赋给 `result.pixels` 交由调用方。
  2. raylib 5.5 原生提供 `UpdateTexture`（整纹理）与 `UpdateTextureRec`（子矩形），但若当前呈现层只调用 `UpdateTexture` 上传整张 `result.pixels`，本补丁**不会假设上游已改为局部上传**；仅在 `GSCpuBackend` 上额外暴露一个**非虚**公有辅助方法 `GetLastPresentDirtyRowBand(uint32_t &outY0, uint32_t &outY1, bool &outFullFrame) const`，供后续呈现层自愿接入 `UpdateTextureRec` 时查询，不破坏任何既有 ABI。

---

=== FILE: src/lib/gs/gs_cpu_dirty_present.h ===
```cpp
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
```

---

### `gs_cpu_backend.cpp` 函数级补丁

=== FILE: src/lib/gs/gs_cpu_backend.cpp ===
```cpp
// === 1. 头文件引入与成员/非虚辅助方法（在 GSCpuBackend 声明区加入） ===
// #include "gs_cpu_dirty_present.h"
// 成员：ps2x::gs::cpu::GSCpuDirtyPresentCache m_dirtyPresentCache;
// 在 Initialize(...) 中调用：m_dirtyPresentCache.ConfigureFromEnv();
// 在 Reset() 中调用：m_dirtyPresentCache.InvalidateAll();
// 在 Submit 光栅落盘、ClearFramebuffer、UploadImage、WriteVram 处调用对应的
//   m_dirtyPresentCache.MarkFrameRowsDirty(...) / MarkSinglePixelDirty(...)。
//
// 非虚公有辅助查询（不改动 GSRasterBackend 16 个纯虚接口）：
// void GSCpuBackend::GetLastPresentDirtyRowBand(uint32_t &y0, uint32_t &y1, bool &fullFrame) const noexcept
// {
//     m_dirtyPresentCache.GetLastPresentDirtyRowBand(y0, y1, fullFrame);
// }

// === 2. 函数级替换：CopyFrameToHostRgba（原 4123-4199 行） ===
// 新增可选参数 dirtyRows（默认 nullptr = 旧路径全帧重建，100% 兼容既有调用方如 capture 快照）。
// 当 dirtyRows != nullptr 且 !dirtyRows->fullFrame 时：
//   - 不再调用 outPixels.assign(kHostFrameWidth * kHostFrameHeight * 4u, 0u)
//   - 仅解码 dirtyRows->TestRow(y) == true 的扫描行，其余行沿用持久槽内上一帧 RGBA 像素。
void GSCpuBackend::CopyFrameToHostRgba(uint32_t fbp,
                                       uint32_t fbw,
                                       uint8_t psm,
                                       uint32_t dbx,
                                       uint32_t dby,
                                       uint32_t width,
                                       uint32_t height,
                                       uint32_t hostFrameWidth,
                                       uint32_t hostFrameHeight,
                                       bool normalizeAlpha,
                                       std::vector<uint8_t> &outPixels,
                                       const ps2x::gs::cpu::GSDirtyScanlineMask *dirtyRows) const
{
    const size_t totalBytes =
        static_cast<size_t>(hostFrameWidth) * static_cast<size_t>(hostFrameHeight) * 4u;

    const bool fullDecode =
        (dirtyRows == nullptr) || dirtyRows->fullFrame || (outPixels.size() != totalBytes);

    if (fullDecode)
    {
        outPixels.assign(totalBytes, 0u);
    }

    const uint32_t copyW = std::min<uint32_t>(width, hostFrameWidth);
    const uint32_t copyH = std::min<uint32_t>(height, hostFrameHeight);

    for (uint32_t y = 0u; y < copyH; ++y)
    {
        if (!fullDecode && !dirtyRows->TestRow(y))
        {
            continue;
        }

        uint8_t *dst = outPixels.data() + static_cast<size_t>(y) * hostFrameWidth * 4u;
        const uint32_t srcY = dby + y;

        for (uint32_t x = 0u; x < copyW; ++x)
        {
            const uint32_t raw = ReadVram(psm, fbp, fbw, dbx + x, srcY);
            uint8_t r = 0u;
            uint8_t g = 0u;
            uint8_t b = 0u;
            uint8_t a = 255u;

            if (psm == GS_PSM_CT32)
            {
                r = static_cast<uint8_t>(raw & 0xFFu);
                g = static_cast<uint8_t>((raw >> 8u) & 0xFFu);
                b = static_cast<uint8_t>((raw >> 16u) & 0xFFu);
                const uint8_t rawA = static_cast<uint8_t>((raw >> 24u) & 0xFFu);
                a = normalizeAlpha
                        ? static_cast<uint8_t>(std::min<uint32_t>(255u, static_cast<uint32_t>(rawA) * 2u))
                        : rawA;
            }
            else if (psm == GS_PSM_CT24)
            {
                r = static_cast<uint8_t>(raw & 0xFFu);
                g = static_cast<uint8_t>((raw >> 8u) & 0xFFu);
                b = static_cast<uint8_t>((raw >> 16u) & 0xFFu);
                a = 255u;
            }
            else if (psm == GS_PSM_CT16 || psm == GS_PSM_CT16S)
            {
                const uint32_t c16 = raw & 0xFFFFu;
                r = static_cast<uint8_t>(((c16 & 0x1Fu) << 3u) | ((c16 & 0x1Cu) >> 2u));
                g = static_cast<uint8_t>((((c16 >> 5u) & 0x1Fu) << 3u) | (((c16 >> 5u) & 0x1Cu) >> 2u));
                b = static_cast<uint8_t>((((c16 >> 10u) & 0x1Fu) << 3u) | (((c16 >> 10u) & 0x1Cu) >> 2u));
                a = ((c16 & 0x8000u) != 0u) ? 255u : (normalizeAlpha ? 0u : 128u);
            }

            dst[x * 4u + 0u] = r;
            dst[x * 4u + 1u] = g;
            dst[x * 4u + 2u] = b;
            dst[x * 4u + 3u] = a;
        }
    }
}

// === 3. 函数级补丁：PresentFromLocalMemory 内 copySource 接入局部 scanline 缓存（原 4247-4365 行） ===
// 保持既有语义完全不变：
//   - 在进入本函数前已排空异步 GS 队列（WaitForQueue()），保证所有光栅/清屏脏行已登记完成。
//   - capture 快照调用 CopyFrameToHostRgba 时传 dirtyRows=nullptr，始终走完整全帧。
//   - preferredSource / 单 CRT 优先命中 2 槽持久 RGBA 缓存，只解码变动 scanline。
//   - 双 CRT（EN1 && EN2）分别用各自脏行掩码求并集，只对变动行做背景填充与逐通道混合。
PresentationFrame GSCpuBackend::PresentFromLocalMemoryWithDirtyScanlines(
    const GSPresentationRequest &request,
    uint32_t hostFrameWidth,
    uint32_t hostFrameHeight,
    const GSFrameReg &primaryFrame,
    uint32_t primaryDbx,
    uint32_t primaryDby,
    uint32_t primaryW,
    uint32_t primaryH,
    bool hasSecondCircuit,
    const GSFrameReg &secondFrame,
    uint32_t secondDbx,
    uint32_t secondDby,
    uint32_t secondW,
    uint32_t secondH,
    bool usedPreferred,
    uint32_t displayFbp)
{
    PresentationFrame result{};
    result.width = hostFrameWidth;
    result.height = hostFrameHeight;
    result.displayFbp = displayFbp;
    result.sourceFbp = primaryFrame.fbp;
    result.usedPreferred = usedPreferred;

    const uint8_t interlaceMode = static_cast<uint8_t>(request.smode2 & 0x3ull);

    auto copySource = [&](const GSFrameReg &src,
                          uint32_t dbx,
                          uint32_t dby,
                          uint32_t w,
                          uint32_t h,
                          bool dualCrt,
                          bool normalizeAlpha,
                          std::vector<uint8_t> &dstPixels,
                          ps2x::gs::cpu::GSDirtyScanlineMask &outDecodedRows) -> bool
    {
        ps2x::gs::cpu::GSCpuPresentCacheKey key{};
        key.fbp = src.fbp;
        key.fbw = src.fbw;
        key.psm = src.psm;
        key.alphaNormalize = normalizeAlpha ? 1u : 0u;
        key.dualCrt = dualCrt ? 1u : 0u;
        key.interlaceMode = interlaceMode;
        key.dbx = dbx;
        key.dby = dby;
        key.width = w;
        key.height = h;
        key.hostWidth = hostFrameWidth;
        key.hostHeight = hostFrameHeight;
        key.bgcolor = dualCrt ? request.bgcolor : 0ull;
        key.pmode = dualCrt ? request.pmode : 0ull;

        ps2x::gs::cpu::GSCpuDirtyPresentCache::Slot *slot =
            m_dirtyPresentCache.BeginPresentSlot(key, outDecodedRows);
        if (slot != nullptr)
        {
            CopyFrameToHostRgba(
                src.fbp,
                src.fbw,
                src.psm,
                dbx,
                dby,
                w,
                h,
                hostFrameWidth,
                hostFrameHeight,
                normalizeAlpha,
                slot->rgba,
                &outDecodedRows);
            dstPixels = slot->rgba;
            return true;
        }

        // Feature OFF or interlaced field mode: exact legacy full-frame decode.
        outDecodedRows.SetFullFrame();
        CopyFrameToHostRgba(
            src.fbp,
            src.fbw,
            src.psm,
            dbx,
            dby,
            w,
            h,
            hostFrameWidth,
            hostFrameHeight,
            normalizeAlpha,
            dstPixels,
            nullptr);
        return false;
    };

    if (!hasSecondCircuit)
    {
        ps2x::gs::cpu::GSDirtyScanlineMask decodedRows{};
        copySource(primaryFrame, primaryDbx, primaryDby, primaryW, primaryH,
                   false, true, result.pixels, decodedRows);
        return result;
    }

    // Dual-CRT path: preserve exact bgcolor + PMODE alpha blending while skipping clean scanlines.
    std::vector<uint8_t> buf1;
    std::vector<uint8_t> buf2;
    ps2x::gs::cpu::GSDirtyScanlineMask rows1{};
    ps2x::gs::cpu::GSDirtyScanlineMask rows2{};

    const bool cached1 = copySource(primaryFrame, primaryDbx, primaryDby, primaryW, primaryH,
                                    true, false, buf1, rows1);
    const bool cached2 = copySource(secondFrame, secondDbx, secondDby, secondW, secondH,
                                    true, false, buf2, rows2);

    ps2x::gs::cpu::GSDirtyScanlineMask mergedRows = rows1;
    mergedRows.UnionWith(rows2);
    if (!cached1 || !cached2)
        mergedRows.SetFullFrame();

    const size_t totalBytes =
        static_cast<size_t>(hostFrameWidth) * static_cast<size_t>(hostFrameHeight) * 4u;
    if (m_dualCrtCompositeCache.size() != totalBytes || mergedRows.fullFrame)
    {
        m_dualCrtCompositeCache.resize(totalBytes);
        mergedRows.SetFullFrame();
    }

    const uint8_t bgR = static_cast<uint8_t>(request.bgcolor & 0xFFu);
    const uint8_t bgG = static_cast<uint8_t>((request.bgcolor >> 8u) & 0xFFu);
    const uint8_t bgB = static_cast<uint8_t>((request.bgcolor >> 16u) & 0xFFu);
    const bool useFixedAlpha = ((request.pmode >> 6u) & 0x1ull) != 0ull;
    const uint32_t fixedAlp = static_cast<uint32_t>((request.pmode >> 8u) & 0xFFull);

    for (uint32_t y = 0u; y < hostFrameHeight; ++y)
    {
        if (!mergedRows.TestRow(y))
            continue;

        const size_t rowOffset = static_cast<size_t>(y) * hostFrameWidth * 4u;
        uint8_t *dst = m_dualCrtCompositeCache.data() + rowOffset;
        const uint8_t *p1 = buf1.data() + rowOffset;
        const uint8_t *p2 = buf2.data() + rowOffset;

        for (uint32_t x = 0u; x < hostFrameWidth; ++x)
        {
            const size_t idx = static_cast<size_t>(x) * 4u;
            const uint32_t a = useFixedAlpha ? fixedAlp : static_cast<uint32_t>(p1[idx + 3u]);
            const uint32_t alphaClamped = std::min<uint32_t>(a, 128u);
            const uint32_t invAlpha = 128u - alphaClamped;

            const uint32_t r2 = (x < secondW && y < secondH) ? p2[idx + 0u] : bgR;
            const uint32_t g2 = (x < secondW && y < secondH) ? p2[idx + 1u] : bgG;
            const uint32_t b2 = (x < secondW && y < secondH) ? p2[idx + 2u] : bgB;

            dst[idx + 0u] = static_cast<uint8_t>((p1[idx + 0u] * alphaClamped + r2 * invAlpha) >> 7u);
            dst[idx + 1u] = static_cast<uint8_t>((p1[idx + 1u] * alphaClamped + g2 * invAlpha) >> 7u);
            dst[idx + 2u] = static_cast<uint8_t>((p1[idx + 2u] * alphaClamped + b2 * invAlpha) >> 7u);
            dst[idx + 3u] = 255u;
        }
    }

    result.pixels = m_dualCrtCompositeCache;
    return result;
}
```

---

### 未验证 / 风险

1. **隔行场模式（`SMODE2.INT` / `FFMD`）交互风险**：当 `INT=1 && FFMD=0`（隔行场模式）时，奇偶场逐帧偏移 1 扫描行，沿用上帧扫描行会出现梳状伪影；本补丁已在 `BeginPresentSlot` 中对 `interlaceMode == 1` 保守退回全帧解码。当 `INT=1 && FFMD=1`（隔行帧模式）时允许走局部 scanline，但不同游戏的隔行缩放与反交错表现仍需**实机验证**。
2. **双缓冲清屏与异步 GS 线程竞态风险**：在 `GSCpuBackend` 异步模式（`m_async=true`）下，若 `ClearFramebuffer` 或清屏大 Sprite 仍在异步队列中尚未落盘，`BeginPresentSlot` 绝不能在 `WaitForQueue()` 之前清空 `slot->dirtyRows`；必须保证所有 `MarkFrameRowsDirty` 在异步 worker 消费写盘或 `PresentFromLocalMemory` 完成 `WaitForQueue()` 之后才执行 `BeginPresentSlot`，否则会丢失清屏行导致残影。由于本仓库 `gs_cpu_backend.cpp` 完整源码未在上下文中给出，需落地后在异步开/关两种模式下做残影验证（**待实测 / 未验证**）。
3. **跨 `GSDx11Backend` / `GSGlBackend` 回写同步**：当 `GSCpuBackend` 作为 DX11 或 GL 后端的回退子对象被外部直接 `memcpy` 写回 `hostVram_`（例如 `PullGpuDisplayRect`）时，外部写回并未经过 `GSCpuBackend::Submit`，因此必须由外层后端在写回 `hostVram_` 后调用 `cpu_->InvalidatePresentCache()`（或保持 `PS2X_CPU_DIRTY_PRESENT=0` 仅在纯 CPU 后端模式开启），否则会读到上一帧缓存像素。
4. **`CopyFrameToHostRgba` 内部 `ReadVram` 与既有快速解码路径对齐（资料中未见 4123-4199 完整原文，需自行验证）**：补丁中 `CopyFrameToHostRgba` 以 `ReadVram` 表达逐像素解码逻辑；若当前仓库 4123-4199 行已有直接按页查表的内联快速解码，落地时请保留原内联解码循环体，仅把外层的 `outPixels.assign(...)` 替换为 `if (fullDecode) outPixels.assign(...)` 并在 `for (uint32_t y = ...)` 头部插入 `if (!fullDecode && !dirtyRows->TestRow(y)) continue;`。
5. **未实机编译与性能实测**：未在 i3-4170 + DDR3-1333 上实测开启 `PS2X_CPU_DIRTY_PRESENT=1` 后的 `guest_flip_hz` p95/p99 与单帧 `Present` 耗时变化；且在 `PresentationFrame` 按值返回 `std::vector<uint8_t>` 的前提下，仍保留 1 次整帧 `memcpy` 与 raylib `UpdateTexture` 上传，实际收益取决于场景静止行比例。
WebChannel 会话已建立并关闭 (SID=ICd8CG...O-YA)
执行阶段: ROUTED -> STREAMING -> COMPLETED
实际响应模型: Neon High
会话坐标: conversationId=c_d1cf2ea3b6f811b1 requestId=r_adfa01de48d7a7ec responseId=rc_94934232555b81b2
生成遥测: 出 7.8K tok · 解码 96.0 t/s (峰值 2337) · 端到端 68.9 t/s · 首字 30.3s · 总 113.7s
